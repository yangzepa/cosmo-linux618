#!/usr/bin/env python3
"""Minimal stand-ins for three Android services, so that the vendor's IMS
daemons can run in a chroot on a plain Linux system:

  /dev/__properties__            one legacy ("pre-split") property area file,
                                 the format bionic falls back to when the path
                                 is a file and not a directory
  /dev/socket/property_service   accepts property_set (old and new protocol)
  /dev/socket/logdw              receives liblog records and prints them

Usage (root): android-shim.py ROOT PROPFILE [name=value ...]
ROOT is the chroot (its /dev must be writable). PROPFILE holds lines
"[name]: [value]" as printed by getprop. Control: a line "name=value" written
to ROOT/dev/socket/shim-ctl sets a property.
"""
import ctypes, mmap, os, re, select, socket, struct, sys, time

ROOT, PROPFILE = sys.argv[1], sys.argv[2]
AREA = ROOT + "/dev/__properties__"
SIZE = 512 * 1024
HDR = 128                     # prop_area header: bytes_used, serial, magic, version, reserved[28]
MAGIC, VERSION = 0x504F5250, 0xFC6ED0AB
VALUE_MAX = 92
libc = ctypes.CDLL(None, use_errno=True)
SYS_futex = 98                # arm64


class Area:
    def __init__(self, path):
        fd = os.open(path + ".tmp", os.O_RDWR | os.O_CREAT | os.O_TRUNC, 0o444)
        os.ftruncate(fd, SIZE)
        self.m = mmap.mmap(fd, SIZE, mmap.MAP_SHARED)
        os.close(fd)
        self.used = 0
        struct.pack_into("<IIII", self.m, 0, 0, 0, MAGIC, VERSION)
        self.root = self.alloc_bt(b"")
        os.chown(path + ".tmp", 0, 0)
        os.rename(path + ".tmp", path)
        self.addr = ctypes.addressof(ctypes.c_char.from_buffer(self.m))

    def alloc(self, n):
        n = (n + 3) & ~3
        off = self.used
        if HDR + off + n > SIZE:
            raise MemoryError("property area full")
        self.used += n
        struct.pack_into("<I", self.m, 0, self.used)
        return off

    def alloc_bt(self, name):
        off = self.alloc(20 + len(name) + 1)
        struct.pack_into("<IIIII", self.m, HDR + off, len(name), 0, 0, 0, 0)
        self.m[HDR + off + 20:HDR + off + 20 + len(name)] = name
        return off

    def bt(self, off):
        namelen, prop, left, right, children = struct.unpack_from("<IIIII", self.m, HDR + off)
        return namelen, prop, left, right, children, bytes(self.m[HDR + off + 20:HDR + off + 20 + namelen])

    def setf(self, off, idx, val):
        struct.pack_into("<I", self.m, HDR + off + 4 * idx, val)

    def find_bt(self, root, seg, create):
        cur = root
        while True:
            namelen, _, left, right, _, name = self.bt(cur)
            # cmp_prop_name: shorter sorts first, then memcmp
            c = -1 if len(seg) < namelen else 1 if len(seg) > namelen else (seg > name) - (seg < name)
            if c == 0:
                return cur
            nxt = left if c < 0 else right
            if nxt:
                cur = nxt
                continue
            if not create:
                return None
            new = self.alloc_bt(seg)
            self.setf(cur, 2 if c < 0 else 3, new)
            return new

    def node(self, name, create):
        cur = self.root
        for seg in name.encode().split(b"."):
            children = self.bt(cur)[4]
            if not children:
                if not create:
                    return None
                children = self.alloc_bt(seg)
                self.setf(cur, 4, children)
            cur = self.find_bt(children, seg, create)
            if cur is None:
                return None
        return cur

    def wake(self, off):
        libc.syscall(SYS_futex, ctypes.c_void_p(self.addr + off), 1, 0x7FFFFFFF, None, None, 0)

    def set(self, name, value):
        v = value.encode()[:VALUE_MAX - 1]
        n = self.node(name, True)
        prop = self.bt(n)[1]
        if not prop:
            nb = name.encode()
            prop = self.alloc(4 + VALUE_MAX + len(nb) + 1)
            self.m[HDR + prop + 4:HDR + prop + 4 + len(v)] = v
            self.m[HDR + prop + 4 + VALUE_MAX:HDR + prop + 4 + VALUE_MAX + len(nb)] = nb
            struct.pack_into("<I", self.m, HDR + prop, len(v) << 24)
            self.setf(n, 1, prop)
        else:
            serial = struct.unpack_from("<I", self.m, HDR + prop)[0]
            struct.pack_into("<I", self.m, HDR + prop, serial | 1)          # dirty
            self.m[HDR + prop + 4:HDR + prop + 4 + VALUE_MAX] = v + b"\0" * (VALUE_MAX - len(v))
            struct.pack_into("<I", self.m, HDR + prop, (len(v) << 24) | ((serial + 1) & 0xFFFFFE))
            self.wake(HDR + prop)
        g = struct.unpack_from("<I", self.m, 4)[0]
        struct.pack_into("<I", self.m, 4, (g + 1) & 0xFFFFFFFF)
        self.wake(4)


os.makedirs(ROOT + "/dev/socket", exist_ok=True)
if os.path.lexists(AREA):
    os.unlink(AREA)
area = Area(AREA)
count = 0
for line in open(PROPFILE, encoding="utf-8", errors="replace"):
    m = re.match(r"\[([^\]]+)\]: \[(.*)\]\s*$", line)
    if m and "<hidden>" not in m.group(2) and not m.group(1).startswith("init.svc."):
        area.set(m.group(1), m.group(2))
        count += 1
for kv in sys.argv[3:]:
    k, v = kv.split("=", 1)
    area.set(k, v)
print("shim: %d properties, %d bytes used" % (count, area.used), flush=True)


def usock(path, kind, mode=0o666):
    if os.path.lexists(path):
        os.unlink(path)
    s = socket.socket(socket.AF_UNIX, kind)
    s.bind(path)
    os.chmod(path, mode)
    return s


logdw = usock(ROOT + "/dev/socket/logdw", socket.SOCK_DGRAM)
ctl = usock(ROOT + "/dev/socket/shim-ctl", socket.SOCK_DGRAM, 0o600)
prop = usock(ROOT + "/dev/socket/property_service", socket.SOCK_STREAM)
prop.listen(16)
PRIO = "??VDIWEFS"
VERBOSE = os.environ.get("SHIM_VERBOSE") == "1"
KEEP = re.compile(r"\[SIPTX-IO\] (Send|Recv) SIP|\*Reg\[\d\] = |Update the operator id")


def recvn(c, n):
    b = b""
    while len(b) < n:
        d = c.recv(n - len(b))
        if not d:
            break
        b += d
    return b


while True:
    r, _, _ = select.select([logdw, ctl, prop], [], [])
    for s in r:
        if s is logdw:
            d = s.recv(8192)
            # android_log_header_t: id u8, tid u16, realtime (sec u32, nsec u32); then prio, tag\0, msg\0
            if len(d) > 12:
                body = d[11:]
                parts = body[1:].split(b"\0", 2)
                tag = parts[0].decode("latin1")
                msg = parts[1].decode("utf-8", "replace").rstrip() if len(parts) > 1 else ""
                # The daemons log thousands of lines, with subscriber identities
                # in them. Keep the SIP message names, the registration state
                # changes and real warnings; everything with SHIM_VERBOSE=1.
                if VERBOSE or KEEP.search(msg) or (body[0] >= 5 and "ipsec channel" not in msg):
                    print("%s %s %-14s %s" % (time.strftime("%T"), PRIO[body[0]] if body[0] < len(PRIO) else "?", tag, msg[:300]), flush=True)
        elif s is ctl:
            k, _, v = s.recv(1024).decode().strip().partition("=")
            area.set(k, v)
            print("shim: set %s=%s" % (k, v), flush=True)
        else:
            c, _ = s.accept()
            c.settimeout(2)
            try:
                cmd = struct.unpack("<I", recvn(c, 4))[0]
                if cmd == 1:                                  # PROP_MSG_SETPROP: name[32], value[92]
                    name = recvn(c, 32).split(b"\0")[0].decode()
                    value = recvn(c, 92).split(b"\0")[0].decode()
                else:                                         # PROP_MSG_SETPROP2: len+name, len+value
                    name = recvn(c, struct.unpack("<I", recvn(c, 4))[0]).decode()
                    value = recvn(c, struct.unpack("<I", recvn(c, 4))[0]).decode()
                    c.send(struct.pack("<I", 0))
                area.set(name, value)
                print("shim: property_set %s=%s" % (name, value), flush=True)
            except Exception as e:
                print("shim: property_service error", e, flush=True)
            c.close()
