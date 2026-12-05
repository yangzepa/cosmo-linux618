# Modem: LTE data, SMS, MMS and voice calls (experimental)

This is an experimental add-on kept in this fork. It is not part of the release
images and the top-level README does not list it as supported. It was tested
on one unit with one Korean carrier SIM (KT).

The Cosmo's modem (MD1, inside the MT6771) runs with an out-of-tree driver and
a set of user-space services. In daily use on one unit since 2026-12-01 with a
KT (Korea) SIM: LTE data, SMS and MMS both ways, incoming and outgoing calls
with the handset earpiece or the loudspeaker, calls on the cover display, and
incoming calls while the system sleeps.

Other networks are untested. KT delivers calls by CSFB (the modem drops to
3G for the call); a network that needs VoLTE (LG U+) has no voice yet.

## Pieces

| Where | What |
|---|---|
| `modem/cosmo-md1/` | Kernel module: modem power-on and boot handshake, CCCI ports over CCIF and CLDMA, the `ccmni0` data device, the WWAN AT port, `/dev/ccci_fs`, `/dev/ccci_aud`. Out of tree. |
| `modem/ccci-fsd/` | NVRAM file service for `/dev/ccci_fs` (Rust), from itsvic-dev's AGM M7 port, with an EINTR fix for system sleep. |
| `modem/mm-plugin-mtk-ccci/` | ModemManager 1.24 plugin, from itsvic-dev's AGM M7 port, extended for the MT6771 (see its README). |
| `rootfs/usr/local/sbin/cosmo-lte` | Boots the modem and keeps it healthy (restarts it after an exception). `MODE=mm` leaves registration, data and SMS to ModemManager and NetworkManager. |
| `rootfs/usr/local/sbin/cosmo-voice` | Call audio: speech on and off over `/dev/ccci_aud`, codec and AFE routes, earpiece end and mic from the accelerometer, sleep inhibitor during a call, loudspeaker and mute requests. |
| `rootfs/usr/local/bin/cosmo-phone` | Phone app: small keyboard-first window (recent calls, contacts, type a name or number and press Enter) and a call card. |
| `rootfs/usr/local/bin/cosmo-callaudio` | Stand-in for callaudiod on the session bus (`org.mobian_project.CallAudio`), forwarding loudspeaker and mute to cosmo-voice. |
| `rootfs/usr/local/sbin/cosmo-codi` | Cover display link, including incoming calls on the cover (silver key answers). |
| `rootfs/usr/lib/systemd/system-sleep/` | `cosmo-lte-sleep` (modem across sleep), `cosmo-accel-resume` (the accelerometer needs a rebind after deep sleep). |
| `rootfs/usr/local/sbin/cosmo-esim`, `rootfs/usr/local/lib/cosmo-lte/aw6302.py` | eSIM chip access through the AW6302 SIM switch (needs `lpac`, not included). |
| `rootfs/usr/local/sbin/cosmo-nvram-extract` | Read-only extraction of the unit's modem NVRAM into the tree `ccci-fsd` serves (see Calibration data). |
| `rootfs/usr/local/sbin/cosmo-imei` | Show IMEI1 and IMEI2 (`MASK=1` hides the digits). |
| `kernel/delta/sound/soc/mediatek/` | Modem speech path in the sound card: `Modem Out`/`Modem In`, `Earpiece` and `Secondary Mic` endpoints in `mt6771-cosmo.c`; PCM2 rate field fix in `mt8183-dai-pcm.c`; no DMA pointer for hostless front ends in `mtk-afe-platform-driver.c`. |

## Device tree

The driver needs an MD1 node (registers, interrupts, clocks, resets, the
MT6358 `vmodem` supply) and, for `cosmo-lte`, the SoC AUXADC. The node is
`kernel/delta/arch/arm64/boot/dts/mediatek/mt6771-cosmo-md1-draft.dtsi`,
disabled by default. It is only included by separate "-md1" board DTBs,
so the DTBs that ship in the images are unchanged:

| DTB | Board | Tested with the modem |
|---|---|---|
| `mt6771-cosmo-communicator-md1` | NT36672 (default) | no |
| `mt6771-cosmo-communicator-ssd2092-md1` | SSD2092 | no |
| `mt6771-cosmo-communicator-ssd2092-stockdtbo-md1` | SSD2092, stock `dtbo` left alone | yes, the unit in daily use (same node, built from the `lte-md1` branch) |

Build one with `COSMO_DTB=mt6771-cosmo-communicator-md1 bin/build-kernel.sh`;
`bin/build-boot-img.sh` then checks that DTB like any other (power-key and
long-press rules included).

Read, not booted, for the NT36672 board: every label, clock, reset and
supply the node uses comes from `mt8183.dtsi`, `mt6358.dtsi` or the shared
board DTS, which the SSD2092 files include unchanged (they differ only in
the panel, the touch chip and its reset pin), and no register range of the
node overlaps another node. Not checked without an NT36672 unit: that LK
fills in `/chosen` `ccci,modem_info_v2` and the `mblock-*-ccci` reserved
memory on that unit with the default no-op `dtbo` as it does on the SSD2092
unit with the stock one (the driver finds the share memory through them and
refuses to run without), and the modem itself.

## Things that matter

- **Calibration data.** The modem reads its NVRAM through `ccci-fsd`, which
  serves a copy in `/var/lib/ccci-fs/data`. That copy is unique to each unit
  (IMEI, RF calibration). It comes from the unit's own `nvdata`, `protect1`
  and `protect2` partitions, read-only. Never share it, never commit it,
  never put it in an image. `cosmo-lte` refuses to run while any
  calibration partition is mounted and checks their checksums before and
  after.
- **Extracting the copy** (once per unit, as root, with e2fsprogs installed):

  ```
  sudo cosmo-nvram-extract --dry-run     # prints what it would read and write
  sudo cosmo-nvram-extract               # writes /var/lib/ccci-fs/data
  ```

  `rootfs/usr/local/sbin/cosmo-nvram-extract` finds `nvram`, `nvdata`,
  `nvcfg`, `protect1`, `protect2` and `proinfo` by name in
  `/dev/disk/by-partlabel/`, opens them read-only, prints their sha256 sums
  and reads them again at the end to prove they did not change. It copies
  `nvdata` (directories `md` and `md_cmn`, to `data/nvdata/`), `protect1`
  (`md`, to `data/protect_f/`) and `protect2` (`md`, to `data/protect_s/`)
  through a staging copy of each partition image read with `debugfs`; no
  partition is mounted and no journal is replayed (it stops if a journal
  needs recovery, `--allow-unreplayed-journal` overrides). The other three
  partitions are only checksummed. It writes only below `--dest`, refuses a
  non-empty destination without `--force` (and then renames an old `data`
  directory instead of deleting it), and prints no identifiers. Before
  this script the copy was made by hand from cold partition backups
  (debugfs, then `tar --numeric-owner` into a `chmod 700` directory); the
  exact commands were not recorded. Not yet run against a real unit.
- **AT setup the modem needs** (sent by `cosmo-lte` and the plugin):
  `AT+EIAAPN` with the radio off; `AT+CSMS=0` (otherwise the SMSC holds
  messages waiting for `+CNMA`); `AT+ECPI=4294967295` (otherwise incoming
  calls never show in `+CLCC` and ModemManager ends them while ringing).
- **ModemManager runs with `--test-no-suspend-resume`** (drop-in in
  `rootfs/etc/systemd/system/ModemManager.service.d/`): the modem stays up
  across sleep, and re-probing a running modem crashes it.
- **The modem moves the data bearer** to a new CCMNI index at every
  reconnect (RPC 0x400d); the driver follows it on `ccmni0` through the
  whole stock table (21 indexes).
- **Limit NetworkManager's retries** on the mobile connection
  (`nmcli c modify <connection> connection.autoconnect-retries 5`; after
  five failures NetworkManager waits five minutes). With unlimited retries
  a modem that refuses every new PDN (CME 3843/4355, seen after a night of
  CSFB calls) was asked about 31600 times in two hours, which kept the bus
  busy and drained the battery. `cosmo-lte` restarts the modem when it sees
  that pattern.
- **No callaudiod, no GNOME Calls.** Call audio never goes through the sound
  server. During a call cosmo-voice suspends the PipeWire ALSA sinks, so the
  codec back end gets the call's 8 kHz parameters instead of the ringtone's
  48 kHz.

## Build

- Driver: `make -C modem/cosmo-md1 KDIR=<6.18 build dir> ARCH=arm64`, install
  as `/usr/local/lib/cosmo-lte/cosmo-md1.ko` (`cosmo-lte` loads it).
- Plugin: `docker run --rm -v $PWD/modem/mm-plugin-mtk-ccci:/plugin:ro -v
  $PWD/out:/out debian:trixie sh -c 'mkdir -p /build && sh /plugin/build.sh'`,
  install `libmm-plugin-mtk-ccci.so` into
  `/usr/lib/aarch64-linux-gnu/ModemManager/` and the udev rule into
  `/usr/lib/udev/rules.d/`.
- ccci-fsd: `cargo build --release` (aarch64), install as
  `/usr/local/sbin/ccci-fsd`.

## Install (on the Cosmo)

Copy the `rootfs/` files listed above (see `rootfs/README.md`), then:

```
sudo systemctl daemon-reload
sudo systemctl enable --now cosmo-lte.service cosmo-voice.service
systemctl --user daemon-reload
systemctl --user enable --now cosmo-callaudio.service cosmo-phone.service
```

The call card stays above other windows through a KWin rule (title
`Cosmo Phone call`, keep above, no focus stealing prevention):

```
K="kwriteconfig6 --file kwinrulesrc --group cosmo-phone-call"
$K --key Description "Cosmo Phone call card"; $K --key title "Cosmo Phone call"
$K --key titlematch 1; $K --key wmclass kr.cosmo.Phone; $K --key wmclassmatch 1
$K --key above true; $K --key aboverule 2; $K --key fsplevel 0; $K --key fsplevelrule 2
$K --key skiptaskbar true; $K --key skiptaskbarrule 2
```

Add `cosmo-phone-call` to `rules=` (and raise `count`) in the `[General]`
group of `~/.config/kwinrulesrc`, then `qdbus6 org.kde.KWin /KWin reconfigure`.

## Credits

- Wiktor Bryk (itsvic-dev): the ModemManager plugin and ccci-fsd this work
  starts from, and the mt6739-ccci driver used as prior art
  (nixos-agm-m7, linux-mt6739).
- Planet Computers / MediaTek: the 4.4 vendor kernel the driver follows.

Cosmo changes: Zepa Yang (https://github.com/yangzepa).
