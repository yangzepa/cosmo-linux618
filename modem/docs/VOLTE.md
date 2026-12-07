# VoLTE on the Cosmo (experimental, one unit, one carrier)

Status on 2026-12-07, one SSD2092 unit with a KT (Korea, MVNO) SIM, kernel
6.18.58 plus `modem/kernel-ipsec.config`:

- IMS registration with IPsec, a minute after boot, without any manual step
- calls in and out over IMS (AMR-WB), answered and dialled from the phone app
  and from the cover; caller number shown; a call the other side ends is ended
  here too
- LTE data stays up next to it
- SMS: received over IMS; a short SMS goes out the old way (no SIP MESSAGE seen)
- long texts go out as MMS (see "Long texts" below)

Not tested: resume from system sleep, other carriers, other units, emergency
calls, supplementary services (XCAP), SMS sending over IMS, video.

Why it was needed: KT has no 3G where the unit is used, so CSFB calls could
not be set up there at all.

## How it works

The SIP stack is not in the modem. On the stock Android it is four vendor
daemons on the application processor, and this setup runs those same
binaries, unmodified, from the unit's own Android partitions:

    volte_imsm_93   talks to the modem's IMS manager (ccci_imsm), SIM access
    volte_imcb      talks to the modem's IMC (ccci_imsc), bearers, SDP to the modem
    volte_stack     SIP transport and registration, IPsec through netlink XFRM
    volte_ua        calls and SMS on top of the stack

The audio (RTP, codec) stays in the modem and uses the same speech path as a
circuit-switched call, so `cosmo-voice` is unchanged.

**None of those binaries is in this repository or can be.** They are read
from the `system` and `vendor` partitions of the unit, mounted read-only
(`ro,noload`). Nothing is written to those partitions.

Pieces:

- `modem/cosmo-md1`: seven more CCCI ports (`ccci_imsv`, `ccci_imsc`,
  `ccci_imsa`, `ccci_imsdc`, `ccci_imsem`, `ccci_imsm`, `ccci_ss_xcap`;
  module parameter `allow_ims=1`, stage `ims`), and a second net device
  `ims0` for the PDN the modem maps to its IMS queue (`ims_net=1`).
- `rootfs/usr/local/lib/cosmo-ims/ims-up`: builds a chroot on the Android
  partitions (tmpfs for /dev, /data, /sys), a network namespace, and starts:
  - `android-shim.py`: a stand-in for Android's property area (one legacy
    `/dev/__properties__` file, which bionic still reads), the
    `property_service` socket and the `logdw` log socket. By default it
    keeps only SIP message names, registration state changes and warnings;
    `SHIM_VERBOSE=1` (file `/run/cosmo-ims-verbose`) logs everything.
  - `android-run.py`: starts one daemon the way init would (control
    sockets from the .rc file, supplementary groups, chroot, namespace).
- `rootfs/usr/local/sbin/cosmo-lte` with `IMS=yes` in `/etc/cosmo-lte.conf`:
  before the radio goes on, `AT+EDSBP=1` and a SIM restart (the modem then
  loads the operator profile, `+ESBPID: 0,114` for KT), an APN table with
  the data and the `ims` entry, `AT+EIAAPN="",0`, `AT+EIMSVOLTE=1`,
  `AT+EIMSCFG=1,0,0,0,1,1`; then the daemons; then ModemManager.
- `modem/mm-plugin-mtk-ccci`: the small part the stock RIL plays on the AT
  channel, active only while `/run/cosmo-ims/enabled` exists:
  - `+EIF: <ifid>, ifup, ...` for the IMS PDN: run `cosmo-ims-if`, answer
    `+EIF=<ifid>,"ifst","up",<type>`
  - `+EIMSPDN: "notify", <a>, ...`: answer `+EIMSPDN= "confirm", <a>, 0`
  - `+EIMSPDIS:<tid>,1,<type>,...`: answer `+EIMSPDIS= <tid>, <type>, 0`
  - `+EAIC: <call>,"<number>",<type>,<mode>,<seq>`: answer
    `+EAIC=0,<call>,<seq>`; without it an incoming call never rings
  - `+ECPI`: caller number (msg 0), outgoing call ringing and connected
    (msg 2 and 6), call ended (msg 133). `+CLCC` answers an error during an
    IMS call and no `NO CARRIER` comes when the other side hangs up.
- `rootfs/usr/local/sbin/cosmo-ims-if`: gives the IMS net device the name
  and address the modem announced, inside the namespace.
- `modem/kernel-ipsec.config`: XFRM and ESP. Without them the first REGISTER
  gets its 401 and the second one, sent through IPsec, never leaves.

## Things that cost time

- Order at modem start. The daemons read the SIM through the modem when
  they start and whenever the SIM restarts, and the answers to their
  requests (`+CRSM`, `+CSIM`, `+CLCK`, also plain `ERROR`) appear on the AT
  port as well. Started too early they made the setup commands fail and
  ModemManager take the SIM for locked. So: AT setup, then the daemons, then
  wait for the port to go quiet, then ModemManager. ModemManager is masked
  meanwhile; a plain stop is undone by D-Bus activation within seconds.
- Names. The vendor stack binds to the interface name the modem reports
  (`ccmni<ifid % 100>`). On KT the attach is on the IMS APN, so the IMS PDN
  gets index 0, "ccmni0", which is the name of the data device here. Hence
  the network namespace for the daemons.
- The same index 0: the driver took an IMS-queue mapping for the index its
  data device was on as "move the data device to the IMS queue", and `ims0`
  dropped every packet. With `ims0` registered an IMS-queue mapping now
  always belongs to it.
- The call approval `+EAIC` carries a sequence number in its fifth field.
  Answering with a wrong one is accepted with OK and then nothing rings.
- KT specifics seen: SIP on port 5080, IMS PDN IPv4 on this unit, operator
  profile 114.

## Properties

The daemons need Android's system properties. `ims-up` expects them in
`/usr/local/lib/cosmo-ims/android-getprop.txt`, in the format `getprop`
prints. The file is taken from the unit's own Android (`adb shell getprop`)
and is not part of this repository: it holds the unit's serial number and
build details. Lines whose value is `<hidden>` and `init.svc.*` are skipped,
so identifiers can be blanked that way before installing it.

## Long texts

Not part of VoLTE, found the same day: a concatenated SMS (a text longer
than one SMS) silences the modem's AT channel on this unit and carrier.
After `AT+CMGS`, the prompt and the PDU the modem answers nothing more, not
even its signal reports, and nothing can ring meanwhile. The PDU transfer is
not the problem (the same PDU stored with `AT+CMGW` is accepted at once, in
one write or in pieces), and the IMS daemons log nothing in that time. The
cause is unknown, and it is unknown whether it happens without IMS.

Two things are in place instead of a fix:

- `modem/chatty-lms`: a small patch to Chatty that sends a text that does
  not fit one SMS as MMS when MMS is available. That is what Korean
  operators do anyway ("LMS"); KT's MMSC accepts a text-only MMS.
- `cosmo-lte` restarts the modem when something was written to the AT port
  and nothing has come back for two minutes.

## Honest limits

- One unit, one carrier, one day of use when this was written.
- It depends on the stock Android partitions staying on the unit.
- The vendor daemons run as root in the chroot. They are closed binaries
  talking to the network; the namespace keeps their sockets on the IMS PDN
  only, but this is not a hardened setup.
- A kernel without XFRM (the default config) cannot register; `IMS=yes`
  should stay off there.
