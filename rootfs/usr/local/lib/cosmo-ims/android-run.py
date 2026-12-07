#!/usr/bin/env python3
"""Start one Android service binary in the chroot the way init would:
control sockets from the .rc file are created under ROOT/dev/socket and
handed over as ANDROID_SOCKET_<name>, and init.svc.<service> is set through
the shim. Usage (root): android-run.py ROOT SERVICE BINARY [socket:type ...]"""
import os, socket, sys
root, svc, binary = sys.argv[1:4]
env = {"PATH": "/sbin:/system/sbin:/system/bin:/system/xbin:/vendor/bin", "ANDROID_ROOT": "/system",
       "ANDROID_DATA": "/data", "ANDROID_BOOTLOGO": "1"}
keep = []
for spec in sys.argv[4:]:
    name, kind = spec.split(":")
    path = "%s/dev/socket/%s" % (root, name)
    if os.path.lexists(path):
        os.unlink(path)
    s = socket.socket(socket.AF_UNIX, {"stream": socket.SOCK_STREAM, "dgram": socket.SOCK_DGRAM, "seqpacket": socket.SOCK_SEQPACKET}[kind])
    s.bind(path)
    os.chmod(path, 0o666)
    os.set_inheritable(s.fileno(), True)
    env["ANDROID_SOCKET_" + name] = str(s.fileno())
    keep.append(s)
try:
    c = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    c.sendto(("init.svc.%s=running" % svc).encode(), root + "/dev/socket/shim-ctl")
except OSError:
    pass
if os.path.exists("/run/netns/cosmo-ims"):          # the IMS PDN's device lives there
    ns = os.open("/run/netns/cosmo-ims", os.O_RDONLY)
    os.setns(ns, os.CLONE_NEWNET)
    os.close(ns)
os.setgroups([1000, 1001, 1007, 3003, 3005, 2001, 9998, 1010])   # system radio log inet net_admin cache misc wifi
os.chroot(root)
os.chdir("/")
os.execve(binary, [binary], env)
