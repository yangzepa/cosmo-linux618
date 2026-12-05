# Session log

## 2026-10-24 — target decision + P1 skeleton

- Decided on **6.18 LTS** over 6.6: MT6771 ≡ MT8183 (97/108 mt8183.dtsi nodes
  at identical addresses; pinctrl 192 pins / 840 functions / 0 diffs; PLL
  offsets match). Rationale and hardware map: `docs/hardware-map.md`.
- Created repo skeleton: `kernel/BASE` pins v6.18.58
  (`2926d88bb7fc4608fd942453d929c39e4e5ec006`); delta = DTS Makefile line +
  `mt6771-cosmo-communicator.dts` (UART0, eMMC HS200, MT6358, reserved LK
  regions copied from vendor `mt6771.dts`, `scp_mem_reserved` sized as vendor
  `scp_share`).
- Verified: DTB compiles clean with `W=1` against v6.18.58 (host dtc, no
  cross-compiler in that sandbox); `bin/build-kernel.sh dtbs` ran end to end;
  every symbol in `cosmo.config` exists in 6.18. Fix found by the script's
  config check: `DRM=m` in arm64 defconfig capped simpledrm at `m` → set
  `DRM=y`, dropped `FB_SIMPLE` (mutually exclusive with simpledrm).
- Found P0 blocker: LK applies a board DT overlay from `odmdtbo` to the
  appended DTB (see AGENTS.md open question 1).
- Nothing built for or flashed to the device.

## 2026-10-24 — first full build (hydra) + P0 prep

- Build host hydra: Fedora Asahi Remix 44, aarch64, native gcc 16.2.1
  20260819, GNU ld 2.46.1. No cross compiler needed: `bin/build-kernel.sh`
  now leaves `CROSS_COMPILE` empty when `uname -m` is aarch64. Packages
  added: `flex bison openssl-devel elfutils-libelf-devel` (Fedora names,
  README updated).
- First full `bin/build-kernel.sh` (Image.gz + DTB + modules): rc 0,
  13m19s wall on 8 cores. Config check: **0 "not applied"** lines.
- Fix: release came out `6.18.58-cosmo-dirty`. Cause: in 6.18
  `scripts/setlocalversion` still runs the dirty check when
  `LOCALVERSION_AUTO` is off and `LOCALVERSION` is unset, and the copied
  delta always leaves the base tree modified. The script now passes
  `LOCALVERSION=` to make; the rebuild (incremental, 24 s) has 0 warnings
  in its log.
- Result (receipt: `out/build.log`, `strings` on Image.gz):
  - release `6.18.58-cosmo`; banner
    `Linux version 6.18.58-cosmo (atzero@Hydra) (gcc (GCC) 16.2.1 …)`
  - `Image.gz-dtb` 15,081,746 bytes, sha256
    `a09422501fe500636b245b9c2ffe4d72dc8df429460e515518673c838f50756f`
  - `Image.gz` 15,033,393 bytes, sha256 `084743e78e92…590043d`;
    DTB 48,353 bytes, sha256 `7a863bb7f72c…d1c7cdbdb1d7ce4e6ee0`
- Note for P0: full arm64 defconfig gives a 15 MB Image.gz. Check it plus a
  ramdisk fits the boot partition size LK uses; trim the config if not.
- P0 prep: `bin/p0-dump.sh` (read-only collector; assumes Gemian 4.4 with
  root — the Cosmo currently runs stock Android, so either install Gemian
  first or adapt) and `docs/p0-backup.md` (scope: device-unique partitions
  only — nvram/nvdata/nvcfg/protect1/2/proinfo/persist/seccfg + GPT; the
  rest is restorable from the stock Planet image). Neither run yet.
- Nothing flashed.

## 2026-10-25 — P0 backup of device-unique partitions

- Flashing host Dragon, mtkclient V2.1.4, stock Planet Android on the Cosmo.
  First try (reboot with USB in) reached preloader but the handshake failed
  and Android booted. Second try caught preloader (`0e8d:2000`) and
  connected. Receipt (mtk log): HW code `0x788`, **SLA disabled, mem
  read/write auth disabled**, DA anti-rollback patched by mtkclient, DA
  extensions loaded.
- Command: `mtk r gpt,proinfo,nvram,nvcfg,nvdata,protect1,protect2,protect_f,protect_s,persist,seccfg <files>`.
  Read: proinfo 3 MiB, nvram 64, nvcfg 32, nvdata 64, protect1 8,
  protect2 9.5, persist 48, seccfg 8, plus the first 0x16000 bytes (GPT).
  `protect_f`/`protect_s` do not exist (expected; older names). No file is
  blank (distinct byte values 22–256 per file).
- `SHA256SUMS` sha256 `05ecc2a2cab4d9e46f65aa41932c00ac93fc0ab4c68b5fff0df45cb36d6e7540`.
  Two copies: flashing host and build host, `~/cosmo-backup/20261025/`;
  `sha256sum -c` OK on the second copy. Not in any repo.
- GPT (40 partitions, from `gpt.bin`), boot-relevant ones:

  | # | name | start LBA | size |
  |---|---|---|---|
  | 2 | recovery | 2112 | 32 MiB |
  | 28 | lk | 1091584 | 1 MiB |
  | 29 | lk2 | 1093632 | 1 MiB |
  | 30 | boot | 1095680 | 32 MiB |
  | 31 | logo | 1161216 | 8 MiB |
  | 32 | dtbo | 1177600 | 8 MiB |
  | 38 | userdata | 10158080 | 114261 MiB |

  Full order: boot_para recovery para expdb frp nvcfg nvdata metadata
  protect1 protect2 seccfg persist sec1 proinfo md1img md1dsp spmfw scp1
  scp2 sspm_1 sspm_2 cam_vpu1-3 gz1 gz2 nvram lk lk2 boot logo dtbo tee1
  tee2 vendor system cache userdata otp flashinfo.
- Findings: **no `odmdtbo`**; the overlay partition is `dtbo` (AGENTS.md
  Q1 updated, `bin/p0-dump.sh` falls back to `dtbo`). `boot` is 32 MiB, so
  the 15 MB Image.gz-dtb fits with room for a ramdisk.
- Nothing written to the device.

## 2026-10-25 — P0 offline: lk, boot, dtbo, expdb read and analysed

- Read-only mtk run (`mtk r lk,lk2,boot,dtbo,expdb …`); first attempt
  exited at once ("Please disconnect, start mtkclient and reconnect": the
  Cosmo was still in preloader from the previous run), second caught
  preloader after a reboot. All five read, no errors. Dumps (with
  SHA256SUMS) on the flashing and build hosts under `~/cosmo-p0/20261025/`,
  not in the repo.
- Results in `docs/p0-findings.md`. Headlines: boot = Android header v1,
  `Image.gz`+appended DTB at 0x40080000, DTB window 0x54000000/512 KiB,
  ramdisk window 16 MiB; LK applies the overlay from `dtbo` (3 identical
  entries, 280 label-based fragments) and its failure path on our DTB is
  unknown; LK fb at 0x7df70000; panel NT36672; DRAM 6 GiB; LK `sbc_en = 0`
  but `lock_state 0x4` and `verifiedbootstate=green`.
- Nothing written to the device.

## 2026-10-25 — Gemian on the device, bootloader unlocked, live P0 dump

- Flashed Planet `cosmo-customos-installer-v4.zip` (sha256
  `6fc0a22e933bd36c7aabd5139d6e402f8487d91effc50e803939966195f2887f`):
  `mtk w boot,userdata linux-cosmo-boot.img,gemian-cosmocom-kde-plasma.img`.
  `boot` written (sector 1095680); the `userdata` write dropped at 3.2 %
  ("Device disconnected" after ~18 min in DA mode since the previous read).
  Retry `mtk w userdata …` caught a later preloader window and completed
  (sector 10158080, count 234006464). Android is gone; system/vendor/
  recovery and all backed-up partitions untouched.
- First boot: **red state** and a reboot loop (LK rejects the unsigned
  image while locked). `mtk da seccfg unlock`: "Detected V4 Lockstate",
  "Successfully wrote seccfg". Next boot: orange state, Gemian 4.4.146 up,
  SSH as `cosmo` over Wi-Fi.
- `bin/p0-dump.sh` run as root on Gemian: all steps rc 0 except a
  harmless `tar` "file shrank" on `memory/mblock_info`. Results in
  `docs/p0-findings.md` ("Live system"): fb stride 4352 / a8b8g8r8, LK
  `mblock-*` reserved-memory list, `lock_state = 0x3`, `boot state: orange`.
- Fix: `bin/p0-dump.sh` boot-magic read no longer warns about NUL bytes.

## 2026-10-25 — first-boot image prepared (not yet flashed)

- DTS for the LK contract (`docs/p0-findings.md`): `/memory` (exact path,
  LK rewrites it), `simple-framebuffer` in `/chosen` (0x7df70000,
  1080x2160, stride 4352, a8b8g8r8, DISP power domain), ramoops at the
  vendor pstore region with Gemian 4.4\x27s layout, vendor nodes LK reads
  (`/gpio@10005000` with `gpio_init_default`, `mediatek,scp`,
  `mediatek,lk_charger`, `reserve-memory-sspm_share`, scp_share sharing
  the mainline `scp_mem_reserved` pool). LK\x27s `mblock-*` carve-outs are
  deliberately not duplicated (Gemini: duplicate no-map hung early boot).
  M4U/SMI/larbs disabled for first boots. `dtbs W=1`: only the intended
  `/memory` unit-address warning.
- Config: fbcon rotation + TER16x32 font, ramoops/pstore console built in.
- New: `bin/mkbootimg.py` (header v0, LK addresses, refuses a cmdline
  without `bootopt=` or a ramdisk over 16 MiB), `bin/build-boot-img.sh`,
  `initramfs/init` (busybox; prints status to tty0 + kmsg, dmesg to pmsg;
  no eMMC writes). Busybox: hydra `/usr/bin/busybox` 1.37.0 (static).
- Build: `6.18.58-cosmo`, `Image.gz-dtb` sha256 `78dfae0955a0…9c6ff`;
  `boot.img` 15,990,784 bytes, sha256
  `15c6fb1d665b510424c52b3b9720c20e666a77a5ddb8c3f7b56357d865e15289`.
- Offline: header fields match the working Planet Gemian image apart
  from sizes and cmdline. `fdtoverlay` of the stock `dtbo` onto our DTB
  fails (`FDT_ERR_BADOFFSET`, no `__symbols__`), as expected: the first
  boot tests what LK does then.

## 2026-10-25 — first boot attempt: LK asserts on the overlay

- Flashed `boot` = `boot.img` sha256 `15c6fb1d…5289` (`mtk w boot`, sector
  1095680, OK). Result: black screen, no vibration, preloader every ~23 s
  (USB log 09:18:40, 09:19:05, 09:19:30).
- `mtk r expdb` (read-only) → LK log for these boots:
  `Kernel(1) zimage_size:0xe694ee,dtb_addr:…(dtb_size:0xd89d)` (ours),
  `real mdtbo index=0`, then
  `ERROR: ufdt_overlay_do_fixups():No node __symbols__ in main dtb.`,
  `ufdt_apply_overlay() failed!`,
  `panic … ASSERT at (app/mt_boot/fdt_op.c:212): 0`. AGENTS.md Q1 answered.
- Fix: `DTC_FLAGS_mt6771-cosmo-communicator := -@` (delta Makefile) and a
  no-op overlay for `dtbo` (`dtbo/cosmo-noop.dts`, one fragment on `/`,
  marker `planet,lk-dtbo = "cosmo-noop"`), packed as a DT table like stock
  (3 entries → one blob at offset 128, page 2048, v0) by
  `bin/mkdtboimg.py` / `bin/build-dtbo.sh`. Offline: `fdtoverlay` applies
  it to the new DTB (70,557 bytes) cleanly.
- New images: `Image.gz-dtb` `d6441ae0…dc95`, `boot.img`
  `14364cd4eaa3df393ab6b606921318203951569db19a6fa85bb8d30b7ae566de`,
  `dtbo.img` `c854cfe933e3e1142b7c04f62bdbd3e50cc8de6e075be0c7d605bfa13cfdfb6c`.
- Consequence: with the no-op `dtbo`, Gemian\x27s vendor DTB loses its
  overlay; restoring Gemian = stock `dtbo` + Gemian `boot`.

## 2026-10-25 — second attempt: overlay passes, LK asserts on bootargs

- Flashed `dtbo` = no-op table (`c854cfe9…6c`) and `boot` =
  `14364cd4…66de` (`mtk w dtbo,boot`, sectors 1177600 / 1095680). Loop
  again (~25 s). `expdb` is a **ring buffer**: the newest LK entries are
  not at the end; match entries by `zimage_size`.
- LK log for this image (`zimage_size:0xe6cfee`, `dtbo_size: 179`):
  `Overlay takes 5 ms` (the no-op overlay applies), then
  `panic … ASSERT at (app/mt_boot/bootargs.c:96): fdt_bootargs`: LK
  needs `/chosen/bootargs` (vendor value = the stock cmdline head).
- Fix: `bootargs = "console=tty0 console=ttyS0,921600n1"`. Also added, from
  the next LK steps on a good boot (Gemian `pl_lk`): `lk-i2c5` container
  (`id = <5>`) with `subpmic_pmu@34`, `mt6370_pmu_dts` (bled/charger;
  `intr_gpio` phandle written as `&pio`), `battery` (bat_gm30), `/odm/led@0-6`
  (led@6 = LCD backlight). Vendor i2c5 @ 0x11017000 = mainline `&i2c11`.
- New `boot.img` sha256
  `adeadd9bc0947358b7fa6d23a76e34a79b5f249fd497c83b7fff8abc964cf455`
  (DTB 80,543 bytes; no-op overlay applies offline).

## 2026-10-25 — third attempt: LK hands over, screen stays on orange

- Flashed `boot` = `adeadd9b…f455`. Result: vibration + orange-state
  screen ("will boot in 5 seconds"), then the screen stays on that frame;
  **no reset loop** (no preloader on USB for >60 s after 09:30:16). So
  LK now completes (the bootargs/vendor-data fix worked) and most likely
  jumped to the kernel.
- Open: kernel running but not visible, or stopped early. LK\x27s display
  has two OVL layers on at handoff (Gemian `pl_lk`): layer 0 = fb
  0x7df70000 pitch 4352 (our simplefb), layer 3 = DAL 0x7e878000 pitch
  4320, aen=1 alpha=255, above it. If layer 3 covers layer 0, fbcon is
  invisible.
- Test image: second `simple-framebuffer` on the layer-3 buffer; initramfs
  writes a noise band into rows 1400-2100 of every fb after fb0.
  `boot.img` sha256
  `2943617bb5712da8070dcc8e77ca209b2ab9c17dd9784d9285a82920d6dd8c01`.

## 2026-10-25 — fourth attempt: still the orange frame; RAM read via mtk

- Flashed `boot` = `2943617b…8c01` (second simplefb + noise band).
  Result: orange frame unchanged, no text, no noise band, no reset.
- No reset for minutes although LK arms its WDT ("mtk_wdt_mode_config LK
  mode value=5d"): either LK disarms it before the jump, or the kernel is
  alive and pinging it (mtk_wdt sets WDOG_HW_RUNNING).
- `mtk da peek 0x54410000 0xe0000` after a 10 s power-key reset: 94 %
  0xff, 8 distinct byte values, no ramoops `DBGC` signature: RAM does not
  survive a power-key reset (or ramoops never initialised; not
  distinguishable from this).
- Next image: cmdline `panic=5 panic_on_oops=1 softlockup_panic=1`
  (was `panic=0`); initramfs warm-reboots (`reboot -f`) 15 s after its
  status output, so the console survives in ramoops for `mtk da peek`.
  `boot.img` sha256
  `0f1571391437b1e5fa98d622ecc197513239141cd7f2e789da3c692e76588161`.

## 2026-10-25 — fifth attempt: no self-reboot

- Flashed `boot` = `0f157139…8161` (panic=5, init `reboot -f` after 15 s).
  Orange frame; no reset in >60 s (preloader 09:40:54, nothing after).
- `expdb` holds no LK entry for try3–5: LK only persists its log there when
  LK itself crashes (or the vendor kernel saves it), so a clean LK handoff
  leaves no record. Consistent with LK jumping to our kernel.
- Two readings left: (a) the kernel hangs before init; (b) init runs but
  `reboot -f`/panic reboot do not work (mainline restarts via PSCI
  SYSTEM_RESET first; the vendor ATF may not implement it).
- Next: init opens `/dev/watchdog` and never feeds it (mtk_wdt, ~31 s), a
  reset path independent of PSCI and the display.

## 2026-10-25 — sixth attempt: init never runs

- Flashed `boot` = `0d795468…5af6` (init arms `/dev/watchdog`, never feeds
  it). Orange frame, no reset for >2 min: **init never ran**. With LK
  finishing cleanly (try3–5), Linux hangs early or the handoff fails.
- Next: `fbpaint` probe (`fbpaint/fbpaint.S`, `bin/build-fbpaint.sh`)
  in place of the kernel: paints LK layer 0 green and layer 3 blue, then
  parks. `out/fbpaint/boot.img` sha256 printed by the script.
- fbpaint v1 (100-byte gzip): black screen, vibration, preloader every ~6 s:
  LK dies before the logo. `expdb` had no usable entry for it. Treated as
  a probe artifact (only the kernel size differs from try6, which reaches
  the orange frame); v2 pads the probe to the real `Image.gz` size with
  seeded incompressible filler.
- fbpaint v2 (padded, `boot.img` `4f060ddc…02a7`): **green, then a wipe
  to red**. Handoff and display work; layer 0 visible, layer 3 transparent
  above it; format is a8r8g8b8 (details in `docs/p0-findings.md`). So the
  Linux image hangs before init, before any console.
- Next (try7): simplefb format a8r8g8b8, no `power-domains` on it (binds as
  soon as simpledrm registers), layer-3 fb + noise test removed, cmdline
  `initcall_debug panic=0`. `boot.img` sha256
  `c6def8d1711dfdbfb39f2b1c8646b8bf21901ff0da8dca834583563b31444a76`.

## 2026-10-25 — try7: **Linux boots on glass**

- `boot.img` `c6def8d1…4a76` (simplefb a8r8g8b8 without power-domains,
  initcall_debug). On glass: kernel console scrolls (initcall_debug), then
  shutdown messages from the init\x27s bring-up self-reboot/watchdog.
  First mainline 6.18 kernel output on the Cosmo.
- Why earlier images showed nothing: the console had `power-domains =
  <&spm DISP>`, so simpledrm waited for the scpsys power-domain driver;
  without it the console binds as soon as simpledrm registers. (Whether
  scpsys probes at all is to be read from the log.)
- try8: init stays up (no self-reboot, no unfed watchdog) and prints its
  status every 30 s; `initcall_debug` dropped. `boot.img` sha256
  `f1b993a6b711834cf5a9fdbc44b95031732e29d91ab3a18dc76d453b7993e020`.
- try7 photo (`20261025_095831.jpg`, kept outside the repo): 8 Tux logos
  (8 CPUs online), console upright in landscape with `fbcon=rotate:3`,
  init ran (its `reboot -f` shutdown sequence at 26.7 s). The sequence
  ends at `PM: Calling printk_kthreads_shutdown` and the board never
  resets: **mainline restart (PSCI SYSTEM_RESET first) does not work with
  the vendor ATF**. So try5/try6 "no restart" were a broken reset, not a
  hang before init. TODO: restart via the mtk-wdt restart handler.
- LK\x27s orange-state text ("Your device has been unlocked…", "Orange
  State") stays on top of the console: it is drawn on OVL layer 3, which
  LK leaves enabled. TODO: clear layer 3 to transparent at boot.

## 2026-10-25 — try8 status screen; try9 = PMIC IRQ, domain supplies, USB net

- try8 (`f1b993a6…e020`) photo `20261025_101108.jpg` (outside the repo):
  init alive (30 s ticks to >180 s), MemTotal 5617908 kB, drm card0
  (simpledrm), **0 eMMC partitions**. Errors: `mt6397 1000d000.pwrap:pmic:
  error -ENXIO: IRQ index 0 not found`; `mtk-power-controller …
  power-domain@2: failed to get power supply` (the whole scpsys power
  controller fails, so anything with power-domains defers, e.g.
  13000000.syscon); `mtk-socinfo … error -ENOENT` (no socinfo efuse data,
  harmless); `cpu0: failed to get proc regulator`; cpuidle not registered
  (cpuidle.off=1). `regulator: Not disabling unused regulators`.
- try9: `&pmic` interrupt = pio 182 level-high (vendor `pmic_irq`
  `<0xb6 0x04>`, same as Kukui); `&mfg_async`/`&mfg` domain-supply as
  Kukui; `&ssusb` peripheral, high-speed, vusb33 from MT6358; config
  `USB_ETH=y` (CDC ECM, no RNDIS); cmdline g_ether MACs
  42:00:15:19:83:01/00; init: usb0 10.15.19.83, udhcpd hands .84, busybox
  telnetd. `boot.img` sha256
  `eee30d39bc6ad5696afbe01cec62d46dd5e4438e1dc01615d12d6c2d13e8308c`.

## 2026-10-25 — try9 result; try10 = mmsys for the DISP domain, diagnostics

- try9 (`eee30d39…308c`) photo `20261025_102718.jpg`: **eMMC up**
  (`mmcblk0`, `mmcblk0p1`–`p40`, `mmcblk0boot0/1`): the PMIC IRQ fix
  brought up MT6358 and its regulators. Power controller now defers at
  `power-domain@7: failed to get clk at index 1` (DISP domain clocks come
  from the mmsys driver; `MTK_MMSYS` was `m`). USB: `no usb0 after 20 s`,
  `udc:` empty (mtu3 never registered a UDC; reason not on screen).
- try10: `MTK_CMDQ=y`, `MTK_CMDQ_MBOX=y`, `MTK_MMSYS=y` (MMSYS is capped
  by CMDQ in Kconfig); init mounts debugfs and prints `devices_deferred`
  and the usb/mtu3/phy/power-controller/mmsys dmesg lines. `boot.img`
  sha256 `fcedf1f10e9fb92309b3920c7e69b508d5d550f4095f7664ff82b84e4bf4005c`.
- try9 stayed up and **a 20 s power-key hold did not reset it**:
  mtk-pmic-keys writes LP_DISABLE to the MT6358 long-press reset when
  `mediatek,long-press-mode` is absent, and PSCI reset does not work
  either. try10 now sets `&mt6358keys { mediatek,long-press-mode = <1>; }`.
- **Rule added (AGENTS.md rule 5):** never flash an image that can strand
  the device; drain-to-reboot is an absolute failure state. Build guard:
  `bin/build-boot-img.sh` refuses a DTB without
  `mediatek,long-press-mode = <1>`.
- try9 could not be escaped: 20 s+ power holds, unplugged 30-40 s holds and
  power+volume combos all failed (MT6358 long-press reset disabled by
  mtk-pmic-keys; no input, USB or working reboot in that image). The board
  is left to run the battery down; the PMIC UVLO and the pack protection
  end it in hardware. On the next USB connection Dragon restores Gemian
  (stock `dtbo` + Gemian `boot`) so the battery recharges under the vendor
  charger driver before bring-up continues with try10 (long-press fixed).
- Recovery: battery connector unplugged (back cover pries off by hand
  from the hinge side; connector under a screwed plastic plate on the
  right-hand board, no battery removal needed). On reconnect with USB on
  Dragon, mtk caught the preloader (10:59:21) and restored stock `dtbo`
  (`532e6060…3d5a`, sector 1177600) + Gemian `boot` (`74561559…2ba2b`,
  sector 1095680). Next: boot Gemian, recharge under the vendor charger.

## 2026-10-25 — try10 stranded the board again

- Flashed no-op `dtbo` + try10 (`5c8b0493…e98c`). Boot as before, `no usb0
  after 20 s`. **The 10 s power-key hold did not reset it**: the
  `mediatek,long-press-mode = <1>` fix was never verified before use.
  Evidence pointing at the cause: stock preloader log
  `[pmic_wdt_set] TOP_RST_MISC=0x1325` (bit 5 set, bit 6 clear) versus
  mainline mt6358_regs (PWRKEY_RST = bit 6, HOMEKEY_RST = bit 5). To be
  confirmed against the vendor MT6358 register definitions.
- No timer failsafe was in the image (the unfed-watchdog signal from try6
  was removed in try8; try6 also never produced a watchdog reset, so that
  path is unproven too).
- AGENTS.md rule 5 amended: two observed-working escapes, escape-only
  first boot, no standing approvals. Recovery: battery connector + Gemian
  restore (queued).
- Root cause of both strandings found offline (vendor `upmu_hw.h`): mainline
  `mtk-pmic-keys` has the wrong MT6358 bit layout and clears
  `RG_PWRKEY_RST_EN` (bit 9). Details: `docs/p0-findings.md`. Reference:
  stock long-press reset = ~8 s (measured under Gemian). After try10 the
  board did reset after 4-5 long holds, probably not via the PMIC (its
  enable was cleared); MT6370 manual reset suspected, unproven.
- Nothing built or flashed. Next image only after review: mt6358keys
  disabled, timer failsafe added, escape-only first boot.
- Group A fixes in source (nothing built for the device): `&mt6358keys`
  disabled (stock TOP_RST_MISC kept); build guard now requires that and
  forbids `long-press-mode`; cmdline `panic=10` instead of `panic=0`.
  Still open before any flash: driver audit against stock, watchdog
  failsafe (LK handoff state + init feeding), escape-test image.
- Safety audit written (`docs/safety-audit.md`). Fixes in source:
  delta `drivers/watchdog/mtk_wdt.c` (restart priority 130, above PSCI);
  init owns `/dev/watchdog` and feeds it only from its own loops;
  `cosmo.wdtest=1` escape test. Open: compare MT6358 fixed-voltage
  regulators with stock register values (Gemian, read-only, needs root).
- try11 built (not flashed): `boot.img`
  `425937dc07dd38a026b7f463398ebd974bff7f7e29706870a3ca5fd0dee8f65d`,
  escape-test `boot-wdtest.img` (adds `cosmo.wdtest=1`)
  `3083ddf30f6c11e7e8c342ad0c15eb13c324bfd0275d237860f43f49e8808a5a`.
  Delta: 3 files (DTS, DTS Makefile, `mtk_wdt.c`).

## 2026-10-25 — try11 escape test: BOTH ESCAPES OBSERVED

- Flashed no-op `dtbo` + `boot-wdtest.img` (`3083ddf3…8a5a`). Each reset
  shows on Dragon as two preloader windows ~6 s apart.
- **Watchdog (timer) escape, observed twice, no buttons:** boot 1 reset by
  itself (preloader 11:36:45); boot 2 (from 11:36:54) reset by itself at
  11:38:23, ~80 s after init armed the watchdog (longer than the 31 s
  timeout; probably the two-stage WDT mode, not investigated).
- **Power-key escape, observed:** boot 3 (from 11:38:31), power held as
  soon as ESCAPE TEST showed: reset at 11:38:57, ~26 s into the boot,
  far ahead of the ~80 s watchdog. Stock `TOP_RST_MISC` untouched by Linux.
- Paused here. Next (needs explicit yes): flash the normal `try11-boot.img`
  (`425937dc…f65d`).

## 2026-10-25 — try11–try17: USB networking works

- try11 normal image (`425937dc…f65d`): stable past 80 s with init feeding
  the watchdog. mtu3 probe failed: `clks of sts1 are not stable!`, -110.
- RAM readback of ramoops after a power-key reset: blank (94 % 0xff, no
  `DBGC`). Not a usable log channel after a cold reset.
- try12 (`e9ebbd57…`): init prints a one-page USB report after the usb0
  wait (kernel console quieted).
- try13 (`e9307882…`, `be6649b`): tphy sets U3 PHYA REG1 bit 29
  (`RG_SSUSB_VUSB09_ON`, vendor phy_init_soc). Same failure.
- Gemian (stock 4.4) reference, read-only: `regulator ext_pmic2 enable` at
  0.23 s, `ldo_va09_status` 1 (900 mV), PMIC STRUP_CON5 (0xa1e) = 0x322.
  `cache` (p37) is not mounted under Gemian.
- try14 (`2f4c2b1c…`, `c424a1d`): mt6358-regulator sets STRUP_CON5 bits
  1 and 5 (read-modify-write, stock value). Log showed `before 0x300`:
  VA09 was already on from LK (status bits 8/9 set), so not the cause.
  New log channel: init writes dmesg to the raw `cache` partition
  (name-checked, 4 MiB) at ~22 s and ~60 s; read from Dragon with
  `mtk ro 4747952128 4194304 <file>` after a power-key reset. Works.
- try15 (`7822bc11…`, `d1c750c`): mtu3 clears PW_CTRL1 HOST_PDN and
  PW_CTRL3 PCIE_PDN (vendor order) and dumps IPPC on failure:
  want 0x10501, STS1 0x1000d0f. SYSPLL, REF and SYS125 up; only the U3 MAC
  clock (bit 16) missing. Clock gates checked against vendor clk-mt6771:
  identical to mainline mt8183 (infra2 bits 1 and 11).
- try16 (`23b5c0e7…`, `b347c41`): `mediatek,u3p-dis-msk = <1>` (port is
  USB 2 only). UDC `11201000.usb` registers, g_ether ready, D+ pulled up,
  but the host never enumerated.
- try17 (`e94d8c34…`, `5bbf1e4`): tphy sets the U2PHYDTM1 force enables
  for VBUSVALID/AVALID/SESSEND (bits 13/12/10), as the vendor init does.
  **Host enumerates** `0525:a4a1` "Ethernet Gadget" (cdc_ether), DHCP
  gives the host 10.15.19.84, `telnet 10.15.19.83` gives a root shell,
  `current_speed` high-speed.
- Which of the try13–try15 changes are still needed is not yet tested
  (VUSB09_ON bit, VA09 write, HOST/PCIE_PDN clears). Candidates for
  removal one at a time now that there is a shell and log channel.

## 2026-10-25 — try18: kexec test loop

- try18 (`88b01b35…`, `c93f401`): mtk_wdt stop() is a no-op while
  `kexec_in_progress` (watchdog stays armed across kexec); initramfs has
  kexec-tools 2.0.32 (dynamic, with its libraries) and `/bin/kx`.
- Flashed hands-free: mtk queued on Dragon, `reboot -f` over telnet. The
  watchdog restart (priority 130) resets the board and mtk catches the
  preloader. After the write the board stays in download mode until a
  manual power-key reset. `mtk reset` powers the board OFF: do not use.
- PSCI: CPU_OFF works (`psci: CPU7 killed`); CPU_ON of the same CPU in
  the same kernel fails ("failed to come online"). A kexec kernel still
  brings all 8 CPUs up.
- Transfer: the Dragon firewall blocks connections from the Cosmo; push
  instead: on the Cosmo `nc -l -p 9000 > /tmp/f &`, on Dragon
  `cat f > /dev/tcp/10.15.19.83/9000`.
- **Watchdog escape across kexec, OBSERVED:** `kx /tmp/Image
  /tmp/initrd.cpio.gz cosmo.wdtest=1` at 13:53:21; board reset by itself
  at 13:54:23 (jump ~25 s, then the 31 s timeout), no buttons.
- **Normal kexec, OBSERVED:** `kx` at 14:15:48; new kernel back on USB at
  14:16:27 without the preloader, 8 CPUs online. One cycle is ~40 s.

## 2026-10-25 — try19: USB fix trimmed to two changes

- try19 (`bcde573f…`, `1129a80`): without the VUSB09_ON write, the VA09
  STRUP write and the HOST/PCIE_PDN clears. Cold boot (flash + power-key
  reset): host enumerates at 14:23:45, `udc: 11201000.usb`, 8 CPUs.
- U3 PHYA_REG1 reads 0x60000007 at Linux start without our write: bit 29
  (VUSB09_ON) is already set before Linux, as VA09 is (STRUP_CON5 0x300).
- Needed for USB device mode on the Cosmo: `mediatek,u3p-dis-msk = <1>`
  (DTS) and the U2PHYDTM1 FORCE_VBUSVALID/AVALID/SESSEND bits (tphy).
  Still carried, diagnostics only: the mtu3 IPPC dump on clock failure and
  the tphy `cosmo: u3 ...` line.

## 2026-10-25 — try20: Debian 13 (trixie) on userdata

- gemini-debian `DEVICE=cosmo` (f1b052c, 7bd7183, b148a20) built a
  headless trixie image (424 MB used; shrunk with `resize2fs -M` to 833 MB
  for the flash, grows to the 110 GB userdata on first boot). Flashed with
  the no-op dtbo and try20 (`dd2cc047…`, a5d992a); the Gemian userdata is
  replaced.
- First boot: Debian came up, but NetworkManager left usb0 unmanaged
  (its 85-nm-unmanaged.rules unmanages DEVTYPE=gadget) and the first
  cosmo-boot-ok confirmed the boot anyway, so the tripwire did not fire.
  Recovered with a rescue boot image (try20 + `cosmo.noroot`), read the
  persistent journal from the rescue shell, fixed overlay-cosmo (udev
  rule, `firewall-backend=none`, boot-ok waits for an IPv4 address on
  usb0) and copied the fixed files into the image from the rescue shell.
- Debian 13 up: SSH `atzero@10.15.19.83` (the host gets DHCP from
  NetworkManager shared mode), `systemctl is-system-running` = running,
  8 CPUs, root 110 GB.
- **Watchdog handover OBSERVED:** the journal shows systemd "Using hardware
  watchdog 'mtk-wdt' ... hardware timeout of 30s" at 3.2 s, after init
  closed its fd ("watchdog did not stop!").
- **Tripwire OBSERVED:** flag set to COSMO-TRY from Debian, `systemctl
  reboot` -> initramfs "last root boot never reported in: RESCUE
  initramfs"; `reboot -f` from rescue -> Debian again (flag RSC, then OK).
- `systemctl reboot` and `reboot -f` both reset through the watchdog.
- The Debian clock starts at the last saved time (no RTC read/set yet, no
  NTP over USB).

## 2026-10-25 — try21: hide the LK orange-state text (pre-flash check)

- Tidy first (c15cb8b): mtu3_plat.c delta removed (it held only the IPPC
  dump; stock driver again), tphy U3 register print dropped, U2 VBUS
  force bits kept. AGENTS.md rule 5 wording was already current.
- Change (21fbeb9): built-in `mtk-lk-overlay-clear` driver + DT node
  `lk-overlay@7e878000` (reg 0x7e878000 +0x8e6200 = 4320 x 2160). It fills
  OVL layer 3's buffer with zero (alpha 0) once at probe. The buffer is
  inside LK's no-map `mblock-7-framebuffer` (0x7df70000 +0x1f90000, read
  from the running Debian's /proc/device-tree), past layer 0
  (0x7df70000 +0x8f7000). Memory write only: no OVL/RDMA/DSI register and
  no panel command, so AGENTS.md rule 3 is not touched. It counts as a
  display change under rule 5, so it needs an explicit yes.
- Risk: wrong address = a stripe of garbage or nothing on screen until
  the next boot; no register state changes. Watchdog, PMIC keys, reset
  path and USB init are unchanged from try20 (apart from the removed
  debug prints).
- Escapes: power-key hold (~8 s) and watchdog, both OBSERVED on this
  kernel family (try11+, try20). Rollback: `~/cosmo-flash/try20-boot.img`
  (dd2cc047…), rescue `try20-rescue-boot.img`.
- Image: `try21-boot.img` sha256 `81c7db49a740c775123e59dd0fe705bd6f28cdec8a5e8c145a8dd9880a38614f`
  (boot only; no-op dtbo and Debian userdata stay).
- Pass: orange text gone from the console, console text intact, dmesg
  shows `mtk-lk-overlay-clear ... cleared`, Debian back on SSH.
- Result: flashed (`mtk w boot`, sector 1095680), reset by hand.
  **Orange-state text gone on glass**, console intact. dmesg at 0.197 s:
  `mtk-lk-overlay-clear 7e878000.lk-overlay: cleared [mem
  0x7e878000-0x7f15e1ff]`. Debian `running`, 8 CPUs, USB network and
  SSH back. PASS.

## 2026-10-25 — RTC year offset; try22: unbrought-up drivers kept off (pre-flash check)

- RTC: `mt6397-rtc` read 2086-10-25 00:24 while UTC was 2026-10-26 00:24
  (Gemian/stock left the time in the vendor year encoding; mainline uses
  base 1900 + `start_secs` 1968-01-02). At boot the kernel set 2086 and
  systemd reset the clock to its build epoch (2026-04-13). Rewritten from
  Linux with `timedatectl set-time` (NTP off for the call, back on):
  `/sys/class/rtc/rtc0` = 2026-10-26 00:26, matching. Debian has no
  `hwclock` (util-linux-extra). Survives-reboot check: next boot.
- NTP: the Cosmo has no route beyond usb0 and Dragon runs only a time
  client, so no NTP for now; the RTC carries time across boots.
- try21 dmesg: the Debian module set autoloads drivers for every enabled
  mt8183.dtsi node: mediatek-drm (no CRTC, components missing) with OVL,
  RDMA, COLOR, CCORR, AAL, GAMMA, mutex, mmsys bound; `mediatek-disp-pwm`
  bound to the backlight PWM (1100e000); `mediatek-mipi-tx` bound to the
  DSI PHY; panfrost bound to the GPU; WARN traces from mtk-mdp3
  (`__get_pdev_by_id`, `mdp_probe`, devm_kfree) and mtk_scp `scp_get`
  (from vcodec). Display unaffected on glass, but this is outside rule 3.
- Change (8eace9c): disable &svs, &pwm0 (disp-pwm), &mipi_tx0, &gpu,
  &mmsys, OVL/RDMA/COLOR/CCORR/AAL/GAMMA/DITHER/mutex, the six mdp3
  nodes, vcodec dec/enc and the JPEG encoder. Thermal stays on.
- Risk: drivers that were bound simply do not probe; none of them had
  written display state (no CRTC; disp-pwm and mipi-tx write only on
  enable). LK's scanout, backlight and clocks stay as LK left them
  (clk/pd/regulator_ignore_unused). Display-adjacent, so explicit yes.
  Watchdog, PMIC keys, reset path unchanged.
- Escapes: power-key hold and watchdog, OBSERVED on this kernel family.
  Rollback: `try21-boot.img` (81c7db49…).
- Image: `try22-boot.img` sha256 `5ad4ed103cd06b086390f4b9108005f88fa06df3e734845bde5b2d962131de6a`.
- Pass: console and backlight as before, no orange text, dmesg free of
  the mdp3/scp WARNs and of mediatek-drm/disp-pwm/mipi-tx/panfrost
  binds, RTC reads the correct UTC after the reboot, Debian on SSH.
- Result: try22 flashed and booted. 0 WARN traces; mediatek-drm,
  panfrost and disp-pwm not bound; `systemctl is-system-running` =
  running; RTC after the reboot = 2026-10-26 00:34:39 UTC, matching
  Dragon (RTC fix holds). PASS.

## 2026-10-25 — try23: built-in keyboard (pre-flash check)

- Live pin state (try22, debugfs `pinctrl_paris/pins`): GPIO50/51 and
  GPIO105/106 in mode 1 (SCL3/SDA3, SCL4/SDA4) with pull-ups; GPIO12
  (AW9523 INT) GPIO input, pull-up, high; GPIO175 (AW9523 HWEN) and
  GPIO109 (AW9524 HWEN) GPIO outputs driven **low**: both expanders held
  in reset after LK. (This debugfs prints mode + 8.)
- Vendor `k71v1_64_bsp.dts`: aw9523_key HWEN GPIO175, INT GPIO12;
  aw9524_key HWEN GPIO109. Stock I2C: 4-005b aw9523 "Integrated
  keyboard", 3-005b aw9524. The vendor driver sources
  (`drivers/misc/mediatek/aw952x`) are not in the gemian 4.4 tree.
- Change: `&i2c4` on at 100 kHz with `awinic,aw9523-pinctrl` @5b
  (INT GPIO12 falling edge, reset GPIO175 active-low); `gpio-matrix-keypad`
  8 rows (P0) x 7 cols (P1), keymap from the Gemini PDA, interrupt
  driven. CONFIG_PINCTRL_AW9523=y, CONFIG_KEYBOARD_MATRIX=y. AW9524
  untouched (i2c3 stays off, GPIO109 stays low).
- Risk: I2C traffic on i2c4 (also carries camera parts, all unpowered)
  and GPIO175 driven high (vendor running state). No reset, watchdog,
  PMIC-key or display change: standing approval.
- Escapes: power-key hold and watchdog, OBSERVED. Rollback:
  `try22-boot.img` (5ad4ed10…).
- Image: `try23-boot.img` sha256 `e7b7c5dcc81918b59d44bb79bc19de01ea48ed4c28deaed8ee6d593929474b80`.
- Pass: aw9523 probes, an input device appears, key presses give events
  (`/dev/input/event*`), Debian back on SSH.
- Result: try23 booted (Debian up), but `aw9523-pinctrl 4-005b: Failed to
  read 2: -110`, probe failed; keypad deferred on it; GPIO175 still low.
  Cause: pinctrl-aw9523 treats `reset-gpios` as "1 = run" (requests it
  GPIOD_OUT_HIGH, regmap reads the registers back, then pulses 0 -> 1).
  Described active-low, logical 1 drove GPIO175 low, so the chip sat in
  reset during the readback. FAIL.

## 2026-10-25 — try24: AW9523 reset polarity (pre-flash check)

- Change: `reset-gpios = <&pio 175 GPIO_ACTIVE_HIGH>`. Nothing else.
- Risk, escapes, rollback as try23 (standing approval; rollback
  `try22-boot.img`).
- Image: `try24-boot.img` sha256 `db62c800fae595b7f4ef043c3d10104b5a85b8916bd835b1c92077b6725fdc3f`.
- Pass: as try23.
- Result: try24 booted; GPIO175 now high (chip out of reset), but the
  readback still fails (-110, ~4 s). Manual rebind: same. `/proc/interrupts`
  shows **0** interrupts for 11008000.i2c, so the controller never
  completes a transfer. Clock gates match the vendor (infra0 bit 12,
  infra1 bit 18, infra2 bit 21). Vendor mt6771.dts gives i2c2 and i2c4
  `ch_offset_default = <0x100>` / `ccu-ch-offset = <0x200>`: multi-channel
  controllers, AP channel at +0x100. FAIL.
- Also seen (since try22): scpsys (`10006000.syscon:power-controller`)
  defers forever, with mfgcfg and the AFE waiting on it: the mt8183 DISP
  power domain takes mmsys clocks and &mmsys is now disabled. Power
  domains stay as LK left them (pd_ignore_unused). To fix before GPU or
  audio bring-up.

## 2026-10-25 — try25: i2c4 at the AP channel offset (pre-flash check)

- Change: `&i2c4` reg = 0x11008100 +0x100 (AP channel), DMA reg as before.
- Risk, escapes, rollback as try23 (standing approval; rollback
  `try22-boot.img`).
- Image: `try25-boot.img` sha256 `10c28ea28be42bc0a6f09b048f7d6e8308031155be30db6f3ff6b9248193afa6`.
- Pass: i2c4 interrupts > 0, aw9523 probes, keypad input device appears.
- Result: try25 **keyboard alive**: aw9523 probes, `input0` "keyboard",
  matrix IRQs count. One gpiolib WARN ("Ignoring 3 default trigger":
  pinctrl-aw9523 sets girq->default_type with an OF irqchip; harmless).
  Key walk (raw evdev capture, scan = row*8+col): letters, Tab, Enter,
  shifts, Ctrl, Alts, Space, arrows, comma, dot, apostrophe, 1, 3, 8, 9,
  0 match the Gemini map. Never seen: 2, 4, 5, 6, 7 (Gemini (0,1),
  (0,3)-(0,6)), Backspace (6,2), P (6,3). Every column-0 key (U, S, J,
  comma, apostrophe) also reports (0,0) "1". PARTIAL.

## 2026-10-25 — try26: keyboard wiring diagnostic (pre-flash check)

- Change: matrix 8 x 8 (col 7 = AW9523 P1_7 added); the 12 positions the
  Gemini map leaves empty get KEY_F13..F24 so every position is
  identifiable; AW9524 on `&i2c3` (base 0x1100f000, no channel offset)
  probed with the AW9523 driver, reset GPIO109 active-high (vendor
  hwen high). The driver sets all its pins to inputs, or stops at a
  chip-ID mismatch (logged).
- Risk: AW9524 leaves reset (stock running state); i2c3 also carries
  FUSB301A, PN544 NFC and SiI9022 HDMI, none described. Standing approval.
- Escapes as before. Rollback: `try25-boot.img` (10c28ea2…).
- Image: `try26-boot.img` sha256 `15f843f1c1fda1d2ca6390a71a61656d64bd1193d973497075521e38f8a21025`.
- Result: try26: AW9524 probes with the AW9523 driver (chip ID 0x23,
  no error), GPIO109 high. Key walk: 2, 4, 5, 6, 7, P, Backspace and Esc
  still give nothing (col 7 and the fillers never fire); U still also
  reports (0,0); Fn = (4,3) (KEY_RIGHTALT in the Gemini map). The vendor
  DTS gives the AW9524 no interrupt line, so it is most likely extra
  matrix columns.

## 2026-10-25 — try27: AW9524 pins as matrix columns (pre-flash check)

- Change: col-gpios += AW9524 0..15 (columns 8..23; 8 x 24 matrix,
  row_shift 5, scan = row*32 + col). Unmapped positions still emit
  MSC_SCAN, which the capture decodes. matrix_keypad drives one column
  at a time while scanning (inactive columns are inputs), all columns
  low when idle: no two outputs at different levels.
- Risk: AW9524 pins become outputs (low when idle). If one of them is not
  a matrix line, it is held low while the keypad is idle. Standing
  approval. Rollback `try25-boot.img`.
- Image: `try27-boot.img` sha256 `33f2dc021d3d9fcb6c52f35f353c45699e64e5f62cdfeac191c6be2f6df9d622`.

## 2026-10-25 — keyboard: stop guessing, read the stock driver

- try27 (AW9524 pins as matrix columns) was flashed but not booted: the
  theory was wrong. Stock evidence:
  - The stock Gemian kernel (`boot-gemian-restore.img`, build
    `cosmo-linux-kernel-0.1+0~20210419192349.29~1.gbpe4734b`) holds the
    aw9523 keymap table (28-byte entries: name[12], code, state, row, col):
    8 rows (P0) x 7 columns (P1_0..P1_6), **identical to the Gemini PDA
    map**. The matrix wiring is the same; the dead keys (2, 4-7, P,
    Backspace) and the column-0 ghosting of (0,0) are a scan or electrical
    difference, not a keymap one.
  - The stock aw9524 driver registers `kbd_backlight` and `aw9524_led_proc`:
    the AW9524 is the keyboard backlight LED driver, not part of the matrix.
  - Esc is in neither table (stock input devices include `mtk-kpd`).
- Vendor sources: `drivers/misc/mediatek/aw9523/aw9523_key.c` and
  `aw9524/aw9524_key.c` in gemian/cosmo-linux-kernel-4.4 (in git; extract
  with `git show HEAD:<path>` from a sparse clone). Vendor aw9523 scan:
  P1 mask 0x7f, P1_7 kept as an output driven low; per column: P1_CONFIG
  read-modify-write, P1_OUTPUT low on that column, read P0_INPUT. Mainline
  pinctrl-aw9523 leaves P1_7 as an input.
- Next: read both vendor drivers in full and compare with mainline
  (pinctrl-aw9523 init + matrix_keypad scan) before the next image.
- Device restored to try25 (`10c28ea2…`).

## 2026-10-25 — keyboard: stock driver read, live register tests

- Both vendor drivers and the stock DTB/dtbo read; findings with receipts in
  `docs/keyboard-stock.md`. Stock EINT 12 is level-low; i2c4 400 kHz;
  AW9524 = cover RGB LEDs (`kbd_backlight` is SoC PWM1 + GPIO178).
- `tools/aw9523-stock-scan.c`: stock (A), stock with P1_7 an input (B) and
  the mainline register sequence (C) from userspace all read every key,
  including the dead ones. The real driver (D) lost 2, 3, 4 that run.
  Fault is in the kernel interrupt path, not wiring or scan order.
- No image flashed. Repo DTS still carries the try26/27 diagnostics; revert
  to the try25 keyboard node before the next build.

## 2026-10-25 — try28: AW9523 keyboard driver following the stock scan (pre-flash check)

- Change: new `drivers/input/keyboard/aw9523-keypad.c`
  (`awinic,aw9523-keypad`, CONFIG_KEYBOARD_AW9523=y) replaces
  pinctrl-aw9523 + gpio-matrix-keypad (CONFIG_PINCTRL_AW9523 and the
  matrix-keypad node dropped). Scan as vendor `aw9523_key.c`
  (docs/keyboard-stock.md): chip INT off while scanning, one P0 read per
  column, 10 ms rescans while keys are down, P1_7 output low. DT: EINT 12
  `IRQ_TYPE_LEVEL_LOW` and GPIO12 pull-up (stock dtbo fragment@59,
  `aw9523pin`), reset GPIO175 active-low (stock hwen_low = reset), keymap
  as before with (4,3) = KEY_LEFTMETA (stock). DTS reverted to the try25
  file first (try26/27 diagnostics removed). i2c4 stays at 100 kHz.
- New kernel config: explicit yes required (AGENTS.md rule 5).
- Risk flags: no PMIC keys, watchdog, reset path or display change. A
  driver fault means no keyboard; an oops panics (panic_on_oops) and the
  watchdog resets the board. Suspend/resume path not exercised.
- Escapes: power-key hold (~8 s) and watchdog reset, both observed on the
  try11+ kernel family, unchanged here. Rollback: `try25-boot.img`
  (10c28ea2…).
- Build: clean, no warnings; DTB W=1 clean.
- Image: `try28-boot.img` sha256 `e2196b542ff1648c26e9d70cee0c61bb68ff781b229d8b343775a7a3b5b9fd94`.
- Pass (fixed in advance): Debian back on SSH; `4-005b` bound to
  aw9523-keypad, "Integrated keyboard" input device; the key walk (2, 4,
  5, 6, 7, P, Backspace, U, S, J, 1, 3, Fn) gives every key once at its
  stock position, no (0,0) on column-0 keys; Ctrl+Shift+Z gives
  Ctrl+Shift+Z. Fail: any key missing or extra.
- Result: try28 **keyboard works**: `4-005b` bound to aw9523-keypad,
  "Integrated keyboard"; every key reported (key walk on the device). Fn emits
  KEY_LEFTMETA, which the headless console does not use as a modifier
  (Fn layer = userspace keymap, see below). Found: EINT 12 fired ~62/s
  while idle (626 in 10 s).
- INT stuck low (2026-10-25, driver unbound, `tools/aw9523-stock-scan reg`
  + pinctrl debugfs GPIO12 input bit): after the stock init GPIO12 stays
  low after a P0_INPUT read and goes high after a P1_INPUT read, with the
  P1 interrupt masked. The scan's port-1 writes latch INT; only a P1 read
  clears it. The vendor driver never reads P1.
- Fn layer in stock userspace: Gemian xkeyboard-config
  `symbols/planet_vndr/cosmo` maps `<LWIN>` (KEY_LEFTMETA) to
  ISO_Level3_Shift (Mod5); level 3 = Fn layer, level 4 = Fn+Shift.

## 2026-10-25 — try29: release the AW9523 INT line when idle (pre-flash check)

- Change: aw9523-keypad reads P1_INPUT before P0_INPUT when going idle.
  No config or DTS change: standing approval.
- Risk, escapes, rollback as try28 (rollback `try28-boot.img` e2196b54…,
  `try25-boot.img` 10c28ea2…).
- Image: `try29-boot.img` sha256 `f29ea6bb49dba72ebd06f76bc67eb3db63b8a2ddb0cd523f414b35d8deb7b050`.
- Pass: EINT 12 count stays flat while idle (10 s); every key still
  reported once. Fail: idle interrupts or a lost key.
- Result: try29 **PASS** for the driver: EINT 12 count 0 over 10 s idle
  (try28: ~620); keys reported (key walk on the device).
- Fn layer (rootfs, gemini-debian a5f630b, a2dd408): console-setup with
  xkb layout `cosmo`, variant `us` (trimmed Gemian planet_vndr/cosmo);
  Fn = KEY_LEFTMETA = AltGr on the console (dumpkeys: keycode 125 =
  AltGr). Installed live on the device (same files as the repo).
  console-setup also replaced the console font (Fixed 8x16); set to
  Terminus 16x32 like the kernel's fbcon font.
- OPEN: Fn works but the Fn-layer symbols do not match this unit's
  US/JPN silkscreen (key walk on the device). Next: walk the silkscreen key by key
  and correct the `cosmo(us)` symbols (no Kana group).
- OPEN: Esc = PMIC power key on stock (hal_kpd.c: KEY_ESC, KEY_POWER
  with Fn); mtk-pmic-keys stays disabled (AGENTS.md rule 5).

## 2026-10-26 — power-off: stock path read (no code, no flash)

- Stock power-off written up with receipts in `docs/poweroff.md`: the cut is
  MT6358 `PPCCTL0` 0xa08 bit 0 (`RG_PWRHOLD`) = 0 after the RTC/BBPU
  sequence; if power has not dropped after ~1.1 s (or a charger is
  present) stock does a watchdog reset with `WDT_MODE` bit 4 cleared.
- Why mainline reboots also unplugged: nothing in mainline writes
  `PPCCTL0`; PSCI SYSTEM_OFF is ignored; the watchdog reset that follows
  keeps LK's bit 4 ("bypass power key"), so LK boots Linux again.
- OPEN: device read of `WDT_MODE` and `PPCCTL0` (device not connected
  this session); pre-flash check for a power-off handler.
- Stock baseline (Gemian): power-off unplugged stays off, power key boots:
  PASS. Register values while running recorded in `docs/poweroff.md`.
- Found: RTC year encoding differs between mainline (base 1900, max 2027)
  and stock (base 1968): Gemian shows 2094 after mainline set the clock.

## 2026-10-26 — try30: MT6358 power-off handler (pre-flash check, NOT flashed)

- Change: new `drivers/power/reset/mt6358-poweroff.c` (+ Kconfig,
  Makefile), MFD cell `mt6358-pwrc` in `mt6397-core.c`, DT node
  `&pmic/pwrc` (`mediatek,toprgu = <&watchdog>`),
  `CONFIG_POWER_RESET_MT6358=y`. Sequence = vendor `hal_rtc_bbpu_pwdn()`
  in the power-off prepare stage, `RG_PWRHOLD` = 0 in the power-off stage
  (priority 192, before PSCI at 0), then after 1.1 s a TOPRGU reset with
  `WDT_MODE` bit 4 cleared (vendor `arch_reset(0, "charger")`).
  Receipts: `docs/poweroff.md`.
- Normal boot: probe reads `PPCCTL0` once; no writes. Reboot path
  unchanged (power-off handlers only).
- Image: `try30-boot.img` sha256
  `9ddfbc207f13dd9154126118d56e826ce60671720bc717025c97dff7b71c9202`
  (kernel Image.gz-dtb `bfc2552a…`). Rollback `try29-boot.img` f29ea6bb….
- PMIC/power path: not covered by the standing flash approval.
- Flashed 2026-10-26 (explicit OK): `mtk w boot,dtbo,userdata` = try30
  (9ddfbc20…, sector 1095680), no-op dtbo (c854cfe9…, 1177600), Debian
  rootfs `cosmo-debian-rootfs.img` (85ee0b3e…, 10158080).
- That rootfs image predates gemini-debian b148a20 (built 16:14, fix
  16:54 on 2026-10-25): usb0 unmanaged again. Recovered from the console
  (`nmcli device set usb0 managed yes`, temporary manual method), then
  installed the five b148a20 overlay files; usb0 back in shared mode.
  The image in gemini-debian `out/` still needs a rebuild.
- Gate: `mt6358-pwrc: power-off ready (PPCCTL0 0x1, TOPRGU mapped)`.
- Test A (USB unplugged, `systemctl poweroff` on the console): **PASS**.
  Stayed off; the power key (~4 s) booted Debian. Before try30 every
  power-off rebooted into Linux.
- Not yet shown: whether the power hold cut power directly or the 1.1 s
  fallback reset ran and LK powered off (both end "off" without a
  charger). The journal stops before the handler; LK's expdb ring had no
  entry for this boot yet and no watchdog boot reasons.
- LK also reads the RTC year with base 1968 (expdb: `Current RTC
  time:[2094/10/26 …]`), like the vendor kernel.
- OPEN: Test B (USB plugged in, expected LK charging mode / boot).

## 2026-10-26 — power foundation: stock capture, back to mainline, S1

- Stock reference (Gemian, read-only): docs/power-stock.md; plan:
  docs/power-plan.md. Charger values captured live on a PC port (CDP), two
  Anker wall chargers (DCP) and a USB-C PD laptop charger.
- Back to mainline: gemini-debian `DEVICE=cosmo` rootfs rebuilt on Hydra
  (a2dd408, includes the b148a20 usb0 fix; 3 GB image sha256 `9763f1c0…`,
  shrunk with `resize2fs -M` to 722 MB, `4b551b9e…`). Flashed (explicit
  OK): `mtk w boot,dtbo,userdata` = try30 (9ddfbc20…), no-op dtbo
  (c854cfe9…), rootfs. usb0 came up managed without manual steps.
- Efuse on try30 (`/sys/bus/nvmem/devices/nvmem0`, offset 0x180):
  `02954977 a21e314a a754aa20` = stock devinfo 100 / 101 / 102 (Gemian
  dmesg `[calibration] temp0=0xa21e314a, temp1=0x2954977, temp2=0xa754aa20`).
  The mt8183 V1 field layout in auxadc_thermal.c matches stock mtk_tc.c.
- S1 (measure only): `&i2c11` 400 kHz with `pmic@34` (`mediatek,mt6370`,
  GPIO10 level-low) and only the `adc` child; `MFD_MT6370`,
  `MEDIATEK_MT6370_ADC`, `MEDIATEK_MT6359_AUXADC` built in; charger,
  backlight, LEDs, regulators, TCPC drivers not built. Image `boot-s1.img`
  sha256 `91dcb53d95e3df88c003c289aa80f04b07179c45c96ca67f628894d6981517c2`
  (Image.gz-dtb `fa24a30a…`). Flashed (explicit OK): `mtk w boot`.
- S1 result: **PASS**.
  - Boot + usb0 OK; MT6370 core probed (`11-0034` regmap), `mt6370-irqs`
    on EINT 10: 0 interrupts after 120 s.
  - Charger registers (regmap debugfs, mainline offset +0x100) = LK's setup,
    untouched: AICR 0x113 = 0x22 (500 mA), CV 0x114 = 0x5a (4.35 V), ICHG
    0x117 = 0x10 (500 mA), IEOC 0x119 = 0x3c (250 mA), CHGCTRL2 0x112 =
    0x0b (TE off), timer 0x11c = 0x02 (on, **4 h**: the safety audit said
    12 h, corrected), WDT 0x11d = 0x52 (off), JEITA 0x120 = 0x00, IR comp
    0x12c = 0x40 (0).
  - VBAT: MT6370 `vbat` 818 x 5 mV = 4.090 V; MT6358 `bat_adc` 24765 x
    5400 / 32768 = 4.081 V.
  - Battery temperature: MT6358 `batt_temp` 907 x 3600 / 4096 = 797 mV,
    `bif_v` 2.809 V -> R = 24 k x 797 / (2809 - 797) = 9.5 kOhm -> about 26 C.
  - MT6370 `temp_jc` (38 - 20) x 2 = 36 C; `ibus` 400 mA, `ibat` 0 (PC
    port, LK's 500 mA input limit covers only the system load).
  - MT6358 `cdt_v` read times out (-ETIMEDOUT); not used.
  - Rootfs still carries the old `mt6359-auxadc.ko`: "Driver
    'mt6359-auxadc' is already registered" at boot, harmless.
  - Escape: power-key ~8 s hold reset the board and Debian booted again
    (observed on S1).

## 2026-10-26 — power S2: SoC thermal, critical trip

- Change: `MTK_THERMAL=y`, `MTK_SOC_THERMAL=y` (config only; thermal node and
  zones from `mt8183.dtsi`). Image `boot-s2.img` sha256
  `480893fc6d97e458cac45ba0300360aed424410934b4836c9a3ef08bd3b30bd2`.
  Flashed (explicit OK): `mtk w boot`.
- Stock comparison (vendor `thermal/mt6771/src/mtk_tc.c:97-118`): controller
  0 = TS_MCU5, TS_MCU4; controller 1 = TS_MCU1-3, TS_ABB; offsets 0x0 /
  0x100; AUXADC channel 11. Mainline mt8183 data (`msr` / `adcpnp` tables)
  places the sensors in the same slots. Difference: TSABB mux value 0 in
  mainline vs `TEMPADC_ABB` 0x10 in stock (`tscpu_settings.h:173-178`), so
  the sixth sensor reads TS1 again. mt8183 data has no APMIXED buffer write.
- Pre-flash prediction was wrong: mainline 6.18 `mtk_thermal_probe`
  registers only sensor 0 (`devm_thermal_of_zone_register(..., 0, ...)`),
  whose reading is the maximum over the bank (`mtk_read_temp`). Result: one
  zone, `cpu-thermal`, critical 115 C on the hottest sensor; the six
  per-sensor zones of mt8183.dtsi (100 C critical) are not bound. Check 2
  (7 zones) failed as written; check 3 (per-sensor spread) not measurable.
  Stock: 117 C hardware reset on the SoC sensors; its 100 C reset belongs
  to mtktsAP, a board thermistor, not the SoC sensors. 115 C kept.
- Readings: `cpu-thermal` 38.4 C idle after boot (stock tzts1-5 idle
  34-38 C). No trip events.
- Shutdown test: `systemd-run --on-active=90` writing 116000 to
  `thermal_zone0/emul_temp`, USB unplugged. Journal (boot -1): 17:01:12.715
  `cpu-thermal: critical temperature reached`, `reboot: HARDWARE PROTECTION
  shutdown (Temperature too high)`, orderly power-off finished 17:01:13.5;
  the board stayed off, the power key booted it. **PASS.**

## 2026-10-26 — power S3: MT6370 charger as stock (PARTIAL)

- Change: `CHARGER_MT6370=y`, `GENERIC_ADC_THERMAL=y`; whole-file delta
  `drivers/power/supply/mt6370-charger.c` (mainline + Cosmo policy); DTS:
  charger node under the MT6370 (`pmic@34`), `/cosmo-battery`
  (simple-battery: 4.40 V, IEOC 150 mA, ICHG max 2.0 A, 4220 mAh),
  `/thermal-sensor-battery` (generic-adc-thermal on MT6358 BAT_TEMP, stock
  10 k NTC table; values in mV x 4096 because the mt6359-auxadc scale is
  full-scale mV), zone `battery-thermal` (critical 60 C).
- Policy: CV, IEOC, ICHG ceiling from the battery node; TE on; timer 12 h;
  charger WDT off. Input/charge by port type: SDP 500 mA, CDP 1.5/1.5 A,
  DCP 3.2/2.0 A, other 500 mA (ICHG floor 900 mA, mainline workaround).
  Battery temperature polled every 10 s: stop >= 55 C or < -10 C, resume
  < 50 C / >= 0 C; unreadable temperature = charging off.
- Image `boot-s3.img` sha256
  `bd355939ce7f195511d01949da7e4b97e63fb32ffd66321c3ea5d9d6ff3aa26f`.
  Flashed (explicit OK): `mtk w boot`.
- Results against the pre-flash check:
  1. Boot + usb0: PASS.
  2. Probe line `CV 4400000 uV, IEOC 150000 uA, ICHG max 2000000 uA,
     timer 12 h`: PASS.
  3. Registers: CV 0x114 = 0x64, timer 0x11c = 0x82, IEOC 0x119 = 0x1c
     (150 mA), CHGCTRL2 0x112 = 0x1b (TE on): PASS.
  4. IBAT > 0: NOT SHOWN. `ibat` 0, `ibus` 400 mA at the 500 mA input
     limit (same as S1: the system load takes it all).
  5. Emulated 56 C: `Not charging`, health Overheat, CHG_EN 0; 49 C:
     charging resumed: PASS.
  6. Emulated -11 C: stopped, health Cold; 1 C: resumed: PASS.
  7. Wall charger 3.2 A / 2.0 A: FAIL. Anker PowerPort II, both USB-A
     ports, and the Dragon PC port all read USBSTATUS1 0x127 = 0x34
     (status 3 = SDP non-standard, DCDT bit set) -> SDP, 500 mA.
- Detection notes: at boot USB is already attached, `pwr_rdy is same(1)`,
  BC1.2 does not run (0x127 = 0x60 left from LK, status 6 = outside the
  enum; port type Unknown, 500 mA). After a replug BC1.2 runs and usb0
  comes back each time. Every port giving the same DCD timeout points at
  the SoC USB PHY staying attached (D+ pull-up from the gadget) during
  detection; stock detaches it (`Charger_Detect_Init`/`Release`). Stock
  maps non-standard to 2.05 A; mainline maps it to SDP. Kept at 500 mA
  until detection works.
- Rootfs carries old `generic-adc-thermal.ko`: "already registered" at
  boot, harmless (as `mt6359-auxadc` in S1).
- MT6358 `in_temp1_raw` read once by mistake: timed out (-ETIMEDOUT); no
  AUXADC reset followed. Skip that channel as well as `cdt_v`.
- Device left on S3. Next: S3b, BC1.2 with the PHY detached as stock.

## 2026-10-26 — power S3b: BC1.2 with the USB PHY handed over (PASS)

- Cause of the S3 failure, stock first: the vendor MT6370 driver wraps
  every BC1.2 run in `Charger_Detect_Init` / `Release`
  (`pmic/mt6370/mt6370_pmu_charger.c:735`), which on mt6771 is
  `mu3phy/mt6771/mtk-phy-asic.c:1197-1260`: set, then clear,
  `RG_USB20_BC11_SW_EN` (USBPHYACR6 bit 23). `ssusb_sif2` = 0x11f40000,
  U2 COM bank + 0x300, so the register is 0x11f40318 (mainline tphy uses
  the same layout and only clears the bit, `phy-mtk-tphy.c:857`). Live
  value on S3: 0x001004f2 (bit 23 = 0).
- Live check on S3 (before any build): bit set by hand through /dev/mem,
  auto-cleared by a script, then a plug into the Anker PowerPort II:
  USBSTATUS1 0x127 = 0x48 (DCP), DEVICE_TYPE 0x122 = 0xd4, AICR 0xfa,
  ICHG 0x4c, IBAT +1.3 A: all equal to the stock DCP dump. Without the bit
  the same port reads 0x34 (non-standard, DCD timeout).
- Change (delta `mt6370-charger.c`, DTS `cosmo,u2phy-bc11-reg =
  <0x11f40318>`): bit set before USBCHGEN is raised; cleared when the
  result is in, on detach, on error, and after 2 s at the latest
  ("BC1.2 result late" warning). A result of "under going" waits for the
  next attach_i (vendor behaviour). USBCHGEN is cleared before it is set,
  so a run always starts fresh. At probe, a pending attach_i from LK is
  flushed and the state reset to detached, so VBUS present at boot runs
  BC1.2 again. Non-standard = vendor NONSTANDARD_CHARGER, 2.05 A input /
  min(2.05 A, ceiling) charge.
- Image `boot-s3b.img` sha256
  `333bf519230433080dde0941014c03a2f3838b21b2856ff058034bd9766575fd`.
  Flashed (standing OK, user asked to queue it): `mtk w boot`.
- Results:
  1. Boot + usb0: PASS (`BC1.2 with USB PHY handover (0x11f40318)`).
  2. Cold boot on the Dragon PC port: stale LK result discarded
     (`port type 0`), fresh run `port type 1` (SDP), 0x127 = 0x20: PASS.
  3. Replug on Dragon: SDP again, usb0 back: PASS.
  4. Anker PowerPort II (high-power USB-A port): `port type 2: input
     3200000 uA, charge 2000000 uA`, 0x127 = 0x48, IBAT +1.3 A, IBUS
     1.8 A: PASS. S3 checks 4 and 7 are now met.
  5. 0x11f40318 read 0x009004f2 for ~0.4 s around each run and 0x001004f2
     after every one (boot, replug, wall, back to Dragon): PASS.
  6. Emulated battery temperature 56 / 49 / -11 / 1 C: stop / resume /
     stop / resume: PASS.
- Note: stock's PC-port dump was CDP (1.5 A); the Dragon port reads SDP
  under mainline. Stock's dump may have been taken on a different port.
- Device left on S3b.

## 2026-10-26 — power S4a: MT6358 fuel gauge, measurements only (COMPLETE)

- Stock first: `pmic/mt6358/v1/mt6358_gauge.c` `fgauge_read_current`
  (:882) and `fgauge_get_coulomb` (:1098). Handshake FGADC_CON1 (0xd0a)
  [3:0] = 0x1, wait LATCHDATA_ST (bit 15), read, 0x8, wait bit 15 = 0,
  0x0. Current 0xd8a (381.470 uA/LSB, raw > 32767 = discharge as 65535 -
  raw); CAR 0xd14/0xd16 (20 bits + sign, 108.507 uAh/LSB, discharge as
  0xfffff - car); CAR_TUNE 930 on both.
- Live, before the build (read only): FGADC_CON0 0x2129 (FG_ON; stock
  live 0x2529, bit 10 ZCV_DET_EN set by stock's gauge code), CAR about
  -0.1 mAh (counter reset at boot). LK's `/chosen` atags are ASCII:
  `atag,fg_swocv_v` "39527" (3.9527 V), `atag,fg_swocv_i` "-5835"
  (-583.5 mA). The stale latched current 0xf987 converts to -587 mA with
  the vendor formula, matching LK.
- Change: new `drivers/power/supply/mt6358-gauge.c` (+ delta Kconfig /
  Makefile, `CONFIG_BATTERY_MT6358_GAUGE=y`), MFD cell `mt6358-gauge` in
  the `mt6397-core.c` delta, DT node `gauge` under `&pmic` (batadc
  io-channel, monitored-battery, `power-supplies = <&mt6370_chg>`,
  `mediatek,car-tune = <930>`). One handshake per read for current and
  charge; the driver refuses to load if FG_ON is clear.
- Image `boot-s4a.img` sha256
  `4bcee6134a67469584d4b805d2235bdeb18493a53fce1395100d15ca4bba69e1`.
  Flashed (explicit OK): `mtk w boot`.
- Results:
  1. Boot + probe `FGADC_CON0 0x2129, car-tune 930: current -170642 uA,
     charge -302 uAh`: PASS.
  2. FGADC_CON0 0x2129 and FGADC_CON1 0x0000 after ~200 reads, no read
     errors, no AUXADC timeouts: PASS.
  3. Current vs MT6370 IBAT on the Anker PowerPort II: gauge 1.21 -> 1.04
     A, MT6370 1.30 -> 1.10 A; mean ratio 0.943 (1.014 without CAR_TUNE).
     Over the 5 % limit set in advance; accepted by the user with the
     vendor 0.93 kept (which reference is right is open).
  4. Voltage 4.0465 V vs MT6370 4.055 V: PASS.
  5. Charge counter over 780 s of charging: +246.7 mAh vs 243.1 mAh from
     the current samples (1.5 %): PASS.
  6. Temperature = battery-thermal: PASS.
  7. Status Charging (wall) / Discharging (unplugged) / Not charging
     (Dragon port, 500 mA does not cover the load): PASS.
- Finding: battery-thermal stepped from 24.5 C to 15.4 C about 3 min into
  the charge, rose slowly to 15.8 C over 2 min, then stepped back to
  25.0 C. Stock's BAT_TEMP path differs from ours: live VBIF pull-up
  voltage (`RBAT_PULL_UP_VOLT_BY_BIF`, `mtk_battery.c:1068`), an IR
  compensation with the gauge current (`force_get_tbat_internal`), a
  re-read filter on jumps over 100 mV (`pmic_auxadc.c:707-713`,
  `bat_temp_filter`) and a 5 C / 20 s jump warning. Not traced; the
  filter goes into S4b, the trace is a stretch goal.
- Device left on S4a.

## 2026-10-26 — power S4b: state of charge + BAT_TEMP guard (PASS)

- Stock first: the vendor computes the state of charge in a closed
  userspace daemon (`fuelgauged`), so the method is ours (docs/power-plan.md
  S4). The 25 C profile LK reads (`battery0_profile_t1`, 100 points of
  mAh x 10 / mV x 10 / R x 0.1 mOhm) gives 4276 mAh to 3.4 V; resampled
  every 5 % into `ocv-capacity-table-0` on `/cosmo-battery`;
  `factory-internal-resistance-micro-ohms` = 171000 (median R).
- Change, gauge (`mt6358-gauge.c`): start value = OCV table at V - I x R
  (median of 5 samples); then counted charge against
  `cosmo,charge-full-microamp-hours` = 4050000 (Gemini measurement, same
  cell); anchors: 100 % on charger status Full, 0 % below 3.40 V, at most
  3 % below 3.45 V; 99 % shown until the charger reports done; 20 s poll
  plus charger events. New values: capacity, charge_now, charge_full,
  status Full.
- Change, AUXADC (new delta `drivers/iio/adc/mt6359-auxadc.c`): vendor
  BAT_TEMP guard (`pmic_auxadc.c:707-713`): below 200 mV or more than
  100 mV from the last reading -> 5 re-reads, mean without min/max, with a
  "BAT_TEMP jump" log line.
- Image `boot-s4b.img` sha256
  `2dc5f307168fdd1824adf3636ee7002677f07b7ceca8f636f8fa5335fc3b9801`.
  Flashed (explicit OK): `mtk w boot`.
- Results:
  1. Start: `OCV 4124910 uV (V 4096636 uV, I -81596 uA)`, 78 %;
     predicted 79 % from V/I before the flash: PASS.
  2. Reboot over SSH: 78 % before, start 78 % after: PASS.
  3. Anker PowerPort II, 880 s: +281.4 mAh = +6.95 % of 4050 mAh; percent
     73 -> 80 in 1-point steps, never above 99: PASS. (A first attempt
     saw no VBUS for 17 min: the charger had come out of the wall socket.)
  4. Unplugged / on Dragon: 78 -> 74 % with -170 mAh counted (4.2 %),
     1-point steps: PASS.
  5. No "BAT_TEMP jump" line in ~1 h of normal use: PASS.
  6. Charger detection (SDP / DCP) and emulated 56 / 49 / -11 / 1 C stop /
     resume unchanged: PASS.
- Charge current on the wall charger (question during the test): stock
  ceiling on a 5 V DCP is 2.05 A charge / 3.2 A input; 3.0 A only with
  PE / PE4.0 / PD and only below 85 % / 80 % (`mt6771.dts:4115-4175`,
  `mtk_charger.c:1661`); MT6370 limits ICHG 5.0 A, AICR 3.25 A. Live at
  73-80 %: CHG_STAT1 0x1d0 = 0x80 (power good only: no MIVR, AICR or
  thermal regulation), VBUS 4.65 V, IBUS 1.6-1.8 A, battery current
  1.26 -> 1.07 A: the CV loop at 4.40 V sets it. On the Dragon port 0x1d0 =
  0xa0 (AICR loop at 500 mA).
- Device left on S4b.

## 2026-10-26 — Wi-Fi W1a: CONSYS power-on check (PASS)

- Research first: docs/wifi-stock.md (W0). Route: stock 4.4 gen3 on 6.18;
  WMT core choice at W1b.
- Change: DT `consys-reserve-memory` (stock node verbatim), `consys@18070000`
  (supplies vcn18/vcn28/vcn33, TOPRGU CONN MCU reset, A-die pinmux states
  GPIO113-121), module `mt6771-consys` loaded by hand. Kernel image
  unchanged except the DTB.
- Image `w1a-boot.img` sha256
  `03a69af48653f64d0559e5ff3f668c9df0aa94bf7762c58a2ce85081a4c76d3d`.
  Flashed (explicit OK): `mtk w boot`. Escapes as S4b (power key 8 s,
  watchdog); rollback `s4b-boot.img`.
- First load: `dev_pm_domain_attach_by_id` = -ETIMEDOUT. The scpsys power
  controller never probes on this board: `power-domain@7: failed to get clk
  at index 1` (DISP wants mmsys clocks, mmsys disabled since try22), so
  there is no genpd provider and every domain stays as LK left it. Module
  reworked (0c1f5d3, module only, no reflash) to run the stock CONN
  MTCMOS sequence (`clk-mt6771-pg.c spm_mtcmos_ctrl_conn()`) with bounded
  polls.
- Result (module a9c64a8e…):
  - At probe CONN off: CONN_PWR_CON 0x112, PWR_STATUS 0x000fff4c /
    0x00007f4c (bit 1 clear), PROT_STA1 0x001ff098 (bits 13+14 set).
    SPM POWERON_CONFIG_EN reads 0x3.
  - After CONN on: CONN_PWR_CON 0x10d, PWR_STATUS bit 1 set in both,
    PROT_STA1 bits 13+14 clear. Top2 ack (bit 30) not set (stock's clk path
    does not check it).
  - Chip ID **0x0788** on the first read. ROM desel reads back 0x001702a4.
    After the MCU reset release CPUPCR = 0x00001170, steady (ROM idle,
    waiting for the patch).
  - Power-off in stock order: CONN_PWR_CON, PWR_STATUS and PROT_STA1 back
    to the probe values exactly; vcn18/vcn28/vcn33 disabled, PMIC CON0
    0x1c58/0x1d1c/0x1d2a/0x1d88 = 0. USB SSH unaffected.
  - Pins GPIO113-121: raw mode 9 at boot (LK), 0 after the test (stock
    power-off writes 0).
- PASS. Open: scpsys probe (DISP domain clocks) before GPU/audio, then
  move CONN to genpd; mtk-pm-domains powers CONN on at registration (no
  KEEP_DEFAULT_OFF), unlike stock.
- Device left on W1a (module unloaded state: CONSYS off).

## 2026-10-27 Wi-Fi W1b: stock connectivity stack, wlan0 scans

- Image `boot-w1b.img` b8ee5fab… (Image.gz-dtb 354cf47f…, 41fa7e2).
  Pre-flash check: Image built-in config unchanged from W1a (only module
  options: NL80211_TESTMODE, MTK_WCN_*); no change to reset, watchdog,
  PMIC keys or display; escapes as W1a. Whole module tree replaced on the
  device (TESTMODE changes cfg80211's ops layout).
- Firmware from the stock vendor partition (p35) and the WIFI/WIFI_CUSTOM
  NVRAM test copy from nvdata (p7) dumped read-only with debugfs; hashes
  match docs/wifi-stock.md.
- First try: chip ID 0xffffffff, so WMT took the external combo-chip power
  path and oopsed on its missing pinctrl. Stock wmt_loader sets the SoC
  chip ID (COMBO_IOCTL_GET_SOC_CHIP_ID + SET_CHIP_ID) before module init;
  the in-kernel launcher now does the same (module only, no reflash).
- Second try: CONSYS on, chip 0x0788, patches 1_1 (seq 1, 00 80 07 f0) and
  1_0 (seq 2, 00 80 09 00) downloaded, WIFI_RAM_CODE_6759 runs, `wlan0`
  registered, `iw dev wlan0 scan` lists 10-14 BSSs. 2.4 GHz only so far.
- 6.18 fix: gen3 wrote netdev->dev_addr directly (6 places, one pointer
  reassignment in P2P); now eth_hw_addr_set(). dev_addr warning gone.
- PASS (wlan0 scanning). Open: 5 GHz missing from scans; Debian sets
  kernel.panic_on_oops=0 at runtime (cmdline asks 1): the first oops did
  not reset the board. Next: W2 (gemini-debian DEVICE=cosmo autoload),
  W3 (join + SSH over Wi-Fi).

## 2026-10-27 Wi-Fi W2 + W3: Wi-Fi at boot, SSH over Wi-Fi untethered

- W2 (gemini-debian e717114, installed on the device from that checkout,
  no reflash): cosmo-wifi.service copies the Wi-Fi/WMT firmware from the
  unit's `vendor` partition and the WIFI/WIFI_CUSTOM NVRAM record from
  `nvdata` (read-only, debugfs), loads btif -> wmt_drv -> wmt_chrdev_wifi
  -> wlan_drv_gen3 and powers Wi-Fi on. Tested from a cold boot with the
  firmware and NVRAM copies deleted first: all six files copied, wlan0 up
  with the NVRAM MAC 00:08:22:dc:88:fb. PASS.
- W3: joined the home WPA2 network with NetworkManager (connection saved
  on the device only), DHCP 192.168.0.27. With the USB cable unplugged,
  SSH from the flashing host over Wi-Fi works. PASS.
- Panic: panic_on_oops=1 on the cmdline was never a boot parameter (kernel
  lists it as unknown). Now oops=panic in bin/build-boot-img.sh (7582370,
  next image) and kernel.panic_on_oops=1 in the rootfs (gemini-debian
  ce4f4e4, live on the device). Oops -> reset not yet observed.
- Open: 5 GHz absent from scans; gen3 logs every scan to the console at
  loglevel 8 (dmesg -n 1 by hand for console work).

## 2026-10-27 — AW9524 LED identification controls (PARTIAL)

- Stock-first evidence: docs/leds-stock.md. Stock source and backed-up
  dtbo entry 0 agree on AW9524 at i2c3 0x5b, reset GPIO109, quarter-scale
  global current and four RGB triplets. Physical positions still unknown.
- Isolated branch `codex/kbd-lights`, based on d532f79. New module
  `leds-aw9524`, `CONFIG_LEDS_AW9524=m`; i2c3 enabled, 12 stock-controlled
  pins exposed as LED class devices using pin-based labels. All channels
  start dark, brightness capped at 64. Reset on failure/unbind/shutdown.
- PASS: DTB built with W=1; warnings are the existing vendor/LK nodes
  (memory name, odm LED nodes and i2c4 unit address). Driver object built
  with W=1. checkpatch: 0 errors, 0 warnings after using fsleep for the
  stock 5 ms reset delays.
- PASS: dt-doc-validate on the new binding and dt-validate restricted to
  awinic,aw9524-leds on the compiled board DTB, using an isolated dtschema
  environment. Hydra lacks Python development headers for pylibfdt;
  schema validation ran on the flashing host instead.
- Generated config comparison against the current main build: only
  CONFIG_LEDS_AW9524=m added; no built-in configuration differences.
- Baseline device: 6.18.58-cosmo, no LED class devices, i2c3 absent,
  kernel.panic_on_oops=1. Read-only SHA256 of the first 18018304 bytes
  of /dev/disk/by-partlabel/boot matches w1b-boot.img exactly:
  b8ee5fab4db99ca505d61cb7ddd55c33740f0cddfb6a730adbab82753a10377c.
- No LED writes or reboot performed. Runtime/visual results pending.
- Keyboard PWM: PARTIAL (source receipts only); GPIO178 HDMI sharing and
  FIFO support need resolving. MT6370 LEDs remain disabled. Charge-state
  policy pending physical LED identification. Fn layout and RTC are
  outside this LED-focused session.

### Pre-flash check — AW9524 identification

- Change: enable i2c3 and bind only the new AW9524 LED controller; the
  module starts dark. No changes to PMIC keys/TOP_RST_MISC, watchdog,
  reset path, display/panel, voltages, charger or connectivity code.
- New config option: module only, CONFIG_LEDS_AW9524=m. First boot is
  reserved for escape checks under AGENTS.md rule 5, before LED tests.
- Escapes carried: disabled MT6358 keys leaves the preloader's power-key
  reset intact; unchanged init-owned hardware watchdog and systemd
  handover. Both were observed on prior W1a/W1b lineage. Neither has yet
  been observed firing on the new image. Watchdog-test image adds
  cosmo.wdtest=1 and is expected to reset without a normal root boot.
- Rollback: byte-verified w1b-boot.img above. Gemian restore staged,
  SHA256 745615599521a72ca94dc8df350d4587021891e98d56dced0ec600c49ac6ba2b.
  Manual recovery readiness must be confirmed at test time.
- Preserve installed Wi-Fi modules and rootfs service (5 GHz fix in
  gemini-debian 99ccaf7); install only the new LED module for testing.
- Explicit flash/reboot approval pending. No flash performed.

### AW9524 build completion and staged images

- PASS: full `JOBS=6 bin/build-kernel.sh`, then incremental full rebuild
  with the final driver source. Build host suspended during the first
  build; after wake the build continued and completed. Release
  6.18.58-cosmo, module tree 80 MiB. Final standalone driver compile
  with W=1 also passed without warnings.
- Final build source matches the committed delta (6cd95d8).
  Module vermagic: `6.18.58-cosmo SMP preempt mod_unload aarch64`;
  OF alias awinic,aw9524-leds; no module dependencies.
- PASS: both images packed with bin/build-boot-img.sh, including its
  check that MT6358 keys remain disabled with no long-press-mode.
- Image.gz-dtb SHA256:
  `1cdfca4b5635f4403b5939f9c9a9d4b1ecfb46e98020a7d033941f5ac077270e`.
- Normal `codex-aw9524-boot.img` SHA256:
  `d5d4694e7f590a2762b529d352d976e1953f03750e2d8588e85856db20bd4aec`.
- Watchdog test `codex-aw9524-wdtest-boot.img` SHA256:
  `ed281ef51d98a9936d79b2cf2532cd2be68ef292b99b146235544abff7afc54d`.
  Adds cosmo.wdtest=1: init arms the watchdog and stops feeding it before
  root handoff, so SSH is not expected and reset should occur in 31–62 s.
- Installed-form `leds-aw9524.ko` SHA256:
  `73f79823a1647e13d5b351532ce7528d4112bf6373b7cde8d7afd0cc8564059a`.
- Flashing-host staging: `Build/codex-led-artifacts/6cd95d8/` because the
  active filesystem sandbox cannot write the usual cosmo-flash directory.
  The staging location needs to be made clear in the flash approval.
- No modules installed on the device; no LED writes, flash or reboot.
  Device remains on byte-verified W1b. Runtime LED tests and the two
  new-image escape observations remain pending explicit approval.

### AW9524 first flash approval

- Explicit approval received for the watchdog-test flash and reboot,
  including the written pre-flash check and manual recovery readiness.
- Rechecked main: d532f79, ancestor of the LED branch. All W1b kernel
  connectivity changes are included; branch diff touches only the AW9524
  implementation, board LED node, configuration and documentation.
  Existing cosmo-wifi.service is active; rootfs 5 GHz fix is preserved.
- All staged artifact SHA256 checks pass. Intended first image:
  codex-aw9524-wdtest-boot.img, release 6.18.58-cosmo,
  SHA256 ed281ef51d98a9936d79b2cf2532cd2be68ef292b99b146235544abff7afc54d.
- Flash pending USB connection; no write or reboot performed yet.

### AW9524 first flash attempt — USB sandbox prevents handshake

- USB connected; fresh hashes of both images/module passed. Approved
  `mtk w boot` launched for the watchdog-test image, then one approved
  `sudo systemctl reboot` over Wi-Fi.
- Host USB log: MediaTek preloader 0e8d:2000 enumerated, then normal Linux
  USB gadget returned. mtk failed to get USB configuration/handshake;
  it never reached a partition write and was stopped with Ctrl-C.
- Cause: active command sandbox hides /dev/bus/usb. lsusb enumerates IDs
  through sysfs, but /dev/bus does not exist inside the sandbox. Raw USB
  flashing must run from a normal host terminal or a session with USB
  device access; no attempt to bypass the sandbox was made.
- Current boot is the existing W1b rescue initramfs. USB telnet confirmed
  `last root boot never reported in: RESCUE initramfs (next boot tries again)`.
  Init owns/feeds the watchdog (31 s timeout). SSH/Wi-Fi are unavailable
  in rescue; USB telnet at 10.15.19.83 works.
- Fresh read-only boot-partition prefix hash still equals
  b8ee5fab4db99ca505d61cb7ddd55c33740f0cddfb6a730adbab82753a10377c.
  No boot-image change or LED writes occurred. New-image escape checks
  remain untested. Next reboot needs fresh approval under the task rule.

## 2026-10-27 — AW9524 rear LED tests and normal-image escape checks

- Watchdog-test image flashed externally after raw USB access proved
  unavailable in the command sandbox. Automatic reboot cycles were
  visually reported; host USB logs show gadget disconnect, preloader,
  then gadget again. Watchdog escape PASS by observation; exact reset
  timing and watchdog-image partition hash were not captured.
- Normal codex-aw9524-boot.img flashed externally with explicit approval.
  Rescue USB telnet read back the first 18018304 boot bytes:
  d5d4694e7f590a2762b529d352d976e1953f03750e2d8588e85856db20bd4aec.
  Release 6.18.58-cosmo; no cosmo.wdtest=1; uptime above 79 s with the
  init-owned 31 s watchdog fed normally.
- Rescue was selected by the existing incomplete-root-boot tripwire;
  its marker permitted Debian on the next boot. Approved power-key reset
  was physically performed and reported complete; USB SSH then reached
  Debian 13. Power-key escape PASS by observation. panic_on_oops=1;
  cosmo-boot-ok Result=success, ExecMainStatus=0.
- Only leds-aw9524.ko installed (SHA256
  73f79823a1647e13d5b351532ce7528d4112bf6373b7cde8d7afd0cc8564059a),
  depmod and modprobe. Existing Wi-Fi modules/service retained.
- Probe: `[102.712872] aw9524-leds 3-005b: AW9524 ID 0x23, LED current controls ready`.
  Twelve devices initially brightness=0, max_brightness=64.
- Physical mapping and colour tests: docs/leds-stock.md runtime section.
  Rightmost RGB confirmed, including purple from red=32/blue=32.
  Fingerprint top/bottom-left green and blue confirmed; red unobserved
  at 32 and 64 despite matching stock's red sink assignments.
  Independent red charging indicator remains unresolved.
- Reload test: LED devices removed/reappeared, all twelve returned zero;
  `[3515.796344] aw9524-leds 3-005b: AW9524 ID 0x23, LED current controls ready`.
  No AW9524/I2C errors in filtered log. End state: all twelve off,
  triggers none. No device reboot or flash during colour/reload tests.
- Status: rear controls PASS; full cover/charge LED identification PARTIAL.
  Keyboard backlight PARTIAL (source/DT/clock receipts only); Q-key LED
  not yet investigated. Fn layout/RTC outside this LED-focused session.
- Next: keyboard PWM1/GPIO178 and Q-key LED, stock-first; further stock
  fingerprint-red investigation remains separate. No stock restore.

## 2026-10-27 — stock FIFO keyboard backlight prepared

- Worktree codex/kbd-lights continued from 7566852; no merge/push.
  Dedicated leds-cosmo-kbd module and binding replace the general PWM
  provider exclusively. Stock PWM1 FIFO levels 0–5 and GPIO90 PWM_A;
  GPIO178 is only lowered when GPIO54 reads low. Detailed source
  receipts, scope limits and runtime pass/fail plan: docs/leds-stock.md.
- PASS: full JOBS=6 bin/build-kernel.sh; final driver W=1 object compile;
  strict checkpatch 0 errors/warnings/checks; git diff --check.
  DTB W=1 builds with existing vendor-node warnings; no new-node warning.
  Binding dt-doc-validate and filtered new-node dt-validate PASS.
- Kernel 6.18.58-cosmo. Requested config adds only LEDS_COSMO_KBD=m;
  LEDS_MT6370_RGB and REGULATOR_MT6370 remain disabled.
  No changes to display, charger, PMIC keys, watchdog, reset or Wi-Fi.
- Image.gz-dtb SHA256:
  b9747f9b89ede73ba9c42bc6be585f62cc1ad49595c6fcb7c91d6a304e366f7b.
- Normal codex-kbd-fifo-boot.img SHA256:
  15f4f4e55a22e7c6d56740649ab93c03a204c8c04dbc5b3cd008fe8ea90ccd91.
- codex-kbd-fifo-wdtest-boot.img SHA256:
  3352c437073df6c1d9d17144f3b48e5100e7b0d79b47cf446b575a5a721aa135.
- leds-cosmo-kbd.ko SHA256:
  63ce1d381febc2f86f25334b5e18ec116b88cf8ab0f31ab4b90f1f5588352352.
- Build logs: /tmp/codex-kbd-build.log, /tmp/codex-kbd-object-final.log.
  Both images packed with bin/build-boot-img.sh; PMIC-key safeguard PASS.
- Device read-only checks: boot-ok Result=success / ExecMainStatus=0;
  all four PWM channels disabled and unrequested. No keyboard PWM or
  GPIO178 write, module installation, flash or reboot performed.
- Q-key LED reported currently off. Stock AW9524 supports separate
  current sinks; its keyboard callback explicitly selects the SoC PWM1
  controller, not MT6370 PWM. Stock MT6370 indicator names do not prove
  Q-key placement. Physical controller identification remains pending.

### Written pre-flash check — approval pending

- Change: new keyboard module configuration and board PWM node; no
  keyboard module in the current rootfs, so keep it uninstalled until
  both escape checks have passed. First new-config boots only prove
  recovery, then install only the new module for keyboard testing.
- Risk flags: new kernel config YES; PMIC keys/watchdog/reset/display
  changes NO. MT6370 LED driver NO. HDMI operation untested; future HDMI
  driver needs shared GPIO ownership. No stock restore is planned.
- Both escapes retained: disabled mt6358keys leaves TOP_RST_MISC alone;
  init-owned watchdog retained. Watchdog test deliberately stops feeding
  via cosmo.wdtest=1. Power-key and watchdog observed on the prior normal
  AW9524 config, NOT yet observed on this new keyboard config.
- Known-good normal AW9524 image is staged and freshly hash-verified:
  d5d4694e7f590a2762b529d352d976e1953f03750e2d8588e85856db20bd4aec.
  Recovery must use that approved mainline image, never stock.
- Obtain explicit approval before EACH flash/reboot, including the
  watchdog-test image and subsequent normal image; confirm manual
  recovery readiness before the first flash. No approval inferred here.
- Current device remains normal codex-aw9524-boot.img, 6.18.58-cosmo.
  Keyboard runtime status PENDING; source/build checks PASS.

### Q-key follow-up: first AW9524 green channel

- User reported the Q-key LED off before testing. P0_1 alone was set
  to 32/64 with a 1000 ms on / 1000 ms off timer for 30 seconds.
  User observation: no light. Automatic cleanup selected trigger none
  and brightness zero; subsequent readback confirmed both.
- This does not identify the Q-key controller or prove AW9524 absence.
  No other channel was changed; no keyboard PWM/GPIO178 write occurred.
- Artifacts from 94fd128 copied to host staging
  Build/codex-kbd-artifacts/94fd128; all three hashes match Hydra.
  Flash/reboot approval remains pending.

### Normal keyboard-image handoff approved

- User explicitly waived the separate watchdog-test boot for this
  backlight-only change. Both recovery mechanisms remain enabled;
  no recovery, keyboard scanning or reset code was changed.
- User requested a staged image and command for manual flashing.
  No flash or reboot was performed by the agent.
- Normal image freshly verified on the flashing host:
  Build/codex-kbd-artifacts/94fd128/codex-kbd-fifo-boot.img
  SHA256 15f4f4e55a22e7c6d56740649ab93c03a204c8c04dbc5b3cd008fe8ea90ccd91.
- This authorization supersedes the pending watchdog-test sequence
  above. Next: manual normal-image flash, manual power-key boot,
  read-only boot identity check, then install only leds-cosmo-kbd.ko.
- Device last checked still on normal AW9524 image, boot-ok success.
  Keyboard runtime testing remains pending.

## 2026-10-27 — normal keyboard image boot and module probe

- User manually flashed and booted the normal keyboard image.
  USB SSH reached 6.18.58-cosmo; first 18018304 boot bytes SHA256:
  15f4f4e55a22e7c6d56740649ab93c03a204c8c04dbc5b3cd008fe8ea90ccd91.
  Live PWM node compatible planet,cosmo-kbd-backlight.
  Boot-ok Result=success, ExecMainStatus=0.
- Installed only leds-cosmo-kbd.ko, verified SHA256
  63ce1d381febc2f86f25334b5e18ec116b88cf8ab0f31ab4b90f1f5588352352,
  depmod then modprobe. Existing Wi-Fi and AW9524 modules retained.
- Probe PASS: [43.325284] cosmo-kbd-backlight 11006000.pwm:
  Stock PWM1 FIFO keyboard levels 0-5 ready.
  LED cosmo::kbd_backlight initially 0, maximum 5.
- First keyboard PWM/GPIO178 write: brightness 1 with automatic
  brightness-zero cleanup after 30 seconds. Sysfs readback 1.
  Visual result pending. No agent flash/reboot or MT6370 LED writes.

### Keyboard runtime PASS — visual levels, typing, off and reload

- User observed keyboard illumination at level 1; Q-key LED did not
  visibly light. Automatic 30 s cleanup returned brightness to 0.
- Six seconds each at 1–5 followed by 0: user confirmed progressively
  brighter illumination, then off, with typing still working.
- GPIO54 stayed low. GPIO178 high while lit, low when off. PWM top,
  channel 1 and HCLK each clock count 1 while on, 0 while off; rates
  unchanged. Driver unload/reload succeeded, returning brightness 0/max 5.
- No warning/oops in checked log; boot-ok Result=success, ExecMainStatus=0.
  Suspend and HDMI-high preservation remain untested.
- Current device: normal codex-kbd-fifo-boot.img, 6.18.58-cosmo,
  SHA256 15f4f4e55a22e7c6d56740649ab93c03a204c8c04dbc5b3cd008fe8ea90ccd91.
  Keyboard module installed/loaded, brightness 0. No agent flash/reboot.
- Q-key controller unresolved. No MT6370 LED enable or register writes.

## 2026-10-27 — MT6370 general indicator build, runtime pending

Enable/build authorized for the Q-key LED investigation. Upstream
leds-mt6370-rgb is modular; DT declares only ISNK1–3, default off,
4 mA maximum each, expected brightness range 0–1. ISNK4 is omitted to
preserve hardware-auto red charging indication. Physical mapping remains
unidentified; startup register effects and bounded runtime plan are in
docs/leds-stock.md. No target writes, install, flash or reboot performed.

Validation:

- Full bin/build-kernel.sh PASS, release 6.18.58-cosmo.
- Generated config diff: only LEDS_MT6370_RGB n -> m; multicolor class
  already m. REGULATOR_MT6370 and BACKLIGHT_MT6370 remain disabled.
- W=1 indicator object build PASS without warnings. W=1 DTB PASS with
  existing /memory, /odm LED and i2c4 unit-address warnings only.
- checkpatch 0 errors/0 warnings; git diff --check PASS.
- New indicator node dt-validate PASS against the pinned upstream
  indicator/common/multicolor schemas, isolated from unrelated schemas.
- Both boot pack operations passed the MT6358 keys-disabled guard.
- Indicator module vermagic: 6.18.58-cosmo SMP preempt mod_unload aarch64;
  dependency led-class-multicolor.

Artifact SHA256:

- codex-mt6370-indicator-boot.img:
  881b7ff0fbdafa935968ac9b5cc6c15b40ae1c68c84cd95713c2067214305448
- codex-mt6370-indicator-wdtest-boot.img:
  90a8d585f3860b5b85d208ab42a173a4034c22126d14322a2b40a6fcade3e00b
- leds-mt6370-rgb.ko:
  96c3268b26b5cb14b0b83733810965e4052cf0a3faa079402136d0622bbaf0b5
- led-class-multicolor.ko:
  1f60a5c729e9a57bfa76f6cb0f2c8bde0b0aae6eda9c47b8c9dd39bd9a7b394c

### Written pre-flash check — approval and runtime still pending

Change: enable modular MT6370 general indicator and declare three low-current
outputs. New configuration: yes. Panel/display/backlight/DSV/LDO, charger,
Wi-Fi, PMIC keys/TOP_RST_MISC, reset and watchdog code: unchanged.
Probe modifies only declared indicator mode/current/enable fields; ISNK4
charge-auto control is not requested. Physical wiring remains unknown.

Both images retain the power-key hardware reset and the armed watchdog.
The watchdog-test image adds cosmo.wdtest=1; normal image feeds normally.
Neither recovery mechanism has been observed on this new configuration.
First boot must establish recovery per AGENTS.md rule 5 before LED probing;
manual recovery readiness must be confirmed. Previous-config observations
do not count as new-config validation. No flash/reboot approval inferred
from the enable/build instruction. No stock restore planned.

Current device remains the normal keyboard FIFO image; keyboard/AW9524 and
Wi-Fi retained. Last verified boot image SHA256:
15f4f4e55a22e7c6d56740649ab93c03a204c8c04dbc5b3cd008fe8ea90ccd91.
Runtime indicator result: PENDING.


## 2026-10-27 — recovery-test policy correction for indicator work

The project owner narrowed the dedicated watchdog-test requirement to
changes that modify keyboard input. A new kernel configuration by itself,
keyboard backlight work, or indicator-only work does not require another
watchdog-test boot. AGENTS.md rule 5 and the indicator runtime plan now
reflect this policy. Both recovery mechanisms remain enabled; the written
pre-flash check and flash/reboot authorization requirements remain.

This supersedes the preceding indicator pre-flash check's requirement to
re-prove both escapes on the new configuration. Proceed directly with the
normal indicator image under the existing proceed authorization.

A watchdog-test flashing command was supplied before the correction.
Boot was reported, but neither live image identity nor an automatic reset
was confirmed: USB SSH and rescue telnet both timed out. Do not record a
new watchdog PASS or assume the current image is normal. Next step is the
normal indicator image flash and boot identity check. No agent-initiated
flash, reboot, module installation or LED register write occurred.


## 2026-10-27 — normal indicator image verified, module probe PASS

Normal boot partition first 18020352 bytes SHA256 matches
881b7ff0fbdafa935968ac9b5cc6c15b40ae1c68c84cd95713c2067214305448.
Kernel 6.18.58-cosmo, no cosmo.wdtest=1; boot-ok Result=success,
ExecMainStatus=0. DT has three 4000-uA indicator outputs.

Installed only leds-mt6370-rgb.ko and matching led-class-multicolor.ko,
with the previously installed dependency saved in /tmp before replacement.
Copied hashes match build artifacts (96c3268b... and 1f60a5c7...).
Depmod/modprobe succeeded; all three cosmo:mt6370:isnk1–3 class devices
initially brightness 0, maximum 1, trigger none. Charging status remained
Charging. Existing keyboard, AW9524 and Wi-Fi modules retained.
No agent flash/reboot. Physical mapping and visual darkness unconfirmed.

First bounded test: ISNK1 timer, 1000 ms on/off, 15 seconds, managed by
systemd-run cosmo-isnk1-test with EXIT cleanup (trigger none, brightness
0), independent of SSH lifetime. Trigger and delays read back correctly
while the unit was active. Visual observation and final cleanup verification
pending. No ISNK2/3 illumination requested.

ISNK1 cleanup verified: systemd unit completed successfully; all three
channels read brightness 0, trigger none. Charging remains Charging.
Physical observation pending.


### Persistent visual tests

The observer saw nothing during the first timed ISNK1 test and requested
that future tests remain running until visual confirmation arrives.
ISNK1 was restarted at brightness 1 with timer 1000/1000 ms; trigger and
delays verified. Left running for observation, ISNK2/3 off, charger status
Charging. Stop/switch after the next observation; no current increase.
The runtime plan now uses persistent tests in place of timed expiry.


### ISNK1 rear indicator observation; ISNK2 test active

Visual observation identifies ISNK1 as controlling a colour component of
the rear charging LED: the observer reports that LED changing colours.
Exact emitted colour was not specified; do not label it verified green.
This is not a Q-key LED mapping. Desired later policy: rear charging LED
should follow the Q-key LED behaviour once that indicator is identified.
No policy implementation yet.

ISNK1 stopped (trigger none, brightness 0). ISNK2 started at brightness 1,
timer 1000/1000 ms, left running for observation; ISNK3 remains off.
Charging still reports Charging. Next: collect location/colour observation,
then stop/switch the active test. No current increase or ISNK4 takeover.


### ISNK2 rear indicator colour observation; ISNK3 active

Observer reports the same rear charging LED changing from red to purple
with ISNK2 active. This is consistent with an added blue component and
matches the stock blue name; blue is inferred from mixed colour rather
than observed in isolation. Q-key indicator remains unidentified.

ISNK2 stopped (trigger none, brightness 0). ISNK3 started at brightness 1,
timer 1000/1000 ms, left running for observation. ISNK1/2 off. Trigger and
delays read back correctly; charging reports Charging. No ISNK4 change.
Next: collect ISNK3 physical location/colour observation, then stop/switch.


### ISNK3 negative observation; AW9524 P0_1 retest active

ISNK3 produced no visible blink by observation. This does not establish
that it is red or unused; ISNK4 is the separate stock red/charge output.
Stopped ISNK3, confirmed ISNK1–3 brightness 0 and Charging status.
Stock keyboard source aw9523_key.c:640–648 has matrix initialization but
no explicit Q/caps LED control found in targeted searches. Generic ODM
notification LED entries are disabled (k71v1_64_bsp.dts:34–70).

Retesting AW9524 P0_1 with persistent timer 1000/1000 ms, brightness 32/64,
same setting as earlier timed negative test. Trigger/delays verified;
left running until observation. No other AW9524 channel changed. Do not
claim either controller ruled out from negative observations alone.


### Caps-lock clue and primary-source internal LED mapping

Observer reports no P0_1 blink and supplies the caps-lock LED name.
P0_1 stopped and readback 0 confirmed. Primary Gemian project wiki:
https://github.com/gemian/gemian/wiki/LEDs
(raw https://raw.githubusercontent.com/wiki/gemian/gemian/LEDs.md)
explicitly maps the internal RGB LED near Tab/Esc to proc selectors
11x/12x/13x. Vendor aw9524_key.c:345–353 maps those to P0_0/P0_1/P0_2.
Thus the first triplet has documented internal-LED intent, although this
unit has not visibly responded in earlier tests. The caps-lock clue is
useful for finding userspace policy but is not alone a wiring receipt.

P0_0 red now persistently blinking 1000/1000 ms at 64/64, the previously
used test limit (not a current increase). Await observation. P0_1 off,
MT6370 ISNK1–3 off; automatic red charging indication not changed.
No keyboard input code change or raw I2C write performed.


## 2026-10-27 — internal LED closed; stock thermal policy captured

- AW9524 P0_2 dark on mainline (also with keyboard backlight on), on
  Gemian 4.4 at stock maximum, and on stock Android 9. Planet Settings
  never drives LED group 1. Details: docs/leds-stock.md.
- Device path for the test: Gemian restore (boot, stock dtbo, userdata),
  then stock Android boot (25 Oct dump of `boot`, sha256 d8be455c…),
  userdata head zeroed, `metadata` zeroed and a `boot-recovery
  --wipe_data` message in `para` (first boot hung until then).
- Captured stock Android thermal policy and GPU table into
  docs/stock-reference.md.


## 2026-10-27 — display D0 (read-only) and D1 build

Research (stock first): panel NT36672, LK LCM `aeon_nt36672_fhd_dsi_vdo_x800_datong`,
ID read by LK 0x80/0x70. The stock source file
`lcm/aeon_nt36672_fhd_dsi_vdo_x600_xinli` registers that name; its init
table (185 commands) is byte-identical to the stock kernel's and LK's
compiled tables. Stock kernel disassembly: power-on = reset 0, 20 ms, 1,
10 ms, 0, 10 ms, 1, 20 ms, then the table; suspend = 0x28, 50 ms, 0x10,
120 ms, +10 ms, then dsv_neg off, dsv_pos off. Bias = MT6370 DSV over I2C,
5.4 V each (no ENP/ENN GPIOs). Panel reset = LCM_RST pad (GPIO45).

D0, read-only (regmap debugfs window reads, LK picture lit):
DB_CTRL1 0x1b0 = 0x00, DB_CTRL2 0x1b1 = 0x7a (VPOS and VNEG enabled),
VBST 0x1b2 = 0xe2 (5.7 V), VPOS/VNEG 0x1b3/0x1b4 = 0x5c (5.4 V),
DB_STAT 0x1df = 0x00. BL_EN 0x1a0 = 0x7e, BL_BSTCTRL 0x1a1 = 0xed,
BL_PWM 0x1a2 = 0xb4, DIM 0x1a4/0x1a5 = 0x05/0x5f (level 766).
GPIO45 pad high. PASS.

D1 change (no panel write): MT6370 DSV regulators (5.4/5.4/5.7 V, equal
to LK, no consumer, kept on by regulator_ignore_unused) and MT6370
backlight (stock limits, max 768, default 766, I2C-only dimming; driver
delta writes the whole BL_PWM field so the PWM input is switched off).

Pre-flash check:
- Image `out/d1-boot.img` SHA256
  2836f713a4bb186df4e3412cc0620f2e595dfcc8d2a9e62d150417831ecc5a59.
- Risk: display-related (backlight register writes at probe). Expected
  visible effect: none, or a brightness step if LK's DISP_PWM duty was
  below 100 %.
- Escapes: power-key reset and watchdog unchanged from the observed
  kernel family (MT6358 keys still disabled; build-boot-img check passed).
- Rollback: codex-mt6370-indicator-boot.img (881b7ff0...).
- Rootfs modules unchanged (no MODVERSIONS; no loaded module uses the
  backlight class).
- Pass: no blank or flicker through boot; dsvpos/dsvneg read enabled at
  5.4 V; BL_PWM bit 7 clear; bl_power 4 turns the backlight off and 0
  back on; brightness steps visible. Fail: any blank, flicker, colour
  fault or probe error.

### D1 result: PASS

- Flashed with explicit approval; booted 6.18.58-cosmo #27 (fd3dc52).
- No probe errors. dsvpos/dsvneg `enabled` 5400000 uV, dsvbst 5700000 uV;
  DB_CTRL2 0x7a, DB_STAT 0x00 (unchanged from D0).
- BL_PWM 0xb4 -> 0x30 (PWM input off); BL_EN 0x7e, BL_BSTCTRL 0xed,
  DIM 05/5f unchanged; brightness 766 of 768.
- Observed on glass: 15-cycle loop 766 / 384 / 100 / bl_power 4 (off),
  every step visible, no flicker or colour fault, restored to 766.
- Not observed: brightness at the probe switch-over from PWM to I2C.

## 2026-10-27 — display D2: mainline pipeline + NT36672 panel (pre-flash check)

Change:
- mediatek-drm main path OVL0 -> OVL_2L0 -> RDMA0 -> COLOR -> CCORR -> AAL
  -> GAMMA -> DITHER -> DSI0, mipi-tx, mmsys, mutex enabled; second path
  (OVL_2L1, RDMA1, DPI) stays off. Built in (DRM_MEDIATEK, PHY_MTK_MIPI_DSI,
  DRM_PANEL_COSMO_NT36672 = y).
- scpsys power controller (&spm) disabled explicitly: with mmsys clocks
  present it would probe and power on every domain (CONN included). It
  never probed before (power-domain@7 clock missing), so state is
  unchanged. power-domains and iommus removed from the enabled display
  nodes: buffers come from CMA, scanned out by physical address as LK
  does (M4U/SMI stay disabled).
- New panel driver drivers/gpu/drm/panel/panel-cosmo-nt36672.c: stock
  init table (181 commands, generated from the table verified against the
  stock kernel and LK), then 0x11 + 120 ms, 0x29 + 10 ms. Commands < 0xB0
  as DCS, others generic, LP mode. prepare: reset low, dsvpos then dsvneg
  on, reset 0/20/1/10/0/10/1/20 ms, table. unprepare: 0x28 + 50 ms, 0x10 +
  120 ms, 10 ms, dsvneg then dsvpos off, reset left high (stock); logs
  "panel off, bias off" from the MT6370 enable bits, warns if still on.
  prepare_prev_first, backlight via drm_panel.
- GPIO45 to GPIO mode, output high (LK level) at probe.
- mtk_drm_drv.c delta: aperture_remove_all_conflicting_devices() after
  kms init, so fbcon moves from simpledrm. A bind failure before that
  keeps simpledrm and the LK picture.
- Boot cmdline loglevel=3 (600ae80).

Pre-flash check:
- Image `out/d2-boot.img` SHA256
  c2501c8f68263d8fa4e4819d01b99b1949f6014999f375b693d41b10ec825c34.
- Risk: first mainline panel write (panel rule: user present, one OK per
  panel write). Expected on glass: LK picture, one blank at the takeover
  (DSI/PHY re-init + panel reset and init), then the console on the new
  framebuffer. DSI data rate is the mainline value (pclk 160.439 MHz x 24
  / 4 = 962 Mbps per lane) instead of stock 1100 Mbps; burst mode.
- Escapes: power-key reset and watchdog unchanged from the observed kernel
  family; boot-image packer check passed. SSH over USB does not depend on
  the display.
- Rollback: d1-boot.img (2836f713...) or codex-mt6370-indicator-boot.img
  (881b7ff0...).
- Rootfs: new modules.builtin* copied and depmod run, so the old
  mediatek-drm/mipi-dsi/backlight modules are not loaded over the
  built-in drivers. Other modules unchanged.
- Pass (boot): console readable and upright after one blank; dmesg
  "panel on", no DSI errors. Pass (colour): red/green/blue/white bands
  appear in that order and colour. Pass (blank): fb blank -> dark,
  "panel off, bias off", dsvpos/dsvneg read disabled; unblank -> picture
  back, "panel on", bias enabled. Fail: flicker, colour fault, lines,
  bias reading on after blank, or any DSI error. Stop at the first fault.

### D2 result: FAIL (hang), rolled back to D1

- Flashed with explicit approval. On glass: LK picture, then blank as
  Linux started (simpledrm removed), backlight on, no picture after.
  Host USB log: gadget up 15:23:15, gone 15:23:37, up 15:24:00 (reboot
  loop, likely panic=10), then a hang with no reset: the display drivers
  were built in, so the bind ran before init armed the watchdog. Only the
  power-key reset escaped. No log survived (raw `cache` holds only the old
  Android ext4; the Debian boot writes no log there).
- Rolled back with `mtk w boot d1-boot.img`; D1 boots as before.
- Lesson: a built-in driver that can hang runs before the watchdog escape.

### D2b: same code, display stack as modules (pre-flash check)

- DRM_MEDIATEK, PHY_MTK_MIPI_DSI, DRM_PANEL_COSMO_NT36672 = m. Cmdline adds
  `modprobe.blacklist=mediatek_drm` (alias autoload blocked; explicit
  modprobe works). Image `out/d2b-boot.img` SHA256
  6cced53fce234a1bca4b2340cc9177bfa7cc229cd6978ef7673849b81af616bf.
- Installed on the rootfs from this build, then depmod: mediatek-drm.ko
  (6d0d7d0e...), phy-mtk-mipi-dsi-drv.ko (1022547b...),
  panel-cosmo-nt36672.ko (19ad49ec...), drm_display_helper.ko,
  drm_dma_helper.ko. Other modules unchanged.
- Plan: boot to SSH with LK picture (simpledrm), `dmesg -w` streamed to
  the host, then `modprobe mediatek_drm` by hand. Watchdog armed by then;
  power-key reset as the second escape.

### D2b result: PASS (display on mainline, sleep-safe off/on)

- Flashed with explicit approval; booted 6.18.58-cosmo #29, LK picture on
  simpledrm, display modules not loaded, watchdog held by systemd (30 s).
- First `modprobe mediatek_drm` failed (Exec format error) before any
  driver ran: the rootfs modules.builtin predated D1, so depmod made the
  old backlight.ko a dependency ("exports duplicate symbol"). Fixed on
  the device: this build's modules.builtin{,.modinfo} installed, the
  stale kernel/drivers/video/backlight/backlight.ko removed (built in
  since D1), depmod. The gemini-debian cosmo rootfs needs the same.
- Second load: all components bound (crtc 1 skipped: ext path off),
  "panel on" 226 ms after bind, fbcon on mediatekdrmfb (135x33). On glass:
  one short blank at takeover, console upright, colours normal.
- Colour: red/green/blue/white framebuffer bands seen as white, blue,
  green, red (rotation 270) — pure colours, no tint or flicker.
- Blank (fb blank 4): "panel off, bias off"; dsvpos/dsvneg disabled;
  DB_CTRL2 0x7a -> 0x32; BL_EN 0x7e -> 0x3e; DB_STAT 0x00. Screen and
  backlight fully off.
- Unblank: "panel on", bias 5.4/5.4 V enabled, DB_CTRL2 0x7a, backlight
  766, picture correct.
- 5 automatic cycles (5 s off / 5 s stripes): bias off/on verified every
  cycle by register, all pass, no DSI errors.
- Open: why the built-in D2 bind hung (not needed while the stack is
  modular).

### D2c: autoload (pre-flash check)

- Same kernel as D2b; boot image packed without
  `modprobe.blacklist=mediatek_drm`, so udev loads the display after the
  watchdog is armed.
- Pass: LK picture, one short blank during boot, console on
  mediatekdrmfb, SSH up, "panel on" in dmesg. Fail: dark screen or hang.

### D2c result: PASS

- Flashed with explicit approval. Autoload: mediatek-drm bound at 3.43 s,
  "panel on" 3.71 s, fbcon on mediatekdrmfb 3.74 s; dsvpos/dsvneg
  enabled; systemd `running`. On glass: LK picture, one short blank,
  console. Display D2 complete: the kernel owns the panel and can switch
  it fully off (bias verified off) and back on.

## 2026-10-27 — Sleep S1: panel-bias guard + pm_test (pre-flash check)

Research (stock 4.4 spm_v4, vendor ATF strings, mainline 6.18): stock
suspend = SIP SPM_SUSPEND_ARGS (pcm flags 0x80098), SPM PCM watchdog 30 s
in reset mode, SSPM SPM_SUSPEND IPI, then PSCI CPU_SUSPEND 0x01010005;
stock system suspend never touches the display (Android blanks first:
lcm_suspend table, then display_bias_disable). Vendor ATF v1.3(debug)
897c76b (Feb 2021), SPM firmware v1.18.2 on `spmfw`.

- Change: built-in `cosmo-sleep-guard` (drivers/soc/mediatek). Its device
  .suspend runs after every .prepare (mediatek-drm switches the panel off
  in .prepare) and reads mt6370-dsvpos/dsvneg (regulator_is_enabled, MT6370
  regmap has no cache). Either on or unreadable: -EBUSY, the suspend is
  aborted and devices resume. A PM notifier refuses every suspend until
  the driver has probed. Read-only. DT node `sleep-guard`. Config adds
  PM_DEBUG + PM_SLEEP_DEBUG (/sys/power/pm_test).
- Image `out/s1-boot.img` SHA256
  9d424c9f4de159081eedf449f9b2a06b24adcd2deab012396eedb6aeb82d4c78
  (Image.gz-dtb e5a3d606...). Rootfs: all modules from this build installed
  (same 1407 files), depmod.
- Risk flags: new kernel config; the test cycles the panel off/on through
  the D2 driver path (user present). No panel, bias, PMIC-key, watchdog or
  reset code changed. pm_test never enters the firmware.
- Escapes: power-key reset and watchdog unchanged from the observed kernel
  family; packer keys check passed. During pm_test the watchdog is stopped
  by mtk_wdt .suspend for ~5 s (power key covers that window).
- Rollback: d2c-boot.img (26edf97b...).
- Note: fb0/blank reads 4 at boot while the panel is on (stale initial
  fb_info->blank); bias state is read from the regulators instead.
- Tests (Wi-Fi stopped, USB SSH; /usr/local/sbin/s1-test.sh, detached):
  T1 boot: dmesg "cosmo-sleep-guard ... armed: vpos 1 vneg 1".
  T2 pm_test=devices, display on: pass = "panel bias off", last_check
     "pass", state write exit 0, panel back on after ~5 s, bias enabled.
  T3 negative, mediatek_drm blacklisted (modprobe.d), LK panel lit:
     pass = suspend refused ("panel bias on"), write fails, refused=1.
  Fail: any hang, DSI error, bias reading on after T2's suspend, or T3
  not refused. Stop at the first fault.

### Sleep S1 result: PASS (guard observed both ways)

- Flashed with explicit approval; booted 6.18.58-cosmo #30.
- T1: `cosmo-sleep-guard sleep-guard: armed: vpos 1 vneg 1` at 0.41 s.
- T2 (pm_test=devices, display on): "panel off, bias off", guard "panel
  bias off (vpos 0 vneg 0)", then the suspend was aborted by mtu3:
  `ip sleep failed!!!` (-EBUSY, gadget mode, USB host attached). Panel
  back on, no DSI errors.
- T3 (mediatek_drm blacklisted, LK panel lit, mtu3 unbound for the run):
  "panel bias on (vpos 1 vneg 1), refusing sleep", -EBUSY, write fails,
  last_check "refused: vpos 1 vneg 1", refused=1. Blacklist removed.
- T2b (devices, mtu3 unbound): pass, 5 s wait, panel on, write exit 0.
- T4 (platform, mtu3 unbound): pass (late + noirq phases), panel on.
- Open: mtu3 does not reach IP sleep in gadget mode (wait_for_ip_sleep,
  U3D_SSUSB_IP_PW_STS1); suspend fails while it is bound. Test script
  NOUSB=1 unbinds/rebinds 11201000.usb around the run.
- Next: pm_test=processors (CPU_OFF/CPU_ON; CPU_ON after CPU_OFF fails
  today, see try18).

### Sleep S1: pm_test=processors (expected fail, recorded)

- 6.18.58-cosmo #30, mtu3 unbound for the run. Guard pass, then
  "Disabling non-boot CPUs": psci CPU7..CPU1 killed (0-4 ms each).
  "Enabling non-boot CPUs": CPU1..CPU7 each "failed to come online"
  (5 s timeout, "failed in unknown state : 0x0", -EIO). Resume finished
  on CPU0 only (`cpu/online` = 0); panel on, write exit 0. Reboot
  restored 0-7. Matches try18: vendor ATF CPU_ON after CPU_OFF fails.
  Stock lead: hps_v3 mtk_hotplug_cb.c CPU_UP_PREPARE(_FROZEN) for the
  first CPU of a cluster (armpll_control, mt_pause_armpll,
  mp_enter_suspend; big cluster vsram11 + vproc11 on).
- Bug found: mt6358-gauge soc_dwork (system_wq) ran during the 40 s
  resume window and read mt6370-charger over I2C while i2c-11 was
  suspended (`i2c i2c-11: Transfer while suspended`, WARNING in
  __i2c_smbus_xfer from mt6358_gauge_soc_dwork_func ->
  mt6370_chg_get_property). Fix: cancel the work in the gauge's
  .suspend and requeue it in .resume.

### Sleep G1: gauge and charger work frozen across suspend (pre-flash check)

- Change: mt6358-gauge queues soc_dwork on system_freezable_wq (was
  system_wq); mt6370-charger policy queue (temp, BC1.2, BC1.1 works) is
  alloc_ordered_workqueue(WQ_FREEZABLE | WQ_MEM_RECLAIM) (was
  create_singlethread_workqueue). Both run I2C/PMIC reads; freezable
  queues stop before devices suspend and resume after devices resume.
  No charger values or policy changed. mivr_dwork stays on system_wq
  (its IRQ handler holds pm_stay_awake until the work runs).
- Image `out/g1-boot.img` SHA256
  5d28b604286fdfd7744e0baaf9c5a7536966918e9810dc69f908f014103ead60
  (Image.gz-dtb 024f40f6...). Same config as S1; modules unchanged.
- Escapes: as S1 (power key, watchdog). Rollback: s1-boot.img (9d424c9f...).
- Test: pm_test=processors with mtu3 unbound (CPU_ON failures stretch the
  suspend to ~40 s, the window that exposed the bug). Pass: no
  "Transfer while suspended" warning; battery properties readable after
  resume; capacity follows charge_counter over the following minutes.
  Fail: the warning, or battery read errors. Reboot after (CPUs 1-7).

### Sleep G1 result: PASS

- Booted 6.18.58-cosmo #31. pm_test=processors (mtu3 unbound): guard
  pass, CPU1-7 failed to come online as before (~40 s resume), write
  exit 0, and no "Transfer while suspended" / WARNING in dmesg (S1 had
  one from mt6358_gauge_soc_dwork_func). Battery readable after resume
  (capacity 45, current_now -77 mA). Reboot restored CPUs 0-7.
- Not directly observed: the gauge work running again after thaw (no
  ftrace in this config; capacity/charge_now are computed at read time).

## 2026-10-27 — CPU hotplug: CPU_ON after CPU_OFF works

### H1: stock's POWER_DOWN_CORE SIP call after a CPU dies

- Stock 4.4 (hps_v3 `mtk_hotplug_cb.c` CPU_DEAD/CPU_DEAD_FROZEN) calls
  `mt_secure_call(MTK_SIP_POWER_DOWN_CORE, cpu)` = SMC 0xC2000218 after
  every CPU dies, and MTK_SIP_POWER_DOWN_CLUSTER (0xC2000215) plus ARMPLL
  off when a cluster empties. Stock arm64 PSCI cpu_die/cpu_kill are
  unchanged. Mainline makes none of these calls; the next CPU_ON then
  times out (try18, S1 pm_test=processors).
- Test module `tools/cosmo-hp/cosmo_hp.c` (out of tree, built against
  build/obj): CPUHP_BP_PREPARE_DYN teardown (runs on the control CPU
  after the CPU is dead) makes the SMC for CPUs in `mask`. No cluster
  calls, no ARMPLL or regulator changes. No new image (#31, g1-boot.img).
- Results (pass/fail set before each run):
  - mask=0x80, cpu7 off/on: SMC returns 0x0, "CPU7: Booted secondary
    processor 0x103". PASS.
  - mask=0xfe, CPU7..1 off then CPU1..7 on (big cluster fully empty):
    all return 0x0, all seven booted, online 0-7. PASS.
  - s1-test.sh processors (mtu3 unbound): "Disabling non-boot CPUs",
    seven SMCs 0x0, after the 5 s wait all seven booted within 9 ms,
    suspend exit, online 0-7. PASS (was ~40 s and CPUs 1-7 lost).
- Not done yet: cluster power-down (0xC2000215) and ARMPLL handling on
  empty clusters; a built-in driver in kernel/delta.

### H2: built-in cosmo-cpu-hotplug (pre-flash)

- Change: `drivers/soc/mediatek/cosmo-cpu-hotplug.c`
  (CONFIG_COSMO_CPU_HOTPLUG=y): the H1 call as a built-in driver, every
  CPU, only on "planet,cosmo-communicator". Counters in
  /sys/module/cosmo_cpu_hotplug/parameters/{calls,errors}. No other change.
- Image `out/h2-boot.img` SHA256
  c643ec1b5ae5924e8fa5b77e17c3f88214cfb946fca85fec4d7d88b10fb01258
  (Image.gz-dtb 620e9902...). Modules from the S1 build stay installed.
- Escapes: as S1 (power key, watchdog). Rollback: g1-boot.img (5d28b604...).
- Test: boot log has "cosmo-cpu-hotplug: core power-down after CPU_OFF
  enabled"; CPU7..1 off then on; s1-test.sh processors (mtu3 unbound).
  Pass: online 0-7 after each, calls = 14 then 21, errors = 0, no
  "failed to come online". Fail: any CPU missing or errors > 0.

### H2 result: PASS

- Flashed h2-boot.img (c643ec1b...), booted 6.18.58-cosmo #32. Boot log:
  "cosmo-cpu-hotplug: core power-down after CPU_OFF enabled" at 0.19 s.
- CPU7..1 off then on: online 0-7, calls 7, errors 0, no "failed to come
  online". (The pre-flash plan said 14 then 21; the driver makes one call
  per CPU going offline, so 7 then 14 is the correct count.)
- s1-test.sh processors (mtu3 unbound): guard pass, "Disabling non-boot
  CPUs" / "Enabling non-boot CPUs" 5 s apart, suspend exit, write exit 0,
  online 0-7, calls 14, errors 0. Resume took ~5.3 s (was ~40 s with
  CPUs 1-7 lost).

### P1: MTCMOS state and SPM firmware status (read-only, #32)

- Test modules `tools/cosmo-pwr/` (out of tree, read-only): cosmo_pwr
  reads SPM PWR_STATUS/PWR_STATUS_2ND (0x10006180/184, bit names from
  stock clk-mt6771-pg.c:378-401) and makes SIP SPM_FIRMWARE_STATUS
  (0xC200021B, stock mtk_spm.c:389); cosmo_pwr_sus logs the status in
  the noirq suspend and resume phases.
- Running: PWR_STATUS 0x000fff4e, 2ND 0x00007f4e. On: CONN, DPY, DIS,
  IFR, MP0 CPUTOP + CPU0-3, bits 13-14 (big cluster, unnamed in stock).
  Off: MD1, MFG (all), ISP, VEN, VDE, CAM, VPU (all), AUDIO.
  DIS_PWR_CON 0x00000e0d, CONN 0x0000010d, MFG/AUDIO 0x0000ff12.
- SPM_FIRMWARE_STATUS = 0x1: SPM firmware already loaded (preloader/ATF);
  stock's first suspend check passes as is.
- pm_test=processors: suspend_noirq and resume_noirq both 0x00007f4e
  (DIS 1, CONN 1, MFG 0). Nothing switches DIS off in suspend (&spm is
  disabled). Stock subsys_if_on() BUG()s on DIS on; CONN only warns.
  DIS is the only blocking domain.

### D1: scpsys manages DISP only, DISP off in suspend (pre-flash)

- Mainline facts (v6.18.58 drivers/pmdomain/mediatek/mtk-pm-domains.c):
  scpsys_add_one_domain() powers on every domain it adds unless
  KEEP_DEFAULT_OFF (:597-610); top-level nodes are taken with
  for_each_available_child_of_node (:983), sub-domains with
  for_each_child_of_node (:660, status ignored). scpsys_ctl_pwrseq_on()
  only sets PWR_ON/PWR_ON_2ND/RST_B and clears CLK_DIS/ISO (:259-271),
  so powering on the LK-on DISP domain changes no live bit. DISP power
  off adds INFRA bus protection and the SMI clamp (mt8183-pm-domains.h
  :104-128); the SMI regmap comes from device_node_to_regmap, which works
  with &smi_common disabled.
- mediatek-drm runtime PM: only OVL and RDMA enable it; DSI, COLOR,
  CCORR, AAL, GAMMA, DITHER and MUTEX do not, so they count as active and
  DISP never powers off at runtime. In system suspend genpd powers a
  domain off once every attached device has passed suspend_noirq.
- Change (DTS only): &spm enabled; AUDIO, CONN, MFG_ASYNC disabled; DISP
  sub-domains CAM, ISP, VDEC, VENC, VPU_TOP deleted; power-domains
  restored on mutex, ovl0, ovl_2l0, rdma0, color0, ccorr0, aal0, gamma0,
  dither0, dsi0 (iommus stay deleted). Other enabled consumers of
  disabled domains (afe-pcm: AUDIO, 13000000.syscon: MFG) have no driver
  bound today either.
- Image `out/d1-boot.img` SHA256
  c4304b178b671473651006aeb0f75255d5a913e65cee20355fe32cb6dec0c9af
  (Image.gz-dtb d56a6d3e...). Escapes: as S1 (power key, watchdog; the
  kernel config is unchanged). Rollback: h2-boot.img (c643ec1b...).
- Test (user watching the screen for the first boot and resume):
  1. Boot: display normal through boot, no flicker. dmesg has no
     mtk-power-controller error; pm_genpd_summary lists disp on with the
     display devices; PWR_STATUS as before (CONN on, MFG/AUDIO off).
  2. pm_test=processors with tools/cosmo-pwr/cosmo_pwr_sus loaded.
     Pass: "cpu1 dead" shows DIS 0 (CONN 1), resume_noirq shows DIS 1,
     the panel comes back with a normal picture, online 0-7.
     Fail: DIS 1 at cpu1 dead, or no or bad picture after resume
     (reboot -f, then roll back).

### D1 result: FAIL (DIS off works; no picture after resume)

- Flashed d1-boot.img (c4304b17...). Boot: screen normal (user), disp on
  with the 10 display devices (pm_genpd_summary), no power-controller
  error. PWR_STATUS 0x400fff4e: bit 30 now on (was off on h2; not named
  in stock clk-mt6771-pg.c or mainline mt8183 data; open).
- afe-pcm and 13000000.syscon: "deferred probe timeout ... failed with
  error -110" at 14 s (neither had a driver bound before either).
- pm_test=processors with cosmo_pwr_sus: suspend_noirq 0x40007f4e (DIS
  1), cpu1 dead 0x40006746 (DIS 0, CONN 1, MFG 0), resume_noirq DIS 1,
  "panel on", online 0-7. DIS off in suspend: PASS.
- Screen after resume: backlight on, no picture (user). No DRM/DSI
  error in dmesg; panel init commands went through. Display blanked
  via fb0 blank (dsvpos/dsvneg read disabled), then rebooted: normal.
- Cause (tools/cosmo-pwr/cosmo_smi.c, read-only, DIS on):
  fresh boot larb0 NONSEC_CON ports 0-4 = 0x2, port 5 = 0x0, ports 6-9
  = 0x1; SMI common L1LEN (0x100) 0xb, DUMMY (0x444) 0x1, larb0
  SW_FLAG (0x040) 0x1. After the DIS cycle: all ten ports 0x1 (F_MMU_EN,
  MMU on), L1LEN 0x2, DUMMY 0, SW_FLAG 0. With the M4U disabled, OVL
  and RDMA physical-address reads go nowhere.

### D1b: cosmo-smi-restore (pre-flash)

- Change: drivers/soc/mediatek/cosmo-smi-restore.c
  (CONFIG_COSMO_SMI_RESTORE=y) + DT node smi-restore@14019000 in the
  DISP domain (reg = SMI common, larb0; mapped, not requested). Saves
  SMI common 0x100/0x220/0x230-0x23c/0x300/0x444 and larb0
  0x024/0x040/0x200-0x208/0x380-0x3a4 in suspend_noirq (before genpd
  powers DISP off), writes them back in resume_noirq (after genpd powers
  it on, before the display resumes). Counter
  /sys/module/cosmo_smi_restore/parameters/restored.
- Image out/d1b-boot.img SHA256 3ac5a7367c48e03e22436b1811d745fdf5e7e8c19dbab000a5551feb3ae62290. Escapes as S1. Rollback:
  h2-boot.img (c643ec1b...).
- Test (user watching): boot normal; pm_test=processors.
  Pass: cpu1 dead DIS 0, picture back normal after resume, restored = 1,
  larb0 port0 NONSEC_CON 0x2 after resume. Fail: no or bad picture
  (blank fb0, reboot, roll back).

### D1b result: PASS

- Flashed d1b-boot.img (3ac5a736...). Boot normal (user); probe log
  "larb0 port0 NONSEC_CON 0x00000002".
- pm_test=processors with cosmo_pwr_sus: cpu1 dead 0x40006746 (DIS 0,
  CONN 1, MFG 0), resume_noirq DIS 1, "panel on", suspend exit, write
  exit 0, online 0-7, restored = 1. Picture back normal after resume
  (user). After resume (cosmo_smi): larb0 ports 0-4 0x2, port 5 0x0,
  ports 6-9 0x1, L1LEN 0xb, DUMMY 0x1, SW_FLAG 0x1 = fresh-boot values.
- Open: PWR_STATUS bit 30 (on since D1, unnamed).
- Next (sleep plan): in-sleep watchdog (stock SPM PCM WDT, proven with a
  fake hang), then first deep sleep the stock way.

### W1: in-sleep watchdog (SPM PCM WDT), read-only findings

- ATF (tee1, v1.3(debug):897c76b, BL31 at 0x54600000 = tee1 offset
  0xc40, disassembled): SIP SPM_ARGS (0xC2000228) case PCM_WDT (8)
  branches to an empty function (`ret`). Stock's
  `SPM_ARGS(PCM_WDT, 1, 30)` in spm_go_to_sleep does nothing on this
  firmware.
- The watchdog is armed by ATF's own suspend setup (0x546164a4, reached
  from SPM_ARGS(SUSPEND) and the PSCI suspend path) unless
  pwr_ctrl wdt_disable is set: PCM_CON1 bit 9 cleared, PCM_TIMER_VAL
  clamped to 0xfff0ffff, PCM_WDT_VAL = PCM_TIMER_VAL + 0xf0000 (30 s),
  PCM_CON1 bit 8 (WDT_EN) set; then SPM_CPU_WAKEUP_EVENT = 1 starts the
  SPM suspend program. The finish path clears WDT_EN.
- tools/cosmo-pwr/cosmo_rgu.c (read-only, #33): TOPRGU WDT_MODE 0x5d,
  REQ_MODE 0x003b0013 (SPM_SCPSYS bit 1 set), REQ_IRQ_EN 0x003a0010
  (bit 1 clear = reset mode): the boot chain already sets TOPRGU to
  reset on the SPM request (stock wd_spmwdt_mode_config(WD_REQ_EN,
  WD_REQ_RST_MODE)). Mainline mtk_wdt never writes REQ_MODE.
  ATF suspend pwr_ctrl (SIP 0xC2000229, SPM_PWR_CTRL_SUSPEND = 17):
  wake_src 0x0e87dde7, wdt_disable 0. PCM_CON1 awake 0x5808 (WDT off).
- So the stock suspend path brings the 30 s in-sleep watchdog with it;
  no kernel code is needed for it.

### W1 test: fake hang (tools/cosmo-pwr/cosmo_pcmwdt.c, no flash, #33)

- Method: on CPU3, SIP SPM_SUSPEND_ARGS(0x80098, 0, 2 s) then
  SPM_ARGS(SUSPEND) while awake (stock legacy-sleep first half); CPU3
  then spins with preemption off, so the SPM suspend program waits for
  a WFI that never comes. Pass set first: "armed" shows WDT_EN and
  WDT_VAL = TIMER + 0xf0000, the dmesg stream stops 28-40 s after
  "armed", the board reboots by itself. Fail: "NO RESET after 60 s".
- Armed (both runs): PCM_CON1 0x5928, TIMER 0x10000, WDT_VAL 0x100000,
  SPM_CPU_WAKEUP_EVENT 1.
- Run A (TOPRGU WDT on, systemd feeding it from the other CPUs): armed
  20:05:16.7, last line t+30 s, preloader on USB 20:05:50, Debian back.
  PASS.
- Run B (toprgu_off=1: WDT_MODE 0x5c, EN cleared as mtk_wdt_suspend
  does): armed 20:10:56.5, last line t+30 s, USB disconnect 20:11:27
  (30.7 s), preloader 20:11:29, Debian 20:11:46. PASS: the SPM
  request resets the board with the TOPRGU watchdog stopped.
- boot_reason=4 after both (also after a watchdog `reboot -f`), so the
  reset source is told apart by timing only.
- After run A the boot went to the rescue initramfs: the tripwire flag
  was still COSMO-TRY from the earlier d1b boot (not caused by the
  test). Run B's reset went straight to Debian.

### DS1: first real suspend with SPM args before SYSTEM_SUSPEND: FAIL (safe)

- tools/cosmo-pwr/cosmo_ds.c (syscore suspend: SIP
  SPM_SUSPEND_ARGS(0x80098, 0, 10 s), TOPRGU watchdog re-enabled as an
  escape); `NOUSB=1 s1-test.sh none` on #33.
- USB dropped 20:17:40, preloader 20:18:42: reset ~62 s later (TOPRGU
  dual mode, IRQ then reset at 2 x 31 s). No SPM timer wake at 10 s and
  no PCM watchdog reset at ~40 s: ATF does not run its SPM suspend
  program for PSCI SYSTEM_SUSPEND.
- pm_test=core with the same module: SUSPEND_ARGS on CPU0 returns 0,
  resume normal (panel on, online 0-7). The stop is inside
  SYSTEM_SUSPEND.

### DS2: stock suspend entry, built-in, off until enabled (pre-flash)

- Change: drivers/soc/mediatek/cosmo-spm-suspend.c
  (CONFIG_COSMO_SPM_SUSPEND=y). Boot unchanged: it only maps TOPRGU and
  SPM. Writing 1 to /sys/module/cosmo_spm_suspend/parameters/enable
  replaces the suspend ops: .enter makes SIP SPM_SUSPEND_ARGS(flags,
  0, wake_s * 32768), then psci_cpu_suspend_enter(0x01010005) (stock).
  keep_wdt (default on) re-enables the TOPRGU watchdog for the sleep.
- Image out/ds2-boot.img SHA256
  37beffc52ef738d8533fc5d1f26854ce5b42b7875a2a958295e87a464cfab08e
  (Image.gz-dtb 7b9682f8...). Escapes as S1. Rollback: d1b-boot.img.
- Test: enable, then `NOUSB=1 s1-test.sh none` (wake_s 10). Pass: back
  by itself in ~10-20 s, CPU_SUSPEND -> 0 with an SPM timer wake in R12,
  entered = returned = 1, online 0-7, picture normal (user). Safe fails:
  reset at ~40 s (SPM program ran, no wake: PCM watchdog) or ~62 s (no
  SPM program: TOPRGU). Hard fail: power-key long press.

### DS2 result: SPM path entered, no wake (safe fail)

- Flashed ds2-boot.img (37beffc5...), #34 boots as before
  ("cosmo-spm-suspend: ready"). enable=1, `NOUSB=1 s1-test.sh none`.
- USB dropped 20:26:38, preloader 20:27:20: reset ~40 s after entry =
  SPM timer (10 s) + PCM watchdog (30 s), not the TOPRGU 62 s. ATF now
  runs its SPM suspend program and arms the PCM watchdog, but neither
  the SPM timer wake nor the ATF finish (which disarms the watchdog)
  happened. Debian came back by itself.
- tools/cosmo-pwr/cosmo_latch.c after the reset: PCM_WDT_LATCH_0..11,
  WDT_LATCH_SPARE*, *_FIX all 0; the reset clears them. No post-mortem.
- Stock steps still missing before the WFI: SSPM IPI SPM_SUSPEND,
  GIC mask-all + SPM_IRQ0 + CIRQ, UART request-to-sleep; CONN MTCMOS
  is on (Wi-Fi up; stock only warns).

### DS3: stock SSPM handshake added (module, no flash)

- tools/cosmo-pwr/cosmo_sspm_peek.c (read-only): every SSPM mailbox slot
  holds the firmware's boot tag in the stock layout (mbox1 slots 2-9 =
  0x4d010608, IPI_ID_SPM_SUSPEND); the SSPM runs, nothing had sent an
  IPI.
- tools/cosmo-pwr/cosmo_sspm_spm.c: syscore suspend/resume send
  SPM_SUSPEND / SPM_RESUME (struct spm_data, 8 words, other fields 0)
  on mbox1 slot 2, IN_IRQ bit 1, ack polled on OUT_IRQ bit 1 (stock
  spm_to_sspm_command, IPI_OPT_POLLING).
- pm_test=core: SPM_SUSPEND ret 0 ack 0, SPM_RESUME ret 0 ack 0,
  normal resume, online 0-7. PASS.
- Real suspend (ds2 enable=1 + this module): USB dropped 20:43:48,
  preloader 20:44:21 (DS2 without the SSPM: 42 s). Still no wake.
  A reset ~31 s after entry fits neither the PCM watchdog (10 + 30 s)
  nor the TOPRGU two-stage 62 s seen in DS1; the cause is not known.
  Next: a breadcrumb that survives the reset (proven first) to tell
  "SPM never woke" from "woke, resume hung".

### DS4: every stock suspend step (pre-flash)

- Inventory, stock vs ours before DS4 (mtk_sleep.c, mtk_spm_sleep.c,
  mtk_spm_sleep_mt6771.c, mtk_spm_internal.c, 8250_mtk.c):
  - pcm_flags 0x80098: same. pcm_flags1: stock 0x300
    (__sync_big_buck_ctrl_pcm_flag: BIG_BUCK_OFF|ON, set unless MCDI or
    hotplug turned the big buck off); ours 0.
  - GIC: stock masks every SPI except SPM IRQ0 (SPI 187); ours left them.
  - SSPM SPM_SUSPEND/RESUME: added in DS3 (module).
  - UART: stock requests UART0 sleep (reg 0x2d, ack 0x2e) before WFI and
    skips the sleep if there is no ack; ours none.
  - CONN: Wi-Fi was on. `echo 0 > /dev/wmtWifi` (stock Wi-Fi off) runs
    mtk_wcn_consys_hw_pwr_off; PWR_STATUS then 0x000fff4c: CONN off,
    and the unnamed bit 30 off as well.
  - Not ported: CIRQ (keeps edge IRQs that arrive during sleep; no node
    in this DT), DLPT/IMIX PMIC sampling (battery estimate only).
- Change: cosmo-spm-suspend does all of the above in stock order, each
  step switchable through the "steps" parameter (bit 0 GIC, 1 SSPM,
  2 UART), flags1 parameter (default 0x300). Still off until enabled.
  Refuses (stock: BUG) if the SPM firmware is not loaded or DIS/MFG/ISP/
  VEN/CAM/VPU/VDE MTCMOS is on.
- Image out/ds4-boot.img SHA256
  c80d6dc8727a3504af4c015faaa8cd8ee1ecaee32297d61a0fd738cca9b0af2e
  (Image.gz-dtb a9692d19...). Escapes as S1. Rollback: ds2-boot.img.
- Test: Wi-Fi off (CONN 0), enable, `NOUSB=1 s1-test.sh none`, wake_s
  10. Pass: back by itself in ~10-20 s, CPU_SUSPEND 0, SSPM 0/0, UART 0,
  online 0-7, picture normal. Safe fails: reset ~30-60 s. Hard fail:
  power key.

### DS4 results (ds4-boot.img c80d6dc8, #35)

- Wi-Fi off (CONN 0), all steps, flags1 0x300: CPU_SUSPEND returns -95
  (PSCI NOT_SUPPORTED) at once, no sleep, clean resume; SSPM 0/0, UART
  ack 0. Same with flags1 0 and with steps 3 (no UART). steps 2 (no GIC
  step): hang, reset ~36 s. The GIC step makes ATF refuse.
- Cause: SPM IRQ0 (SPI 187) is pending in the GIC while SPM_IRQ_STA is 0
  (tools/cosmo-pwr/cosmo_spmirq.c). Stock declares it IRQ_TYPE_LEVEL_LOW
  behind the sysirq polarity block; nothing maps it on mainline, so the
  inverter bit is clear and the idle line reads as asserted. Enabling it
  for sleep gives ATF a pending wake.
- tools/cosmo-pwr/cosmo_spmirq0.c maps SPI 187 through sysirq as
  LEVEL_LOW and requests it with stock's handler (read SPM_IRQ_STA, SIP
  SPM_IRQ0_HANDLER 0xC200021C): GIC pending 1 -> 0, no interrupts.
- Probably also DS2/DS3: with SPI 187 disabled the SPM wake could not
  reach the CPU.
- Full stock sequence with the IRQ claimed (Wi-Fi off, steps 7, flags1
  0x300): enters, no wake, reset ~45 s (preloader 20:57:10, start
  20:56:21). Next: a reset-surviving breadcrumb (proven first) to tell
  "SPM never woke" from "woke, resume hung".

### Post-mortem channel: expdb (no new marker needed)

- ATF runtime log: RAM ring at 0xeff00000 (top of tee-reserved; "ATF
  log service is registered (0xeff00000, aee:0xeff3c000)"), INFO level,
  cleared at boot. tools/cosmo-pwr/cosmo_logscan.c finds and dumps it.
- After an abnormal reset LK saves crash records to the `expdb`
  partition (readable from Linux, /dev/disk/by-partlabel/expdb):
  SYS_ATF_LAST (ATF log, 128 KiB from 0xeff14000), SYS_ATF_CRASH,
  SYS_LAST_SPM_DATA (SPM 0x10006780-0x10006974 incl. PCM_WDT_LATCH_*,
  one record at a fixed offset, overwritten by each reset), SSPM logs.
- Saved ATF logs, every suspend attempt today: the last CPU goes down
  ("spmc: power off core 0.1 successfully"). pm_test runs and the -95
  runs continue with CPU_ON of cores 1-7. Every hang ends right there:
  ATF logs nothing inside CPU_SUSPEND (also not in the -95 runs).
  DS1: "ASSERT: get_sys_suspend_power_state_compat <149> : 0" (ATF
  asserts on PSCI SYSTEM_SUSPEND).
- Last SPM record (DS4 full sequence): 0x800 0x08490000, 0x808
  0xffffffff, 0x80c 0x0000e344, 0x814 0x50140000, 0x818 0x1f, 0x838 0x3,
  0x83c 0xfff, 0x888 0x222, others 0. Field meanings not in stock
  (mt6763 CSPM analogue: LATCH0 = PCM_FSM_STA; awake SPM FSM reads
  0x02108490).

## 2026-10-27 — DS5: stock boot-time SPM/DVFSRC start; first deep sleep wakes

### Inventory: stock boot-time VcoreFS setup vs mainline

- Stock Gemian 4.4 on this unit (dmesg): spm_module_init sends SIP
  SPM_ARGS(SPMFW_IDX, 0, ext_buck 0) (`__spmfw_idx 0x0 (type:3
  freq:3600)`), then spm_vcorefs_init: VCOREFS CMD_3 x2 (Vcore DVS
  entries), CMD_0 (curr opp), CMD_1 (`pcm_flag: 0x8400`), dvfsrc_init,
  mtk_rgu_cfg_dvfsrc; idle at opp 3 (Vcore 0.725 V, DDR 1600 MHz). The
  MT6771 header is mtk_spm_vcore_dvfs_mt6771.h (DVS_EN 1, DFS_EN 1,
  VMODEM_VCORE_COBUCK 1); its DVFS-disabled branch also starts the SPM
  program with DIS_VCORE_DVS | DIS_VCORE_DFS and runs dvfsrc_init.
- Not leads: clk_buf_init_pmic_clkbuf/_pmic_wrap are `#ifndef
  __KERNEL__` (preloader does them, expdb log); mtk_spm_pmic_wrap.o is
  not built for MT6771 (Vcore table goes to ATF through CMD_3).
- PCM watchdog timing (W1 disassembly): PCM_WDT_VAL = PCM_TIMER_VAL +
  30 s, so the reset time follows wake_s whether or not the wake fired;
  varying wake_s cannot locate the hang.
- tools/cosmo-pwr/cosmo_vcfs.c (read-only, 96428fe), mainline before
  any change: SPM_DVFS_CMD0..15 fully set by ATF (same table as
  upstream TF-A mt8183; CMD0 0.700 V vs stock 0.725 V); PCM_REG15 0,
  SW_RSV_5 0xffffffff (stock 0x80000001); DVFSRC BASIC_CONTROL 0x8, all
  other registers 0; TOPRGU LATCH_CTL 0x1f71, DEBUG_CTL2 0xff (stock
  0x3f71 / 0x2ff). infra_dvfsrc gate open (INFRA1_CG_STA bit 7 clear,
  kept by clk_ignore_unused only).

### DS5 stage A: start the SPM program and DVFSRC as stock (awake)

- tools/cosmo-pwr/cosmo_vcfs_start.c (does nothing unless go=1):
  SPM_ARGS(SPMFW_IDX, 0, 0), VCOREFS(CMD_0, opp 0), VCOREFS(CMD_1,
  0x8418 = stock 0x8400 | DIS_VCORE_DVS | DIS_VCORE_DFS; refuses flags
  that enable DVS/DFS), stock dvfsrc_init writes (LP4X 3733 / LP4 2400
  branch, QOS_EN 0). Left out: CMD_3, SSPM QoS, mtk_rgu_cfg_dvfsrc.
  Refuses if the SPM firmware is not loaded, PCM_REG15 != 0 or the
  DVFSRC clock is off.
- Pass set first: SIPs return 0, PCM program starts, DVFSRC reads back
  as written, Vcore stays 0.8 V, board stable 2 min.
- Result (#35, ds4-boot.img, suspend inhibited): all SIPs 0; after
  CMD_1 PCM_REG15 0x819 -> running; after 2 min SW_RSV_5 0x80000001
  and DVFSRC LEVEL 0x00010000 (both = stock), SPM_SW_FLAG 0x8418,
  SPM_DVS_LEVEL 0x00010002, SPM_DFS_LEVEL 1; vcore 0.800 V,
  vsram_others 0.900 V, vdram1 1.125 V unchanged. PASS.

### DS5 stage B: DS4 sleep on top of stage A — PASS (timer wake)

- One variable vs DS4: stage A state. Wi-Fi off, cosmo_spmirq0 loaded,
  cosmo-spm-suspend enable=1 (flags 0x80098/0x300, steps 7, wake_s 10,
  keep_wdt), `NOUSB=1 s1-test.sh none`.
- Result: suspend entry/exit clean, CPU_SUSPEND 0, entered = returned =
  1, SSPM SPM_SUSPEND/RESUME 0/0, UART ack 0, online 0-7, panel off
  then on, sleep guard pass. /sys/kernel/debug/sleep_time: one sleep in
  the 8-16 s bucket (RTC-measured), suspend_stats success 1, no reset
  (uptime continued). Picture normal after resume (user). PASS.
- Open: R12 0 and WAKEUP_STA 0 after resume (R13 0x86040001, EXT
  0x400250a9, FSM 0x02710640, SW_DEBUG 0x001910fc): the wake source is
  not where cosmo-spm-suspend reads it. One run only; repeat before
  relying on it. Next: wake-source readout, then the stage A sequence
  at boot in the kernel, then sleep current.

## 2026-10-28 — DS6: wake status read the stock way; timer wake confirmed

- Change (b6c3434): cosmo-spm-suspend prints stock's wake status
  (__spm_get_wakeup_status / __spm_output_wake_reason): R12 from the
  firmware backup SPM_SW_RSV_0 (0x608), wake_misc SPM_BSI_D0_SR,
  timer_out SPM_BSI_D1_SR, event_reg SPM_BSI_D2_SR, assert PC
  PCM_REG_DATA_INI, r13, idle/req status, debug flags, ISR. Verdict as
  stock: PCM_TIMER = R12 bit 0 and WAKE_MISC bit 19. DS5 read live
  PCM_REG12 (0x130), which the firmware reuses, hence its R12 0.
- Image ds6-boot.img (d27bfad8…, #36). Same setup as DS5 stage B:
  Wi-Fi off, cosmo_spmirq0, cosmo_vcfs_start go=1 (PCM_REG15 0xb79,
  SW_RSV_5 0x80000001), enable=1, steps 7, wake_s 10,
  `NOUSB=1 s1-test.sh none`.
- Pass set first: CPU_SUSPEND 0, "wake up by PCM_TIMER", assert_pc 0,
  timer_out about 327680 (10 s at 32 kHz).
- Result: CPU_SUSPEND 0; wake up by PCM_TIMER; assert_pc 0x0;
  timer_out 327695 (10.0 s); r12 0x1, wake_misc 0x80000; r13
  0x86040001; debug_flag 0x1910fc 0x0; idle_sta 0x9ff; req_sta
  0x100000; event_reg 0x90100000; isr 0x0; raw_ext_sta 0x400250a9;
  pcm_flag 0x88098 0x340; SSPM 0/0, UART 0; sleep_time 8-16 s bucket;
  no reset; panel on after resume. PASS. Second clean timer wake (DS5
  was the first).
- Next: stage A at boot in the kernel (replaces cosmo_vcfs_start and
  cosmo_spmirq0), then sleep current.

## 2026-10-28 — DS7: boot-time SPM setup in the kernel; first sleep current

- Change (4d688fe): cosmo-spm-suspend does the SPM IRQ0 polarity and
  the SPM program + DVFSRC start at boot (late_initcall). Image
  ds7-boot.img (a87a3dd0…, #37).
- Boot check PASS: "SPM program started: SIP 0/0/0, flag 0x8418,
  PCM_REG15 0x56d, 0 readback mismatches", boot_ready Y, spm-irq0 on
  MT_SYSIRQ 187 Level. 10 s sleep with no tool modules loaded: wake up
  by PCM_TIMER, timer_out 327695. PASS.
- New bug: keyboard dead after every deep sleep. aw9523-keypad (i2c4
  0x5b) writes time out (-110) from the resume (first at resume, then
  every 2 s). Fresh boot fixes it. Other I2C users (gauge) fine.
- keep_wdt finding: systemd RuntimeWatchdogSec=30s sets the TOPRGU
  timeout to 30 s; keep_wdt re-arms TOPRGU for the sleep, so any sleep
  longer than ~30 s is reset (a 300 s run reset ~30-45 s in; DS4's
  ~45 s resets fit too). Long sleeps need keep_wdt=0; the in-sleep
  escape is then the SPM PCM watchdog (wake + 30 s, W1) and the power
  key.
- Measurement (USB unplugged, Wi-Fi off, panel off; battery 4.04 V;
  coulomb counter = battery charge_counter, RTC-measured time):
  - awake idle 121 s: CAR -159 mA vs mean current_now -169 mA
    (24 samples): CAR reading confirmed.
  - deep sleep, wake_s 300, keep_wdt 0: wake up by PCM_TIMER,
    timer_out 9830415 (300.0 s), dt 302 s, CAR -7164 uAh =
    **85 mA average** (includes ~2 s of entry/exit).
- Next: find the remaining ~85 mA (compare stock sleep current on this
  unit; off-SoC loads: MT6370, panel/touch, keyboard, modem/radio
  rails), and the keyboard-after-resume bug.

## 2026-10-28 — DS8: keyboard after deep sleep fixed (i2c4 channel mode)

- Cause: MT6771 i2c4 is a multi-channel controller (vendor
  ch_offset_default 0x100). Deep sleep clears its secure channel-mode
  registers (base + 0xf98 ROLLBACK, + 0xf8c MULTI_DMA); LK sets them at
  boot, mainline never does, so every transfer timed out (-110) after
  resume. Vendor i2c-mtk.c mt_i2c_resume_noirq() restores them with
  SIP I2C_SEC_WRITE 0xC20002A0 (id, reg, val), clocks on.
- Proof (tools cosmo_i2cmch, 80ec98b): after a sleep, both SIP calls
  returned 0, the timeouts stopped, and a keyboard driver rebind worked
  (user typed).
- Fix (c9498f2): i2c-mt65xx resume_noirq makes the two calls for buses
  with mediatek,sec-mch-id (i2c4 = 4). Image ds8-boot.img (79047a50…,
  #38).
- Test: 10 s deep sleep, wake up by PCM_TIMER, 0 keyboard errors 15 s
  after resume, keys work without a reboot (user). PASS.
- Note: after the ds8 mtk write the first manual reset went to
  recovery (no Linux boot in the journal); a second reset booted
  normally.

## 2026-10-28 — Sleep current: PMIC regulator sleep modes (group 1) — no gain

- cosmo_pmiclp (read-only): 13 MT6358 rails lack stock
  PMIC_LP_INIT_SETTING's SRCLKEN sleep control (OP_EN 0x0001 only).
  vrf18/vrf12/vfe28 are off anyway; the other 10 are software-enabled.
- cosmo_pmicw: stock OP_EN/OP_CFG bits for vusb, vaud28, vaux18, va12
  (low power on SRCLKEN0/2) and vbif28 (off on SRCLKEN0/2), runtime.
- A-B-A, 300 s timer sleeps, USB unplugged, Wi-Fi function off, panel
  blanked: 88.1 / 88.1 (group 1) / 86.9 mA. All PCM_TIMER wakes. No
  measurable gain (charge counter step ~101 uAh = ~1.2 mA per run).
  Regulator low-power modes only cut regulator quiescent current; the
  ~85 mA is an active load. Core-rail group not tried (wake risk, same
  expected size).
- Seen: with fb blanked, the backlight lights briefly at each resume.

## 2026-10-28 — Sleep current: GPIO160 (HDMI power) — no gain

- GPIO160 = stock sil9022_hdmi_pwren (HDMI power, shared with the
  keyboard-light supply); stock drives it low with HDMI and the light
  off. The boot loader leaves it high and Linux never claims it.
- tools/cosmo-pwr/cosmo_gpo sets an output pin's data-out bit (DOUT
  0x100 + 0x10 per 32 pins). Awake A/B/A 169.6/169.5/163.5 mA, sleep
  86.9 (high) / 86.9 (low) mA. Keyboard fine. No effect.
- Ruled out as well: modem MD1 MTCMOS off; CONN off with Wi-Fi off
  (PWR_STATUS bit 30 follows Wi-Fi); LEDs and keyboard light at 0.
- Open: the gauge reading has only been checked against itself. MT6358
  FG_OFFSET reads 0x45 (~26 mA); stock reads current raw too. A stock
  sleep measurement on this unit is the missing control.

## 2026-10-28 — Stock sleep current on this unit: ~85.5 mA (= ours)

- Gemian 4.4 (stock kernel) flashed for a reference. Modems off via
  oFono (Online/Powered false on /ril_0 and /ril_1; with the modem on,
  319 of 320 stock sleeps were woken by CCIF0 within seconds), Wi-Fi
  off, USB unplugged, natural autosleep.
- Raw MT6358 coulomb counter read through stock pmic_access (CAR_CON0/1,
  read only; stock's gauge thread latches it), logged at each change.
  Gaps in wall time are sleeps. 10 sleeps of 110-591 s: 85.3-86.3 mA
  each, same counter basis as cosmo-linux618 (no car_tune).
- Mainline deep sleep (DS7/DS8): 85-88 mA. Stock's modem-off sleep SPM
  status equals ours (r13 0x84/86040001, req_sta 0x100000, idle_sta
  0x9ff). Mainline sleep current matches stock; the remaining current
  is the board's, as this gauge reads it.
- Stock FG_OFFSET 0x55, FGADC_CON0 0x2529 (adds FG_ZCV_DET_EN) vs ours
  0x45 / 0x2129; both run FG_CAL auto calibration.
- Seen: after reflashing Gemian, Xorg crash-looped in the hwcomposer
  step on the first two boots, then came up on the third. RTC read
  year 2094 under stock after mainline set it (year encoding).

## 2026-10-28 — RTC year in the vendor encoding (rtc1) — PASS

- Stock capture: TC_YEA 0x3a = 58 for 2026; vendor mtk_rtc_common.c
  RTC_MIN_YEAR 1968, RTC_MIN_YEAR_OFFSET = 68 for time and alarm.
- Change (03caf2f): rtc-mt6397 applies a year offset of 68 when the DT
  has "mediatek,rtc-year-base-1968" (Cosmo &mt6358rtc), range
  1968-2095. Image rtc1-boot.img (470dd569…, #39).
- Pass set first: RTC = UTC date after NTP with raw TC_YEA 0x3a; correct
  clock at early boot after a reboot; alarm reads back with the right
  year.
- Result: first boot read 2094 (old encoding, as expected); after the
  NTP sync CONFIG_RTC_SYSTOHC rewrote it: rtc0 2026-10-29, TC_YEA 0x3a.
  Alarm +60 s read back 2026-10-29 00:32:14, AL_YEA low bits 0x3a.
  Reboot: "setting system clock to 2026-10-29T00:33:23 UTC" at 0.31 s.
  PASS.

## 2026-10-29 — "reboot into recovery" = rescue initramfs; boot-ok without USB

- The screen seen after some reboots was the rescue initramfs, not LK
  recovery. Read-only checks: RTC_PDN1 recovery bits clear (live and in
  every LK entry in `expdb`), `para` BCB empty, `expdb` LK ring 7 normal
  boots + 1 power-off charging boot (mode 8), no recovery boot. LK's
  recovery key is PMIC key 17 (sw KEY_VOLUMEUP).
- Cause: cosmo-boot-ok only wrote COSMO-OK once usb0 had an address. Boot
  -3 on 2026-10-28 17:19 (USB unplugged) logged "usb0 has no address after
  90 s: boot NOT confirmed"; the next boot went to rescue.
- Fix: cosmo-boot-ok now confirms once ssh.service is active (no network
  needed). Files now in the repo under rootfs/ (they were device-only).
  Installed; manual run wrote COSMO-OK. Unplugged-boot acceptance test
  still to do.
- reboot/shutdown/poweroff/halt for any user without a password:
  /usr/local/bin wrappers + /etc/sudoers.d/cosmo-power. As a normal user
  over SSH, `shutdown -k +5` and `shutdown -c` worked.
- Power-key hold reboots: no Linux input device for the power key (MT6358
  keys disabled), so a hold only fires the PMIC long-press hardware reset.

## 2026-10-29 — PMIC power key on (pk2, not yet flashed)

- Stock: all MT6771 defconfigs CONFIG_ONEKEY_REBOOT_NORMAL_MODE; hal_kpd.c
  sets PWRKEY_RST_EN 1, HOMEKEY_RST_EN 0. Live TOP_RST_MISC under rtc1 =
  0x1225 (bits 13:12 = 1, 9 = 1, 8 = 0); the preloader's 0x1325 does not
  survive to Linux. Key status (TOPSTATUS bits 1/3) and interrupt enables
  (PSC_TOP_INT_CON0 bits 0-3) in mainline match vendor upmu_hw.h.
- Delta drivers/input/keyboard/mtk-pmic-keys.c: MT6358 TOP_RST_MISC layout
  (HOMEKEY_RST bit 8, PWRKEY_RST bit 9, time bits 13:12).
- DT: mt6358keys on, long-press-mode 1, power-off-time-sec 1 (writes
  0x1200 under mask 0x3300 = unchanged 0x1225); no wakeup-source yet; home
  input = KEY_VOLUMEUP (stock kpd_sw_rstkey 115).
- bin/build-boot-img.sh guard: keys may be on only with the fixed driver
  and these values.
- Userspace: cosmo-power-key (hold 3 s = poweroff), logind ignores the key.
- Image pk2-boot.img 6ee40b41…. Test pass/fail written before flashing:
  TOP_RST_MISC reads 0x1225 after boot (else stop, back to rtc1); with
  cosmo-power-key stopped, an 8 s hold resets the board; tap = nothing;
  3 s hold = clean poweroff (journal line on the next boot).
- Result on pk2 (#40): TOP_RST_MISC 0x1225 after boot (unchanged). PASS.
  3 s hold: clean poweroff twice (14:51, 14:52; journal "held 3 s,
  powering off", full shutdown). PASS. With cosmo-power-key stopped, a
  hold reset the board at ~10 s by the user's count (stock measured ~8 s,
  same TD value); previous boot's journal ends without a shutdown. PASS.
  logind watched mtk-pmic-keys and did nothing. Service back after reset.

## 2026-10-29 — Display on wake from deep sleep: PASS (no code change)

- Stock: system suspend does not touch the display. mtkfb_resume() only
  logs; the panel comes back when userspace unblanks the fb
  (mtkfb_blank UNBLANK -> mtkfb_late_resume -> primary_display_resume).
- Earlier "backlight flash, no picture" runs: the sleep-current scripts
  blanked fb0 before the sleeps and unblanked only at the end.
- Test tools/sleep-tests/disp1.sh (pk2 #40), 10 s deep sleep, PCM_TIMER
  wake, r13 0x86040001, Wi-Fi function off, mtu3 unbound for the run.
  Pass: picture + backlight after resume, no flicker, no DSI error.
  - A, display on: panel off + bias off, guard pass, "panel on" after
    resume, bias on, backlight 766. Picture normal on glass. PASS.
  - B, fb0 blanked first: backlight 0, bias off. After resume, still
    blanked, the kernel turned the panel on by itself ("panel on", bias
    on, bl_power 0, backlight 766); unblank 2 s later exit 0. Picture
    normal on glass. PASS.
- Open: B differs from stock. The fbdev blank commits the CRTC inactive,
  so the state saved by drm_mode_config_helper_suspend should keep it
  off on resume; the path that turns it back on is not identified. Likely
  also the source of the short backlight light-up at each resume seen in
  the sleep-current runs.
- Note: fb0/blank in sysfs is stale after resume (reads 1 with the panel
  on); use the dsvpos/dsvneg regulator state.

## 2026-10-29 — Sleep with Wi-Fi on: CONN2AP wakes the AP after ~1 s

- Test (tools/sleep-tests/wifi1.sh 10; no flash, pk2-boot.img #40): Wi-Fi
  left on and associated (no `/dev/wmtWifi` off), fb0 blanked, USB
  controller unbound, 10 s timer, keep_wdt 1. Pass/fail fixed first:
  pass = timer wake after ~10 s and Wi-Fi works without a restart;
  partial = early wake by another source or Wi-Fi needs a restart;
  safe fail = watchdog reset; hard fail = power-key reset.
- Result, 3 runs: **partial**. Deep sleep entered every time
  (CPU_SUSPEND 0, no hang), but woken after ~1 s (timer_out 32317 and
  32413 = 0.99 s; third run under 1 s) by r12 0x20 = CONN2AP_SPM_WAKEUP_B.
  r13 0x86046001 (Wi-Fi off: 0x86040001): CONN_STATE and CONN_SRCCLKENA
  set; req_sta 0x100400 (Wi-Fi off: 0x100000). Wi-Fi associated and
  pinging the gateway 5 s after resume, no restart.
- Wake mask is stock's (ATF pwr_ctrl wake_src 0x0e87dde7, CONN2AP bit 5
  included), so the difference is in what the Wi-Fi chip does.
- Lead: stock turns on the firmware's host-suspend mode from userspace,
  driver command `SETSUSPENDMODE 1` (wlanSetSuspendMode: packet filter,
  multicast list, net address offload; CFG_ENABLE_EARLY_SUSPEND is 0 in
  include/config.h). Our port cannot receive it: the command arrives as
  SIOCDEVPRIVATE+1, which 6.18 routes to ndo_siocdevprivate, and
  gl_init.c only sets ndo_do_ioctl. Not yet known whether the ~1 s wake
  is traffic or a chip-side timer.
- Script bug in the first version: a sleep under 1 s divided by zero,
  the script exited with USB unbound and fb0 blanked (backlight on, no
  picture: the kernel's own unblank at resume). Fixed with an EXIT
  trap that rebinds USB, resets the parameters and unblanks.

## 2026-10-29 — CPU DVFS: stock inventory; C1 frequency switching (pre-flash)

### Inventory (details: docs/cpufreq.md)

- Stock runs CPU DVFS in the SSPM (`CONFIG_HYBRID_CPU_DVFS`, set by
  SSPM support): the kernel only fills CSRAM 0x0011bc00 and sends IPIs.
  Mainline mediatek-cpufreq does the same steps in the kernel, in the
  same order as stock's kernel-side path.
- Vsram is tracked to Vproc in the MT6358 (read live: TRACKING_CON0..3
  0x0006 0x1000 0x6340 0x0000 for both rails = Vproc + 100 mV, 0.900 to
  1.11875 V). Matches every stock Vsram value. Proc supply only.
- This unit's base table is fy5tTbl (V5_T); stock-reference.md values
  are after EEM. Stock EEM bounds: little/CCI <= base, big <= base +
  62.5 mV; colder than 25 °C uses another table. Our table: per OPP the
  higher of base and stock's observed value.
- Live clocks (tools/cosmo-pwr/cosmo_cpuclk.c, read-only, #40): LL
  1.100 GHz, L 1.200 GHz, CCI 598 MHz (ccipll 1.196 GHz with the MCUCFG
  divider at /2; mainline clk-mt8183 does not model that divider).
  Vproc11/12 0.800 V, Vsram 0.900 V.
- Stock idle: WFI + MCDI (cpuidle-mt67xx_acao_v3.c), same PSCI params as
  mainline, plus SSPM MCDI mailbox writes that mainline lacks.

### C1: cpufreq, frequency switching only (pre-flash check)

- Change: DTS only. Own OPP tables (stock frequencies), proc-supply on
  CPUs 0-7, little 793-1417 and big 793-1131 MHz (all OPPs where the table
  needs <= 0.800 V), vproc11/vproc12 constraints pinned to 800000 uV. CCI
  gets the table but no supply (mtk-ccifreq stays unbound; CCI stays at
  598 MHz). Kernel Image unchanged (5caad925…).
- Risk flags: none of PMIC keys / TOP_RST_MISC, watchdog, reset path,
  display, new kernel config. PMIC write: the regulator core sets the
  pinned 0.800 V once at boot (same value). New frequency/voltage pairs:
  little 1248-1417 MHz at 0.800 V (stock needs 0.7375-0.800 V).
- Escapes: power-key reset (observed, pk2 #40), watchdog (observed,
  try11+; unchanged). Rollback: pk2-boot.img.
- Test (tools/cpufreq-tests/c1-test.sh):
  - boot: policy0 + policy4 exist, schedutil, no cpufreq errors;
    mtk-ccifreq still "failed to get proc regulator".
  - `steps`: every OPP of both policies under userspace; PASS each if
    cpuinfo_cur_freq = target and PLL x divider readback within 0.1 %
    and Vproc11/12 = 800000. CCI readback 598000 at the end.
  - `stress 300`: 8 md5 workers at max OPP 5 min: no hang, no md5
    mismatch, Vproc stays 0.800 V, temp below 68 °C (first passive trip).
  - 10 s deep sleep (as DS8): wake up by PCM_TIMER, keyboard and display
    after wake, then `steps` again PASS.
  - Fail: any hang or reset, any step FAIL, md5 mismatch, Vproc change.

### C1 result: PASS (c1-boot.img ffc568dc…, #40, Image 5caad925…)

- Boot: policy0 (793-1417 MHz) and policy4 (793-1131 MHz) on schedutil;
  "Running at unlisted initial frequency" 1099999 / 1199999 -> 1131000
  kHz; mtk-ccifreq "failed to get proc regulator" as planned; Vproc11/12
  800000, Vsram 900000.
- steps: all 11 OPPs PASS (cpuinfo_cur_freq = target, PLL readback
  exact, Vproc 800000). CCI 598000 unchanged.
- stress 300: 8 workers, no md5 mismatch, runs 2213-2216 (CPU0-3) and
  2545-2547 (CPU4-7), temperature 40.9 -> 46.7 °C, Vproc 800000 throughout.
- Deep sleep (tools/sleep-tests/disp1.sh on, 10 s) twice: wake up by
  PCM_TIMER, timer_out 327695, panel off/on. With both policies held at
  1131 MHz (userspace), the PLLs read 1131/1131 MHz after resume: the
  ARMPLL settings survive deep sleep. steps PASS after resume. Picture
  and keyboard normal throughout (user).
- Unrelated: after the second run Wi-Fi failed one 4-way handshake and
  NetworkManager gave up ("no-secrets"); `nmcli con up` fixed it.

### C2 test module: CCI divider /2 -> /1 at the same rate (no flash)

- tools/cosmo-pwr/cosmo_ccidiv.c on c1 (#40): ccipll 1196 -> 598 MHz
  (posdiv /2 -> /4, one write), then MCUCFG 0x7c0 divider sel 10 -> 8.
  Real rate 598000 -> 299000 -> 598000 kHz; clk now reports 598000
  (DIV 0x03150aff -> 0x03100aff). exercise=1: through clk26m as the
  intermediate parent to 546000, 481000, 598000 kHz, each exact. steps
  PASS afterwards, Vproc 800000. PASS.
- Mainline's CCI intermediate (armpll_div_pll1 = mainpll 1092 MHz) would
  run the CCI at 1092 MHz during every change once the divider is /1;
  stock pairs that rate with 0.894-0.950 V. clk26m is a parent of the
  same mux and lies below every OPP.

### C2: CCI devfreq on, Vproc still pinned (pre-flash check)

- Change: kernel/delta/drivers/devfreq/mtk-cci-devfreq.c (module):
  probe moves LK's divider /2 to /1 at 598 MHz as the test module did,
  only on planet,cosmo-communicator and only from LK's exact state
  (divider /2, ccipll 1196 MHz), else refuses to probe. DTS: CCI
  proc-supply vproc12, intermediate clk26m. Tables and the 0.800 V pin
  unchanged. No new config.
- Risk flags: none of the listed ones. New: CCI rate changes 273-689
  MHz at 0.800 V (stock needs 0.600-0.800 V there).
- Escapes: power-key reset, watchdog (both observed, unchanged).
  Rollback: pk2-boot.img (its DTB has no CCI supply; the new module
  would still run the divider fix, then fail at the regulator as today).
- Test (c1-test.sh, now with CCI checks):
  - boot: "cosmo: CCI divider /2 -> /1 at 598 MHz", one devfreq device,
    no ccifreq/cpufreq errors.
  - steps: other cluster held at 793 MHz; PASS each if the CPU checks of
    C1 pass and CCI PLL readback = devfreq cur_freq = the paired OPP.
  - stress 300 and one 10 s deep sleep as C1; steps PASS after resume.
  - Fail: any hang or reset, any FAIL line, Vproc change.

### C2 result: PASS (c2-boot.img d49e101b…, #40 DTB, module from 055fb57)

- Boot: "mtk-ccifreq cci: cosmo: CCI divider /2 -> /1 at 598 MHz (div
  0x03100aff)" at 3.0 s; devfreq cci, governor passive, 273-689 MHz;
  Vproc 800000.
- steps: 11/11 PASS, CCI PLL = devfreq = paired OPP at every step
  (273 ... 689 MHz). A mismatch read right after switching back to
  schedutil was a race (steady-state reads agree, 5 samples).
- stress 300: no md5 mismatch, CCI 689 MHz throughout, 46.1 -> 48.9 °C,
  runs 2219-2224 / 2550-2554 (C1: 2213-2216 / 2545-2547).
- 10 s deep sleep: wake up by PCM_TIMER, panel off/on, Wi-Fi back on its
  own; steps PASS after resume.
- c1-test.sh now checks Vproc11/12 against the table (clamped to the DTS
  constraints) and Vsram against the MT6358 tracking rule; a forced
  wrong expectation (0.700 V) prints FAIL for both rails.

### C3a: big-cluster Vproc follows the table (pre-flash check, user present)

- Change: DTS only. vproc11 constraints 800000-800000 -> 706250-800000.
  Big OPPs unchanged (793-1131 MHz at 0.70625 / 0.73125 / 0.75625 /
  0.78125 V = stock's EEM values on this unit, each above stock's base
  table). Vsram11 stays at its 0.900 V floor. vproc12 stays pinned.
- First voltage change of the project on the CPU rails. Down only:
  nothing can exceed 0.800 V.
- Escapes: power-key reset, watchdog (observed, unchanged; a CPU fault
  at too low a voltage ends in the watchdog reset). Rollback: c2-boot.img.
- Test:
  - boot: vproc11 at a table value for policy4's frequency, no errors.
  - steps: as C2, plus vproc11 = table value at each big OPP (0.70625
    at 793 MHz ... 0.78125 at 1131 MHz), vproc12 800000, Vsram per the
    tracking rule.
  - stress 300 (big at 1131 MHz / 0.78125 V): no md5 mismatch.
  - 10 s deep sleep; steps PASS after resume.
  - 10 min idle at schedutil (big mostly 793 MHz / 0.70625 V): no hang.
  - Fail: any hang or reset, any FAIL line.

### C3a result: PASS (c3a-boot.img b046145d…, 4f79839)

- Boot: vproc11 706250 [706250-800000], vproc12 800000 pinned, no new
  errors.
- steps: 11/11 PASS; vproc11 read 706250 / 731250 / 756250 / 781250 at
  big 793 / 910 / 1014 / 1131 MHz, 706250 while little swept; Vsram11
  900000 (tracking floor).
- First stress run (00:38) lost its output when the network changed; the
  boot ran on to a clean poweroff at 01:05 with no kernel faults. Rerun
  detached to /var/tmp/c3a-stress.log (result below when read).
- Idle: next boot up 3 h, big at 793 MHz / 0.70625 V for 99.96 % of the
  time (time_in_state 1092044 of 1092439 x 10 ms), no faults.

### C3b: little + CCI Vproc follows the table (pre-flash check, user present)

- Change: DTS only. vproc12 constraints 800000-800000 -> 600000-800000.
  Little 793-1417 MHz at 0.600-0.800 V and CCI 273-689 MHz at 0.600-0.800
  V (stock's values on this unit; little/CCI never above the base
  table); the rail runs at the higher of the little and CCI requests.
  Vsram12 stays at its 0.900 V floor. vproc11 as C3a.
- Last downward step: nothing can exceed 0.800 V. Lowest = stock's hard
  floor (0.600 V, MIN_VPROC_VOLT and EEM VMIN_VAL).
- Escapes: power-key reset, watchdog (observed). Rollback: c3a-boot.img.
- Test: steps (vproc12 = max(little, CCI) table value at each step),
  stress 300 (logged on the device), 10 s deep sleep + steps, idle at
  schedutil. Fail: any hang or reset, any FAIL line.

### C3b result: PASS (c3b-boot.img 7d4bb8e6…, 2942b3c)

- C3a stress rerun (detached, /var/tmp/c3a-stress.log): 300 s, no md5
  mismatch, vproc11 781250 throughout, 49.1 -> 52.7 °C. C3a PASS stands.
- C3b boot: vproc12 600000 [600000-800000], vproc11 as C3a.
- steps: 11/11 PASS; vproc12 600000 ... 800000 with little 793 ... 1417
  MHz; during the big sweep vproc12 follows the paired CCI OPP (637500 at
  CCI 338 MHz ... 706250 at 481 MHz) = max(little, CCI). Vsram 900000.
- stress 120 at the top OPPs: no mismatch, vproc11 781250, vproc12 800000.
- stress 120 at the bottom OPPs (new `stress SECS min`: both policies
  held at 793 MHz): no mismatch at vproc12 600000 (little 793 MHz + CCI
  273 MHz, stock's 0.600 V floor) and vproc11 706250.
- Test scope trimmed from here (user): sleep once at the end of C4,
  short stress on downward steps, bottom-OPP stress added.

### C4: full tables (pre-flash check, user present)

- Change: DTS only. All 16 OPPs per table (docs/cpufreq.md "Our table"):
  little 793-1989 MHz at 0.600-1.000 V, big 793-2106 MHz at 0.70625-1.050
  V, CCI 273-1196 MHz at 0.600-1.000 V. Constraints vproc11
  706250-1050000, vproc12 600000-1000000. Vsram follows (tracking): up
  to 1.100 V for little/CCI and the 1.11875 V ceiling for big top OPPs.
- First voltage rise above LK's 0.800 V. Highest = big 2106 MHz at
  1.050 V (stock's base table and EEM ceiling for big; stock ran 1.025 V
  warm on this unit).
- Thermal: mt8183.dtsi cpu-thermal passive trips 68/80 °C throttle both
  clusters now that cpufreq exists; critical 115 °C powers off.
- Escapes: power-key reset, watchdog (observed). Rollback: c3b-boot.img.
- Test: steps (32 OPPs, each: PLL, Vproc per table, Vsram per tracking,
  CCI pairing); stress 300 at max with temperature (throttling at the
  passive trips is expected, not a fail; check_volts follows the actual
  OPP); one 10 s deep sleep, then steps again. Fail: any hang or reset,
  any FAIL line, a critical trip.

### C4 result: PASS (c4-boot.img ebb342fc…, 899ccb2)

- Boot: all 16 OPPs per policy and CCI listed; Vsram = Vproc + 100 mV
  (vproc11 868750 -> vsram 968750).
- steps: 32/32 PASS, exact readback at every OPP, up to little 1989 MHz
  / vproc12 1.000 V / CCI 1196 MHz and big 2106 MHz / vproc11 1.050 V.
- stress 300 at max (performance): 71 -> 80 °C in 75 s, then the
  cpu-thermal passive trips (step_wise, 100 ms) throttle both clusters
  one or two OPPs (little 1846-1989, big 1924-2106 MHz, CCI 1092-1196),
  peak 82.4 °C, no critical trip. md5 mismatches 0 (runs 2995-3009 /
  4367-4378). Two more throttled runs (120 s each): md5 0.
- Voltage readings during throttled stress: the sampling check reported
  one-OPP mismatches both ways (34 lines), then "LOW" in 12/107 and
  8/76 samples with a before/after read. Timed: every reading under full
  load takes 908-1191 ms (LOW ones 953-1188 ms), about ten throttle
  intervals, so OPP and voltage reads cannot be paired at all; the
  method is invalid under load, and the check is removed from stress.
  Evidence for correct ordering: the static sweep, the driver order
  (Vproc up before a rate rise, down after a drop), md5 0 throughout.
  A tight check would need a kernel-side sampler or tracing (CONFIG_FTRACE
  is off).
- 10 s deep sleep: wake up by PCM_TIMER, panel off/on, Wi-Fi back; 32/32
  steps PASS after resume.

### Benchmark: LK speeds vs full tables (c4, md5 of 512 MiB, MB/s)

- Caps little 1131 / big 1248 MHz (nearest OPPs to LK's 1100 / 1200):
  CPU0 110, CPU4 173, all 8 869 total.
- Full tables: CPU0 195 (x1.77), CPU4 291 (x1.68), all 8 1527 (x1.76),
  i.e. in line with the clock ratios (1989/1131, 2106/1248).

## 2026-10-30 — CPU thermal sensor dead after deep sleep (pre-flash TH1)

- Found during the benchmark: cpu-thermal temp returns -ENODATA ("No
  data available") after any deep sleep, until reboot. Direct test:
  fresh boot 41.9 °C; one 10 s deep sleep (disp1.sh); then -ENODATA on
  every read. With the zone unreadable no passive or critical trip can
  fire. Present since deep sleep works (DS5+, 2026-10-27); it matters
  now that full-speed stress reaches 80 °C in ~75 s. Mitigation until
  fixed: scaling_max_freq capped to the C1 OPPs (1417 / 1131 MHz).
- Mainline auxadc_thermal.c sets up the controller only in probe (no PM
  ops). Unbind + bind of 1100b000.thermal-sensor after a sleep restores
  the readings (39.9 °C) and both cpufreq cooling links.
- Stock tscpu_thermal_suspend/resume (thermal/common/thermal_zones/
  mtk_ts_cpu.c:1524-1675): suspend pauses periodic sensing and turns the
  TS buffer off; resume resets the controller (tscpu_reset_thermal,
  INFRA_GLOBALCON_RST_0), turns the buffer on, waits 200 us, reads all
  sensors once, re-initialises all banks, releases periodic sensing and
  re-arms the HW protection.
- Change TH1: kernel/delta/drivers/thermal/mediatek/auxadc_thermal.c:
  probe's hardware steps (buffer on, all banks) moved to
  mtk_thermal_hw_init(), also run from a new resume callback after
  device_reset_optional() (the DTS reset, infracfg THERM_SW_RST). No
  suspend callback (sleep current already = stock). Built in, no new
  config. Tables, constraints unchanged (c4).
- Risk flags: none of the listed ones. Escapes: power-key reset,
  watchdog (observed). Rollback: c4-boot.img.
- Test: boot temp readable; 10 s deep sleep (disp1.sh); temp readable
  after resume and within a few °C of before; then 60 s full-speed
  stress shows the reading rising and the passive trip throttling.
  Fail: -ENODATA after resume, any hang or reset.

### TH1 result: PASS (th1-boot.img 342feae2…, #41, cf0a972)

- Boot 38.5 °C; 10 s deep sleep (disp1.sh, wake up by PCM_TIMER); after
  resume 38.2 / 37.7 / 37.7 °C, no -ENODATA.
- Then 90 s full-speed stress: 73.7 -> 79.7 °C, plateau just under the
  80 °C passive trip, 51.0 °C after; md5 0. time_in_state (10 ms
  units) for the run: little 1924 MHz 1604, 1846 MHz 165; big 1989 MHz
  1594: the cpu-thermal trips throttle after a sleep. The C1 frequency
  cap used as mitigation is gone with the reboot.

## 2026-10-30 — CPU idle: stock inventory; I1a core power-down only (pre-flash)

- Stock kernel side (MT6771, mcdi_v1 + mtk_mcdi_governor.c +
  cpuidle-mt67xx_acao_v3.c): states WFI and "mcdi"; entry = PSCI
  CPU_SUSPEND 0x00010001 (core off) or 0x01010001 (cluster off) via
  arm_cpuidle_suspend. No SIP calls (MTK_SIP_KERNEL_MCDI_ARGS is
  defined but unused). Only SSPM mailbox 3 writes: AVAIL_CPU_MASK = online
  CPUs (init, every hotplug), CPU_ISOLATION_MASK 0, PAUSE_ACTION/ACK
  around hotplug, CLUSTER_n_CAN_POWER_OFF before a cluster-off,
  BUCK_POWER_OFF_MASK. MCDI SRAM 0x0011b000 (0x800) cleared from +8 at
  boot (debug/profiling area).
- Vendor ATF (tee1 v1.3, atf.dis): has its own core/cluster power control
  (plat/mediatek/mt6771/drivers/spmc/mtspmc.c, "spmc: power off core"),
  writes mailbox 3 slot 5 and slot 16 itself (0x10480014, 0x10480040)
  and SSPM cfgreg 0x104400d8 / 0x10440204.
- Live, mainline th1 (tools/cosmo-pwr/cosmo_sspm_peek.c, now with mailbox
  3): ACTION_STAT 2 (WAIT_EVENT), AVAIL_CPU_MASK 0, counters 0, slot 5
  0x001013c8, slot 16 0x1: the SSPM MCDI controller runs and waits.
  tools/cosmo-pwr/cosmo_mcdi.c write=1 (stock init values, avail 0xff,
  iso 0): accepted, state unchanged (WAIT_EVENT) after 1 s. Broadcast
  clockevent present (mtk-clkevt) for local-timer-stop states.

### I1a: cpuidle on, core power-down only, mailbox untouched (pre-flash check)

- Change: cmdline drops `cpuidle.off=1`; DTS: every CPU gets one idle
  state COSMO_CPU_OFF_{LL,L} (PSCI 0x00010001 = stock MCDI_CPU,
  local-timer-stop, exit 300 us, residency 4500 us little / 1500 us big =
  cpuidle-mt67xx_acao_v3.c). No cluster state. SSPM mailbox left at its
  boot values (one variable: does core-off need the MCDI controller?).
  Thermal/cpufreq as th1. No new config (ARM_PSCI_CPUIDLE=y already).
- Risk: a core that never wakes -> RCU stall -> hang -> watchdog reset.
  Escapes: power-key reset, watchdog (observed). Rollback: th1-boot.img.
- Test: state1 usage counts rise on all 8 CPUs, no RCU stall or
  "failed to come online" for 10 min idle; c1-test.sh steps PASS;
  stress 120 md5 0; CPU7..1 off/on (cosmo-cpu-hotplug errors 0);
  10 s deep sleep, temp readable after; then steps PASS. Fail: any hang
  or reset, RCU stall, CPU missing.

### I1a result: FAIL (i1a-boot.img 409c6b0d…, 2cbb91b) — hang at boot, no watchdog reset

- Boot stopped at the framebuffer cursor; nothing further on screen. No
  journal for that boot (journalctl --list-boots: th1 boot, then the
  recovery boot), so it never reached the root system; pstore empty (no
  panic). The board did NOT reset by itself; a power-key hold (10-15 s)
  reset it. Flashed back th1.
- Watchdog: until userspace opens /dev/watchdog the kernel feeds a
  running watchdog itself (watchdog core, handle_boot_enabled). A partial
  hang (some CPU still running kernel code) keeps it fed, so the
  watchdog escape only covers a dead kernel or a stuck init, not this
  case. Candidate: watchdog.open_timeout= (reset-path change, needs an
  explicit yes).
- expdb: the saved ATF logs end after the boot-time "spmc: power on core"
  lines (as in the DS work, ATF logs nothing inside CPU_SUSPEND); no
  help locating the hang.

### I1b: idle state present but off at boot, enabled per CPU at runtime (pre-flash)

- Change vs I1a: kernel/delta/drivers/cpuidle/dt_idle_states.c sets
  CPUIDLE_FLAG_OFF for DT states with `cosmo,boot-disabled` (cpuidle
  registers that as "disabled by user"; writing 0 to
  cpuN/cpuidle/stateM/disable enables it). Both COSMO_CPU_OFF states get
  the property. Boot therefore idles as th1 (WFI only).
- Test, one CPU at a time (pass/fail first): boot as th1; enable state1
  on cpu7 only; PASS if cpu7's state1 usage rises within 60 s and the
  system stays responsive (shell, cpu7 runs a taskset job) for 2 min.
  FAIL: usage stays 0 with cpu7 unresponsive, RCU stall, hang. Then
  cpu4-6, then cpu1-3, then cpu0, each the same way.
- Escapes: power-key reset (observed today). Watchdog does not cover a
  partial hang (above). Rollback: th1-boot.img.

### I1b/I1c results (i1b-boot.img 3bbb1c22…, #42, 8bc625e)

- Watchdog gap (I1a): user decision 2026-10-30, no watchdog change; the
  PMIC long press (8-15 s, hardware reset) is the escape. The 3 s
  power-off goes through Linux (key event -> systemd) and does not work
  when userspace is frozen. The keyboard and console kept working during
  the partial hang (interrupts on the running CPUs).
- I1b boot: psci_idle + menu; state1 present on all CPUs, disabled
  (default_status disabled); residency 4500 / 1500 us. Name shows as
  "cosmo-cpu-off-l" on CPU0-3 too (16-char name cut to 15).
- I1b, cpu7 state1 enabled, SSPM mailbox at boot values (AVAIL_CPU_MASK
  0): FAIL. cpu7's WFI count froze at 5633 and state1 usage stayed 0
  (counted on exit): cpu7 powered down on its first entry and never woke.
  Ping answered, SSH hung (work needing all CPUs blocked); long-press
  reset.
- I1c (tools/cpufreq-tests/i1c.sh, i1c-rest.sh), same image: first
  tools/cosmo-pwr/cosmo_mcdi.ko write=1 (stock init: AVAIL_CPU_MASK =
  online 0xff, CPU_ISOLATION_MASK 0; controller stays WAIT_EVENT), then
  state1 on cpu7: usage 35 after 5 s, 153 after 40 s, 39.4 s of 40 s in
  core-off; a job pinned to cpu7 runs. Then cpu6..cpu0 one at a time,
  20 s each: usage 0 -> 73-1876, 17.0-19.9 s of 20 s in core-off, a
  pinned job runs on each, then on all 8. PASS: core power-down needs
  stock's MCDI AVAIL_CPU_MASK (the SSPM powers the core back on).
- With all 8 enabled: c1-test.sh steps 32/32 PASS. stress 120 started
  detached (/var/tmp/i1-stress.log), unattended idle soak while the user
  is out (device awake, no sleep).
- Next: built-in MCDI mailbox init as stock (avail mask at boot and on
  hotplug with PAUSE handshake, isolation 0) so idle can be on from boot;
  then hotplug and deep sleep with idle on; awake current A/B.
- Unattended soak (same boot, 17:20 -> 18:06, device awake in a pocket,
  all 8 CPUs with core-off): no reset, no RCU stall or lockup; stress
  120 md5 0. Share of idle time in core-off: CPU0 61 % (1592 s vs 1016 s
  WFI), CPU1-3 87-90 %, CPU4-7 93-98 %. No suspend in that boot.

### I2: stock MCDI init built in, core-off on from boot (pre-flash check)

- Stock hotplug path (mcdi_v1/mtk_mcdi.c:929-975): mcdi_pause(true) at
  CPU_UP_PREPARE / CPU_DOWN_PREPARE = governor uses WFI only + wake all
  CPUs and wait until they are powered on (mcdi_wakeup_all_cpu);
  after CPU_ONLINE / CPU_DEAD / failure: mcdi_avail_cpu_cluster_update()
  + mcdi_pause(false). The SSPM PAUSE handshake (mcdi_task_pause) is only
  used for SODI/DPIDLE (mtk_mcdi_governor.c:488), not for hotplug.
- Change: drivers/soc/mediatek/cosmo-cpu-hotplug.c: arch_initcall (all
  CPUs online, before cpuidle-psci at device_initcall) writes
  CPU_ISOLATION_MASK 0 and AVAIL_CPU_MASK = online mask; around hotplug
  a CPU latency QoS request of 0 + wake_up_all_idle_cpus() (= stock's
  pause), then the new online mask (BP prepare state: pause before up,
  mask + resume after dead; AP online state: mask + resume when up,
  pause before down). Counter /sys/module/cosmo_cpu_hotplug/parameters/
  mcdi_mask_writes. DTS: cosmo,boot-disabled removed (core-off on from
  boot, as stock). dt_idle_states.c keeps the property support.
- Risk: as I1a if the init is missed (boot hang, long-press reset).
  Escapes: PMIC long press (observed twice today). Rollback: th1-boot.img
  (or i1b-boot.img: idle off at boot).
- Test: boot reaches the desktop; "MCDI avail mask 0xff, isolation 0";
  state1 usage rising on all 8 CPUs; c1-test.sh steps PASS; CPU7..1
  off then on (cosmo-cpu-hotplug errors 0, online 0-7, mask writes +14,
  mailbox avail 0xff after); one 10 s deep sleep (disp1.sh), then
  state1 usage still rising, temp readable, steps PASS. Fail: hang,
  missing CPU, RCU stall.

### I2 result: PASS (i2-boot.img 706469ac…, #43, c6f8188)

- Boot: "cosmo-cpu-hotplug: MCDI avail mask 0xff, isolation 0" at
  0.054 s; core-off usage rising on all 8 CPUs from boot (after 4 min:
  CPU0 21710, CPU1-3 2965-3454, CPU4-7 358-764).
- steps 32/32 PASS with idle on.
- Hotplug CPU7..1 off: online 0, mailbox avail 0x1; back on: online
  0-7, avail 0xff (pwr_stat 0x6c); mask writes 1 -> 15 (+14), POWER_DOWN_
  CORE calls 7, errors 0; all CPUs enter and leave core-off afterwards.
- 10 s deep sleep (disp1.sh): wake up by PCM_TIMER, panel on, online 0-7;
  core-off still cycling (cpu7: 26 exits in 5 s, 4.9 s of 5 s in
  core-off, pinned job runs), temp 35.5 °C, steps PASS.
- Open: awake idle current A/B (cpuidle on vs off, USB unplugged);
  cluster power-down (stock MCDI_CLUSTER 0x01010001 + CLUSTER_n_CAN_
  POWER_OFF mailbox write before entry).

## 2026-10-30 — I2: awake idle current, core-off on vs off

- Image i2-boot.img (unchanged). Script tools/cpufreq-tests/idle-ab.sh
  (root): waits for USB unplug, backlight 0, Wi-Fi off, 60 s settle,
  then A/B/A 180 s segments: A = core-off on, B = state1 disabled on all
  8 CPUs. Current = battery charge_counter over RTC time (DS7 method),
  plus the mean of current_now every 5 s. Restores everything at the end.
- Fixed in advance: valid if A1/A2 within 5 mA and CAR vs current_now
  within 10 %; material if B - A >= 5 mA.
- Run 1 (invalid as a core-off test): fb0 blank read 4 but the panel
  and backlight were lit (brightness 766). A/B/A CAR 520/529/524 mA.
  fb0 blank does not turn the backlight off on this image.
- Run 2, backlight 0 (panel and DSV bias still on), battery 4.13 V,
  20 °C: A1 193 mA (current_now 216), B1 199 (210), A2 191 (212).
  A drift 2 mA: valid. CAR vs current_now 11 %: just outside the
  10 % limit. CAR says core-off saves ~7 mA, current_now says ~0
  (slightly the other way).
- Result: not material. Awake idle with core-off on is ~192 mA with
  the panel powered and the backlight off; most of it is outside the
  CPU cores. Core-off stays on (stock does it; no cost seen).
- Next: cluster power-down research (ATF handling of mailbox 3
  CLUSTER_n_CAN_POWER_OFF / ATF_ACTION_DONE) before any code.

## 2026-10-29 — GPIO177/178 and idle pin levels vs stock (entry written 2026-10-30)

- GPIO177 is set by the stock Type-C init (fusb300_init, fs_initcall,
  usb_typec.c:172-183, 622-625). GPIO178 is held high by stock
  test_right_usb every 5 s (live stock dmesg, CCXstate 0x0; the source
  copy has that timer commented out, configfs.c:1800).
- Live test, GPIO177 high: awake A/B/A 95.5/95.6/95.9 mA (charger
  reported online throughout): no effect. The pin reads back high
  (mode field = GPIO).
- Full 180-pin readback, stock vs this kernel: only 101/102 (camera
  resets: ours high, stock low), 111 (extamp2: ours floating input,
  stock output low) and 177 (ours low, stock high) are worth matching.
  159 belongs to the panel and stays as it is.

## 2026-10-30 — G1: idle pin levels as stock (pre-flash check)

- Change: DTS gpio-hogs 101 low, 102 low, 111 low, 177 high. Nothing
  else claims these pins (178 stays with the keyboard-backlight driver).
  DTS only; modules unchanged.
- Image g1-boot.img 61cafc3a… (= i2 + hogs). Escapes: PMIC long press
  (observed many times); rollback i2-boot.img.
- Test: boot reaches Debian; /sys/kernel/debug/gpio (or gpioinfo) lists
  the four hogs with the stated levels; pins 101/102/111/177 read back
  as stock; core-off idle usage still rising; keyboard, Wi-Fi, display
  as i2. Fail: no boot, a hog missing or a wrong level.

### G1 result: PASS (g1-boot.img 61cafc3a…, f7f5853)

- Boot to Debian; Wi-Fi up, display on, core-off usage rising.
- /sys/kernel/debug/gpio: gpio-101 cam-rst0-idle out lo, gpio-102
  cam-rst1-idle out lo, gpio-111 extamp2-idle out lo, gpio-177
  typec-177-idle out hi (= stock).
- Error-level journal identical to the previous (i2) boot.

## 2026-10-30 — GPU G2: panfrost on the lowest stock OPPs (pre-flash check)

- Stock inventory (vendor mt6771 mtk_gpufreq_core.c/.h): the segment
  comes from efuse 0x11f10050. This unit reads 0x2200000c (bin 0x02,
  turbo bit 3) = segment 4, the same table as segment 1: 16 OPPs,
  300 MHz / 0.625 V to 900 MHz / 0.900 V, VSRAM_GPU 0.850-1.000 V,
  VSRAM = max(VGPU + 100 mV, 0.850 V). The mainline mt8183 table equals
  stock segment 2 (800 MHz max) and matches segment 4 at every shared
  frequency. Stock power-on order: VSRAM_GPU, VGPU, then MFG_ASYNC,
  MFG, CORE0..2; off in reverse. Stock parks the GPU on 26 MHz while the
  PLL changes (mainline: mfg mux notifier, same) and also limits EMI GPU
  outstanding requests during the change (not in mainline; noted).
- Change (DTS only, modules unchanged): MFG_ASYNC and its sub-domains
  enabled; vgpu 0.625-0.900 V and vsram_gpu 0.850-1.000 V, coupled with
  100 mV spread (mtk-regulator-coupler); &gpu okay, mali-supply = vgpu,
  OPPs 300/320/340/380/420 MHz only (VGPU at most 0.6625 V).
- Image g2-boot.img 4d6e96b2… (= g1 + the above). Escapes: PMIC long
  press (observed many times); rollback g1-boot.img.
- Pass: boot to Debian; clk-mt8183-mfg probes (no -110); panfrost
  probes and reports the Mali-G72; vgpu/vsram_gpu stay within the new
  limits, with vsram = max(vgpu + 100 mV, 0.850 V) at each GPU OPP
  (tolerance: one regulator step); MFG domains off when the GPU is idle
  (pm_genpd_summary); display, Wi-Fi and keyboard as g1; deep sleep
  still about 85 mA and wakes. Fail: no boot, display fault, GPU fault
  or oops in dmesg, a rail outside its limits, sleep current clearly
  above g1 or no wake.

### G2 result: PASS for boot and sleep (g2-boot.img 4d6e96b2…, f4bf3ba)

- Boot to Debian; the clk-mt8183-mfg -110 is gone, no other new error
  lines. `panfrost 13040000.gpu: mali-g72 id 0x6221 major 0x0 minor 0x3`,
  shader_present 0x7 (MP3), l2_present 0x1; devfreq lists the five OPPs.
- Idle: mfg, mfg_core0/1, mfg_2d off; mfg_async stays on (13000000.syscon
  active: panfrost keeps the BG3D clock prepared). vgpu 0.6625 V and
  vsram_gpu 0.850 V stay enabled: mainline panfrost on mt8183b only drops
  clock and regulator in system suspend (no GPU_PM_RT). Stock switches
  the GPU bucks off whenever the GPU is idle; awake idle cost not
  measured yet.
- Sleep, tools/sleep-tests/gpu1.sh 300 (USB unplugged, Wi-Fi off, fb0
  blanked, keep_wdt 0): wake up by PCM_TIMER, dt 300 s, CAR -7063 uAh =
  **84.8 mA** average (g1/DS7: 85 mA). Wake OK.
- Open: VSRAM tracking at the other OPPs (only 420 MHz seen; needs GPU
  load, next with Mesa).

## 2026-10-30 — GPU G2b: Mesa on glass, CMA for scanout

- Mesa 25.0.7 (trixie: kmscube, glmark2-es2-drm, mesa-utils installed on
  the device for the test): EGL/GBM up, "OpenGL ES 3.1 Mesa 25.0.7",
  renderer "Mali-G72 (Panfrost)". Since G2 panfrost is card1 and
  mediatek-drm card2.
- kmscube -D /dev/dri/card2 failed: DRM_IOCTL_MODE_CREATE_DUMB -ENOMEM,
  `cma: alloc failed, req-size: 2333 pages`, 32 MB CMA with 2808 pages
  free in three pieces, then a segfault in kmscube. Scanout buffers
  come from CMA because the display runs without the M4U.
- Change: boot cmdline cma=256M (bin/build-boot-img.sh). Kernel and DTS
  as g2. Image g2b-boot.img 475cb181…; escapes: PMIC long press,
  rollback g2/g1.
- Pass: boot; CmaTotal 262144 kB; kmscube on card2 spins on glass for
  20 s with no GPU fault in dmesg; GPU devfreq moves between OPPs with
  vsram = max(vgpu + 100 mV, 0.850 V). Fail: no boot, kmscube error, GPU
  fault, rail outside its limits.

### G2b result so far (g2b-boot.img 475cb181…, eeebd37)

- Boot OK; CmaTotal 262144 kB. kmscube -D /dev/dri/card2 ran 20 s with
  no error and a clean dmesg, but on glass the user saw only a brief
  flash, not a steady cube: open.
- Flip check, modetest -M mediatek -s 34@66:1080x2160 -v (libdrm-tests).
  Over SSH modetest exits at once on stdin EOF (pselect on fd 0); with
  stdin held open (`sleep 13 |`) it ran. On glass: flashing colour test
  pattern (modetest -v flips between the SMPTE pattern and a plain fill
  every frame, by design), so page flips complete. The user cut power
  as a precaution (looked like the Gemini burn flicker); no burn, clean
  shutdown and reboot. OVL0 IRQ ~60/s during the test.
- Rule for later display tests: say what the screen will show before
  the run; no flashing patterns.
- glmark2-es2-drm --winsys-options=drm-device=/dev/dri/card2 (stdin
  held open, 180 s timeout): runs on glass in portrait (native panel
  orientation), user: "a few stutters here and there, but it's working
  better than expected". 17 scenes done before the timeout cut the
  [buffer] scene (exit 124, timeout, not a hang): build 494 fps,
  texture 410-429, shading 188-389, bump 219-322, effect2d 101 / 36,
  pulsar 307, desktop blur 46, shadow 175 (unsynced, above 60 Hz).
  No panfrost fault or CMA error in dmesg.
- DVFS: devfreq 300 <-> 420 MHz, 27 transitions, mostly 420 under load.
  vgpu 0.625 V at 300, 0.6625 V at 420; vsram_gpu 0.850 V throughout
  (= max(vgpu + 100 mV, 0.850 V) for every G2 OPP). Thermal zones 39 C
  right after the run. G2b PASS for DVFS and rails at these OPPs.

## 2026-10-30 — GPU G3: full stock segment-4 OPP table (pre-flash check)

- Change: cosmo_gpu_opp = all 16 stock segment-4 OPPs, 300 MHz /
  0.625 V to 900 MHz / 0.900 V (values from mtk_gpufreq_core.h SEG4,
  checked one by one). Rails, domains and cmdline as g2b.
- Image g3-boot.img 1a5b2706…; escapes: PMIC long press, rollback g2b.
- No GPU cooling device yet: the test is a short glmark2 run with the
  temperatures sampled; abort above 70 C on any zone.
- Pass: boot; devfreq lists 16 OPPs; under glmark2 the GPU reaches the
  upper OPPs, mfg_bg3d rate = OPP, and at each sampled OPP vgpu = the
  stock value and vsram_gpu = max(vgpu + 100 mV, 0.850 V) (900 MHz:
  0.900 / 1.000 V); no panfrost fault in dmesg; no flicker on glass.
  Fail: no boot, GPU fault or reset, a rail off the stock value, over
  70 C, any display fault.

### G3 result: PASS (g3-boot.img 1a5b2706…, 0281093)

- Boot OK; devfreq lists 16 OPPs. glmark2 (200 s timeout, cut inside
  the last [buffer] scene again): 1 s samples, 142 of 178 at 900 MHz
  with vgpu 0.900 V, vsram_gpu 1.000 V, mfg_bg3d 899999268 Hz; 300 MHz
  samples 0.625 / 0.850 V, 320 MHz 0.63125 / 0.850 V. The few mixed
  samples (e.g. cur_freq 900 MHz with vgpu 0.725 V and bg3d 620 MHz)
  are reads straddling a transition (devfreq, regulators and clock are
  read one after another); each matches one OPP's clock and voltage.
- simple_ondemand mostly jumps between 300 and 900 MHz (98 transitions).
- Max thermal zone 52.2 C. No panfrost fault, CMA or regulator error.
- Scores about double G2b: build 903 fps, texture 656-671, shading
  380-659, bump 401-647, effect2d 206 / 74, pulsar 594, desktop blur 97,
  shadow 336, buffer 144-146.
- Open: GPU cooling device (stock thermal policy has no GPU trip in
  thermal.conf; check before long GPU loads), awake idle cost of the GPU
  rails staying on.

## 2026-10-30 late — Desktop D0: Plasma Wayland on panfrost (no flash)

- Test install on the device (as Mesa; not in gemini-debian yet): the
  gemini-debian desktop.list core (plasma-desktop, plasma-workspace,
  kwin-wayland, ...), no display manager. Gemini skel kwinrc and
  kwinoutputconfig.json copied unchanged (DSI-1, scale 2, Rotated90:
  same panel size and fbcon=rotate:3 as the Gemini).
- Session by hand: systemd-run PAMName=login on tty7 (tty2 hung: chvt 2
  started autovt@tty2, which owned the tty), dbus-run-session
  startplasma-wayland. KWin 6.3.6 supportInformation: DRM backend,
  atomic modesetting, compositing OpenGL, "Mali-G72 (Panfrost)",
  Mesa 25.0.7. kscreen: DSI-1 1080x540 logical (landscape, scale 2).
- Journal: repeated `mtk_gem_prime_import_sg_table: sg_table is not
  contiguous` (KWin offering a panfrost buffer to mediatek-drm for
  direct scanout; no M4U, so only CMA buffers import). Open.
- Frame pacing, weston-presentation-shm -f, 12 s, 712 frames: 600 at
  1 vblank, 56 at 2 vblanks, 56 at ~0 (always as "0 then 33 ms": two
  client frames reported in one flip, then a gap = a repeated frame,
  ~4-5 per second; matches the "stutters" seen in glmark2). Commit to
  presentation latency ramps 42 -> 9 ms between glitches.
- Two display findings (tools/display/vblank-period.py, drmWaitVBlank
  on card2, 600 waits):
  1. Real refresh 60.051 Hz (16652.5 us), the mode says 60.000 Hz
     (clock 160439 kHz, 1216 x 2199 = 16666.6 us).
  2. The vblank sequence advances by 2 per frame (599 of 599 steps):
     OVL_2L0 (0x14009000) INTEN = 0x201e, LK's value (mainline only
     writes 0x2 or 0). Every OVL/RDMA in the path has mtk_crtc_ddp_irq
     registered (mtk_crtc.c, register_vblank_cb per comp), so OVL_2L0's
     frame-done interrupt runs the vblank handler too, 60 us after
     OVL0's. RDMA0 INTEN 0xa6 (its IRQ count is 0).
- Live test (devmem write, no flash): OVL_2L0 INTEN 0x201e -> 0. Stray
  IRQ stopped, vblank sequence steps 1, drmWaitVBlank still OK
  (60.049 Hz) via OVL0. But KWin then froze (weston client got no more
  presentation events); OVL0 INTEN read 0 and its IRQ count stopped, so
  KWin was not waiting on a vblank: cause not known. Writing 0x201e back
  gave an OVL_2L0 interrupt storm (1.48 M in 3 s; a status bit latched
  while masked does not clear), SSH over USB and Wi-Fi lost; ~1 min
  later the board reset (watchdog escape worked) and booted g3 normally.
- Not done: the kernel fix (disable vblank on comps 1..n in
  mtk_crtc_ddp_hw_init) is written but not built or committed until
  the KWin freeze with OVL_2L0 masked is understood. Next: with the
  user present, mask OVL_2L0 and clear its INTSTA first, collect KMS
  debug and KWin logs during the freeze.

## 2026-10-31 — Refresh mismatch traced; not the stutter

- Pushed f2d25e6..3fb3878. The OVL_2L0 patch is held: CMDQ is in use
  (GCE IRQ +210 in 5 s of kmscube, about one per flip), so page-flip
  events come from the GCE callback (ddp_cmdq_cb), not the vblank IRQ;
  the stray OVL_2L0 vblank only double-counts.
- Stock LCM (aeon_nt36672_fhd_dsi_vdo_x600_xinli): BURST_VDO_MODE,
  PLL_CLOCK 550 (fixed), same porches, ssc_disable 1; stock ddp_dsi
  bytes hfp*3-12, (hbp+hsa)*3-10.
- Mainline live (read-only): MODE_CTRL 3 (burst), PS_WC 3240, HSA 38,
  HBP 71, HFP 108 (mtk_dsi_config_vdo_timing_per_line_lp subtracts the
  estimated LP cycles from HFP/HBP), MIPITX PLL_CON0 0x9418f847 =
  962.63 Mbps (exact for clock 160439 kHz). 60.051 Hz = a 3645-byte line
  vs htotal*3 = 3648: the LP estimate is about one byte cycle too large.
- Live DSI writes, user watching, one OK each: HFP 108 -> 111: 59.983 Hz;
  -> 110 (kmscube spinning): 59.983 Hz, no visible fault. HFP moves in
  4-byte steps, so 60.000 is not reachable by HFP alone (108 = 60.051,
  109-112 = 59.983). Restored 108.
- Plasma + weston-presentation-shm at HFP 110 (59.983 Hz): 78 of 714
  frames "0 then 33 ms", c2p ramps down 36 -> 10 ms as before. Same as
  at 60.051 Hz: the refresh mismatch is not the stutter cause.
- Compositor flips while weston-presentation-shm animates under Plasma
  (HFP 108): 601 GCE completions and 601 OVL0 vblanks in 10 s = one
  flip per refresh, no dropped frames; client 836 frames in 14 s. The
  "0 then 33 ms" pairs are flip events stamped with the previous
  vblank's time (GCE done before that frame's vblank IRQ is handled),
  not repeated frames. Cosmetic for smoothness; may still skew KWin's
  scheduling (OVL_2L0 patch remains a candidate, later).
- User on glass (keyboard only, touch not brought up yet): Plasma
  "looks pretty smooth". Desktop step 5 PASS on the user's judgement.
- Next: touch bring-up (checklist P3: cap_touch@62 Novatek or
  solomon_touch@53; i2c0 not enabled yet), stock first.

## 2026-10-31 — Touch T1: NT36672 touch on i2c0 (pre-flash check)

Stock inventory (no flash):
- Stock driver drivers/input/touchscreen/mediatek/NT36xxx (stock44):
  INT only (NVT_GPIO_AS_INT, request_irq IRQF_TRIGGER_RISING,
  nt36xxx.h:30); reset is over I2C (0x00 0x69 to 0x62,
  nvt_bootloader_reset, nt36xxx.c:589), never a GPIO: NVT_GPIO_OUTPUT has
  no caller. No regulator calls. Suspend = disable_irq + 0x50 0x11 deep
  sleep (nt36xxx.c:1722); resume = I2C boot reset after the panel init
  (nt36xxx.c:1793).
- Stock dtbo: fragment@36 i2c0 400 kHz, cap_touch@62; fragment@8
  ctp pins: INT GPIO9 (mode 0, bias-disable), touch reset GPIO156;
  fragment@75 vtouch-supply = VLDO28, used only by other touch drivers
  (FT5X26, GT1x, GT9xx, gslX680), not NT36xxx.
- Stock LCM aeon_nt36672_fhd_dsi_vdo_x600_xinli drives only the panel
  RESX (our GPIO45); nothing in stock drives GPIO156.
- Live on g3 (rd.py, read-only): GPIO82/83 mode 1 = SDA0/SCL0;
  GPIO9 mode 0, input, level 0; GPIO156 mode 0, output, high.
- Mainline novatek-nvt-ts: required reset GPIO, held asserted whenever
  the input device is closed. Delta copy makes it optional
  (devm_gpiod_get_optional; the binding already lists it as optional).
  The driver only reads: 0x78 parameter block at probe, events at 0x00.

Image T1:
- DTS: &i2c0 400 kHz, touchscreen@1 novatek,nt36672a-ts, INT GPIO9
  (pinctrl touch-int-pins), no reset-gpios, no supplies.
  CONFIG_TOUCHSCREEN_NOVATEK_NVT_TS=m.
- t1-boot.img 076ef15148b5f97107da6d95a82d6115c4402bb4c141fdd3933d85121be445ea
  (Image.gz-dtb f2448ec3…). Rootfs: novatek-nvt-ts.ko from this build
  installed, depmod (no other module changed).
- Escapes: PMIC long press (observed), rollback g3-boot.img 1a5b2706….
- Panel risk: none expected (no GPIO, no supply, no command writes to
  the chip); user present anyway, on-glass picture announced first.
- Pass: boot; i2c 0-0001 bound to novatek-nvt-ts and an input device
  with X/Y ranges near the panel size; evtest shows taps and drags;
  no display change at probe or touch; after sleep (Wi-Fi off) ~85 mA
  and touch still works.
  Fail: no boot, any flicker or display change, touch dead after wake.
  "Unsupported touchscreen parameters" = not a fail of the image, the
  dump is the result (next step adjusts the chip data).

### T1 result (on glass)

- Probe OK: novatek-nvt-ts 0-0001, input2 "nt36672a-ts", MT X 0-1079,
  Y 0-2159 (firmware parameters accepted as nt36672a). No display change.
  Tracking smooth in Plasma, but both axes reversed (left/right and
  up/down swapped).
- Stock does the same flip in its default orientation (RR_Rotate_0:
  1080 - x, 2160 - y, nt36xxx.c:1071).
- T1b: DT adds touchscreen-inverted-x/-y, nothing else.
  t1b-boot.img dd1c8c5155b0d8f6b9580ef61c3efb66436b90139173b1b9b77d39b4f46a54d1
  (Image.gz-dtb 1de6966a…). Pass: taps land under the finger in Plasma.

### T1b result: PASS (t1b-boot.img dd1c8c51…)

- On glass: taps land under the finger; scrolling and pinch zoom work in
  Plasma (KWin maps the panel-native touch to the rotated output with no
  extra config). No display change.
- Sleep (tools/sleep-tests/touch1.sh 300, Wi-Fi off, fb0 blanked, USB
  unbound): exit 0, 301 s, CAR -7165 uAh, avg 85.7 mA (= the 85 mA
  baseline). Panel bias off in sleep as before; woken by PCM timer.
- After wake: touch works without any re-init (IRQ 36 count 2819 -> 3192
  on taps). Stock sends an I2C boot reset (0x69) on resume after the
  panel init; not needed here so far.
- Not done: touch as a wake source, palm/edge handling, deep-sleep
  command (0x50 0x11) before suspend (the panel power-off covers it).

## 2026-10-31 — BF1: no white flash at the display takeover

- Seen on glass: a white flash while the kernel takes the display over
  from LK. LK leaves the backlight on; the DSI host and panel are reset
  for the takeover with it still lit, and a lit panel with no video
  shows white.
- Change: the panel driver turns the backlight off at probe
  (backlight_disable); drm_panel_enable() turns it on again once the new
  picture runs. No panel command, bias, reset or init change.
- Kernel image unchanged (Image.gz-dtb 1de6966a…, = t1b); only
  panel-cosmo-nt36672.ko changes (b023c0f2…), installed + depmod.
  Rollback: the t1b module.
- Pass: LK picture, then black (no white) until the console / greeter,
  normal brightness after; no flicker or colour fault.
  Fail: white flash still there, screen stays dark, any display fault.

### BF1 result: PASS

- Rebooted with the new module (b023c0f2… loaded): LK picture, then
  black instead of the white flash, then the greeter at normal
  brightness. No flicker or colour fault.

## 2026-10-31 — Audio A1: AFE + MT6358 + speaker amps (pre-flash)

- Stock inventory: docs/audio-stock.md. Speaker = MT6358 line-out (LOL)
  into two pulse-mode GPIO amps (GPIO153, GPIO111, mode 3); AFE, clocks
  and AUDIO power domain as mt8183 (registers as stock
  spm_mtcmos_ctrl_audio).
- Before A1 the AFE probe failed (-110, deferred-probe timeout) because
  the AUDIO domain was disabled in our DTS.
- Change: AUDIO domain enabled; new machine driver mt6771-cosmo.c
  (Primary Codec ADDA <-> mt6358, FEs DL1-3/UL1-3/UL_MONO_1, routing and
  amps from DT); two aw8738 nodes (mode 3) replace the GPIO111 hog;
  MT6358 Avdd = vaud28 (already on, regulator_ignore_unused); MTKAIF pins
  136-143 in audio function (as at boot). Config: SND_SOC_MT6771_COSMO,
  SND_SOC_AW8738 (modules only; built-in kernel unchanged).
- Image a1-boot.img
  139550b9d7421cc09baa6cb683c4988d6ed1f8d38fed403eb3cd5953fbafdd0f
  (Image.gz-dtb 6e4a1a14…). Rootfs: this build's modules installed
  (+ snd-soc-aw8738, mt6771-cosmo), depmod.
- Escapes: PMIC long press (observed); rollback t1b-boot.img (dd1c8c51…;
  works with the new modules: same vermagic, no MODVERSIONS, no
  built-in change).
- Pass: boot as t1b; `aplay -l` lists card "cosmo"; a short tone at low
  volume plays from the speaker; GPIO111/153 read low after playback;
  sleep (Wi-Fi off, USB unbound) ~85 mA.
  Fail: no boot or hang at the AFE probe, no card, no sound, an amp pin
  left high after playback, sleep clearly above 85 mA.

### A1 results (2026-10-31)

- Boot PASS; card "cosmo" registered; amp pins low at idle.
- Playback first failed (aplay EIO, "mtk_afe_pcm_pointer hw_ptr err",
  DL1_CUR = 0). /dev/mem readback: AUDIO_TOP_CON0 bit 2 (AFE clock gate)
  stays set while the clock framework counts aud_afe as enabled. Cause:
  mt8183-afe-pcm takes the audiosys syscon regmap that the clock driver
  also uses and puts it in cache-only mode while runtime-suspended; on
  resume it enables its clocks before leaving cache-only, so the gate
  writes are dropped (same for the I2S gates). Fix (delta
  mt8183-afe-pcm.c): leave cache-only before enabling the clocks, gate
  the clocks before entering cache-only. Clearing bit 2 by hand first
  confirmed it (DL1_CUR then advances, aplay completes).
- Unloading and reloading snd-soc-mt8183-afe oopses (the shared regmap
  keeps the unloaded module's volatile_reg callback): panic, watchdog
  reboot, the just-installed module was lost (no sync). Module changes
  for this driver need a reboot, never a reload.
- Line-out only (stock Speaker_Amp_Change register values reproduced,
  amps on): no sound. Headphones (HPL/HPR "Audio Playback", -10 dB):
  the tone is heard, with hiss while a stream is open and a pop at
  stream stop. So the AFE -> MTKAIF -> MT6358 DAC path works.
- Stock vendor config: speaker = headphone buffer path (SPK_PATH_HP,
  docs/audio-stock.md). Mainline "LoudSPK Playback" mode with amps on:
  no sound. Driving GPIO107/108 (headphone_cs/en) away from idle gave
  loud buzzes in some runs and nothing in others with the same settings;
  not reproducible. A laptop USB ground loop also caused buzzing.
- Speaker: FAIL so far. Sleep test not run.
- Device state: modules from 337f7a4 + AFE fix + mt6358 line-out event
  installed; alsa-utils and gpiod installed by apt (add to the
  gemini-debian package list if kept).
- Next: compare against stock live on Gemian (same 4.4 kernel, sound
  works there): record kcontrols, GPIO107/108/111/153 and MT6358
  AUDDEC registers during speaker and headphone playback.

## 2026-10-31 — Audio A2: stock speaker reference on Gemian, speaker PASS

- Stock reference (Gemian 4.4 on this unit, PulseAudio + droid HAL from a
  desktop login). Gemian first boot after flash: Xorg crash loop, a second
  reboot clears it. Gemian never writes /proc/AEON_ENABLE_SPEAKER (the
  userspace amp switch: 1/3 = extamp/extamp2 on, 0 = off), so its speaker
  stays silent until Ext_Speaker_Amp_Switch is set.
- Working stock speaker state (tone heard): Audio_Amp_L/R_Switch on,
  AUDDEC_ANA_CON0 0x3aff (both DACs, HPL/HPR on, HP mux 2 = mainline
  "Audio Playback"), CON1 0x3f03, CON2 0xc033, CON6 0x10 (receiver off),
  CON9 0xf201, ZCD_CON2 0x050a. GPIO153 (extamp) + GPIO111 (extamp2) high,
  GPIO107 (headphone_cs) high, GPIO108 (headphone_en) low. Headphones use
  the same codec state; only the amps differ. The first Gemian stream went
  to the receiver route (Voice_Amp, CON6 0x9b, GPIO108 high): silent.
- Cause of the mainline FAIL: the DT fed the amps from LINEOUT L, and the
  earlier "LoudSPK Playback" try is HP mux 1, not stock's 2.
- Change: DT routing "Amp1 IN" <- "Headphone L Ext Spk Amp", "Amp2 IN" <-
  "Headphone R Ext Spk Amp" (mt6358 outputs fed by the HP muxes).
  DT only; kernel and modules as a1 (13cc228 still installed, unused).
- Image a2-boot.img
  85b06c453a76b9739611599a53b5bcbbbfe36f4ff5b2d06ab66cb9c708a10be8.
  Escapes: PMIC long press (observed); rollback a1-boot.img.
- Pass: DAPM chain DACL -> HPL/HPR Mux -> Ext Spk Amp outputs -> Amp1/2 on,
  GPIO153/111 high, tone heard from the speaker (pw-play over PipeWire).
- Remaining register differences against stock while playing: ZCD_CON2
  0x0912 (-10 dB) vs 0x050a, ZCD_CON1/3/5, AUDDEC_ANA_CON2 bit 15,
  AUDDEC_ANA_CON8 0 vs 0x3b, AUDNCP_CLKDIV_CON4 3 vs 2.
- Open: the amps stay on while the desktop holds a monitor stream on the
  sink; revert 13cc228; hiss/pop; gain; UCM; mic; ACCDET; sleep check.

## 2026-10-31 — Audio A3: line-out experiment reverted

- 3f99a7f reverts 13cc228 (delta mt6358.c removed; upstream codec
  driver again). Module only: Image.gz unchanged (783d24aa…), boot
  image stays a2-boot.img. snd-soc-mt6358.ko 28e29886… installed,
  depmod, sync, reboot.
- Check: card "cosmo" up; speaker tone via pw-play; GPIO153/111 high
  while playing, low within ~8 s of the end (PipeWire suspend-on-idle
  plus DAPM power-down). The amps held on earlier only while a desktop
  client recorded the sink monitor.
- Seen once: suspend with Wi-Fi on never resumed (journal ends at
  "PM: suspend entry (deep)"); the device looked powered off. Wi-Fi-on
  sleep is a known open item.

## 2026-10-31 — USB host role (U1, U2): left port works, right port has no VBUS

- Stock (usb_c/fusb302/usb_typec.c): one SSUSB controller for both USB-C
  ports. GPIO79 routes USB 2 D+/D- to the left (low) or right (high) port;
  force_to_otg() sets GPIO79 high and loads xhci but never enables VBUS
  (tcpc_otg_enable -> mtk_xhci_driver_load(false)). Right-port attach is
  reported to userspace as KEY_F14/F15. Stock sets FUSB301A mode 0x10
  (DRP) at boot; ours is at the reset default 0x04. FUSB301A reads
  status 0x09 / type 0x08 whether or not anything is plugged in.
  USB 3: no U3 mux in stock, U3 MAC never starts here; USB 2 only.
- U1 (e2de403, u1-boot.img 26daf88a…, DT only): SSUSB dr_mode otg,
  usb-role-switch, default peripheral; xhci child enabled with U3 port
  disabled. Boot unchanged (g_ether up). Host by hand: no device seen.
  The MT6771 IPPC ignores FORCE_IDDIG (U2_CTRL_0P reads back 0x2cc), so
  the U2 PHY stayed in device mode; forcing U2PHYDTM1 IDDIG (0x3426 ->
  0x3624) plus an xhci rebind gave a normal RxDetect port, still no
  device. Line state SE0 throughout; keyboards never lit on the right.
- U2 (ef81440, u2-boot.img 8fc4e19e…): role switch also sets the t-phy
  mode; MT6370 OTG boost is the SSUSB vbus-supply (500 mA as stock
  mt6370_enable_otg, chip default voltage); no VBUS during the OTG probe.
  Boot: device role, boost off, g_ether up.
- U2 test (left cable unplugged, charger offline first): host role ->
  boost on, VBUSDIV5 5.07 V, PHY 0x3624 automatically.
  Left port (GPIO79 low): USB keyboard lit and enumerated (hid-generic),
  PASS. Right port (GPIO79 high): no light, SE0, FAIL. The boost does not
  reach the right port; GPIO160 (HDMI power) already high; the stock
  aeon_usb_otg_en pins are commented out. Likely the right port VBUS is
  input only (stock lists a right-port charging state).
- Back to device role at the end (boost off).
- Open: right-port VBUS source. Control test on stock (Gemian): keyboard
  on the right port. Also open: automatic role on the left port (MT6370
  TCPC), FUSB301A detection for the right port.

## 2026-11-02 / 2026-11-03 — right USB-C port U3: host PASS by hand

- U3 (c4989e3, u3-boot.img 35dbaf00…): UART1 enabled (11003000, pins
  110/112 mode 7, 115200 8N1) for the cover-display STM32. The STM32 is
  silent until a reset pulse on GPIO77 (high 100 ms, then low); then it
  prints its bootloader banner and exchanges "X!X!" frames. Driven from
  userspace by gemini-debian `cosmo-codi`.
- Right-port VBUS is gated by GPIO178 (stock `sil9022_hdmi_hplg`, shared
  with the keyboard backlight enable) AND GPIO79 (stock `aeon_usb_lr_sw`).
  With 178 high and 79 low the port stays dark; 79 high powers it. The
  MT6370 boost (host role) alone does not.
- Host on the right, stock order: device plugged first, then GPIO79 high
  + SSUSB host role -> a low-speed USB mouse enumerates and works, both
  plug orientations. The STM32 0x90 frames (Android's
  CMD_SYNC_RIGHT_USB_OTG_STATUS) are not needed; GPIO176 (FUSB301A switch
  select) makes no difference. A device left plugged in through boot is
  not detected until it is re-plugged.
- Tool: `tools/cosmo-pwr/cosmo_u2ls.c` samples the U2 PHY monitor
  (t-phy 0x11f40000 + 0x374, line state bits 23:22). Readings: right
  empty = SE0 + host-disconnect; mouse working on either port = K.
- Found on the way: after a system sleep in host role the left-port
  MT6370 boost reports on (CHG_CTRL1 OPA_MODE, CHG_STAT BOOST_STAT, no
  faults) but no VBUS reaches the port; a reboot clears it. Host role no
  longer blocks idle suspend (gadget mode did, -EBUSY).
- Open: automatic right-port switching (FUSB301A attach / GPIO166 ->
  GPIO79 + host role); keyboard-backlight idle dimming cuts right VBUS;
  boost after sleep.

## 2026-11-03 — right USB-C port U4: automatic host switching PASS

- Correction to U3: the U3 "host by hand" passes only worked because
  STM32 SYNC_RIGHT_USB_OTG_STATUS (144) frames had been sent earlier in
  the same boot (journal of those boots). The STM32 switches the right
  port's data lines and needs type 2, then type 1 after every STM32
  reset; without them the U2 PHY sees SE0 (SE1 for a device powered
  before the frames). Also corrected: right-port VBUS follows GPIO178
  alone (device lit with GPIO79 low); GPIO79 routes data only.
- Driver `cosmo-fusb301a` (built in, drivers/usb/misc, i2c3 0x25),
  modelled on stock usb_typec.c: soft reset + mode 0x10 (DRP); GPIO166
  both-edge IRQ + 5 s poll; sink attached -> GPIO178 held, host role,
  200 ms, GPIO79 high; detach -> previous role, GPIO79 low; a source on
  the right forces GPIO178 off (stock test_right_usb). GPIO178 is the
  `right-vbus` regulator (keyboard backlight power-supply), SSUSB
  vbus-supply passes through `left-vbus` (MT6370 boost off while the
  right port is the host). sysfs `replug`: rail off 500 ms while host.
- gemini-debian cosmo-codi sends the 144 frames after every STM32 reset,
  then writes `replug` (a device powered before the frames restarts).
- Images: u4 5662a306…, u4b d0f0612c…, u4c 1b2816a2… (adds debug `hold`),
  u4d 803c40c7… (replug); all 6.18.58-cosmo. Rollback u3 35dbaf00….
- Ruled out on the way: power order, left boost, FUSB301A DRP vs 0x04,
  keyboard PWM. Left-port host still PASS with the pass-through.
- PASS (u4c/u4d + cosmo-codi): fresh plug on the right -> mouse works,
  no commands; keyboard backlight 0 -> still works; unplug -> GPIO79
  low, role device, boost off; wall charger on the left with the mouse
  on the right -> charging (+0.62 A, 1.5 A input) and the mouse keeps
  working (MT6370 BC1.2 on charger plug drops it ~0.3 s, it re-enumerates
  alone); mouse plugged in through boot -> works without replug (STM32
  reset at 4.2 s cut it, replug at 11.2 s, enumerated 11.6 s).
- Open: right-port device across system sleep (STM32 state after
  resume); left boost dead after sleep (U3); STM32 reset blinks the
  keyboard backlight 0.5 s at boot when a right device is present.

## 2026-11-03 — charging check at low charge: 5 V at the stock ceiling (PASS)

- Kernel 6.18.58-cosmo #51 (u4d), left USB-C port, right port empty,
  battery 27-28 %, backlight 768. Readings: power_supply sysfs (charger,
  battery), mt6370-adc (VBUS ch0, IBUS ch5, IBAT ch6), CHG_STAT1 0x1d0
  through regmap debugfs `11-0034`.
- Pass/fail fixed first: DCP detected, AICR 3.2 A, ICHG 2.0 A, CV 4.40 V,
  battery +1.7..2.0 A; fail = 500 mA or another port type.
- Every plug-in: BC1.2 = DCP, `port type 2: input 3200000 uA, charge
  2000000 uA` in the kernel log; unplug -> 500 mA / 900 mA defaults.

  | Charger | Battery (gauge) | VBUS / IBUS | Limit |
  |---|---|---|---|
  | Anker PowerPort mini, port 1 | +1.85 A | not read | near ICHG 2.0 A |
  | Anker PowerPort mini, port 2 | +1.71 A | not read | |
  | Anker 736, USB-A | +1.32..1.34 A | 4.43 V / 2.1 A, IBAT 1.40 A | charger sags |
  | Anker 736, USB-C | +1.60 A | 4.48 V / 2.0 A, IBAT 1.70 A | charger sags |

  (Mini port 1/2 assigned by order: a 2 s swap between its two ports.)
- CHG_STAT1 = 0x80 on the 736 (power good only): no AICR, MIVR or thermal
  loop. The 736 outputs sag to ~4.45 V at ~2 A (~9 W in); the rest of the
  system takes ~0.7 A, the battery the remainder.
- Result: PASS. On 5 V the charger reaches the stock ceiling; differences
  between chargers come from the charger/cable.
- Difference from stock noted, not changed: MIVR on DCP = 4.4 V
  (CHGCTRL6 0x116 = 0x0b); stock 4.6 V (0x0f, docs/power-stock.md). The
  lower floor lets more current through a sagging charger.
- Gap: no USB PD. The 736 USB-C port (PD charger) ran as plain 5 V because
  TCPM/TCPCI is not built (no CONFIG_TYPEC*). Stock negotiates PD
  (9-11 V, AICR 2.5 A, ICHG 3.0 A `pd_charger_current`, below
  `pe40_stop_battery_soc` 80 %) and Pump Express on DCP below 85 %.
- Battery temperature reads +7..10 C on every unplug for a few seconds
  (29 -> 37-39 C at a current swing of ~2.5 A), back on replug: the known
  missing IR term in the BAT_TEMP conversion (power-plan.md stretch goals).

## 2026-11-03 — left USB-C PD, step P1: TCPC under TCPM, sink only, 5 V

- Stock PD path (stock 4.4): PE4.0 = PD PPS (`mtk_pe40_intf.c`).
  Start at 5 W, measure cable resistance (r_cable_1 sets the input
  limit 1-5 A), then step the APDO voltage 50 mV every 3-10 s to keep
  IBUS just below the limit; ceiling 11 V (9 V if the source sets the
  power-limited bit). While in PE4.0: input 3.0 A / charge 3.0 A
  (`mt6771.dts` pe40_single_*), MIVR = VBUS - 1.2 V, TE off, SW VBUS
  check widened to 15 V. Entry 16-39 C, leave above 50 C / below 10 C.
  The 80 % `pe40_stop_battery_soc` is only applied with a second
  charger (`mtk_pe40_is_ready`); on this single-charger unit PE4.0 ends
  when the power falls to 5 W or less (`mtk_pe40_cc_state`), which
  matches the return to 5 V seen at 97 %. Fixed-PDO (PDC) and Rp-only
  paths exist but PPS wins when the source offers an APDO.
- Mainline: MFD mt6370 already reaches 0x4e on the same bus (stock dmesg
  `usb_type_c 5-004e` next to `mt6370_pmu 5-0034`). TCPM does PPS
  through its power_supply (online = 2, voltage_now, current_now) but
  sends no keep-alive: the source drops to 5 V about 15 s after the last
  request. Mainline TCPC init matches stock's vendor writes except
  PHY_CTRL3 (0x82 vs 0x70).
- Change: DT `tcpc` child of the MT6370 (alert GPIO41 level-low),
  connector sink only, stock's single 5 V / 2 A sink PDO, no
  vbus-supply, no role-switch link. Config TYPEC_TCPCI_MT6370=m (module
  only). Rootfs: typec, tcpm, tcpci, tcpci_mt6370 from this build, depmod.
- Image p1-boot.img 5e801914… (Image.gz-dtb 6fcd9fd3…).
- Escapes: PMIC long press (observed); rollback u4d-boot.img (803c40c7…;
  built-in kernel unchanged).
- Pass: boot; tcpci_mt6370 bound, /sys/class/typec/port0; Anker 736 on
  the left: TCPM log lists its source caps (PPS APDOs expected),
  contract 5 V, VBUS ADC stays near 5 V, battery still charging, no
  hard-reset loop; left host by hand (U2) and right host (U4) still work.
  Fail: no boot, probe error, VBUS above 5.5 V, charging stops, repeated
  hard resets, either host role broken.

### P1 results (2026-11-03)

- Boot PASS; tcpci_mt6370 bound, port0 registered.
- Anker 736 plugged in through boot: port stayed SNK_UNATTACHED, GPIO41
  alert count 0. TCPC registers (regmap 11-0034, bank 0x0xx = TCPC):
  CC_STATUS 0x03 (CC1 Rp 3.0 A), POWER_STATUS 0x0c (VBUS present),
  ALERT 0. Cause: sink-only TCPM's start-up PORT_RESET re-applies Rd,
  CC never changes, no alert. Replug -> attach and PD.
- After replug: contract 5 V / 2 A (tcpm psy usb_type PD_PPS). Source
  caps: fixed 5 V 3 A, 9 V 3 A, 15 V 3 A, 20 V 5 A; PPS 3.3-16 V 5 A,
  not power-limited. 30 s stable: no new alerts, no hard reset, VBUS
  ADC ~4.5 V, battery +1.25 A. MT6370 BC1.2 reads DCP (AICR 3.2 A,
  above the 2 A contract; stock's PD path sets AICR from the contract).
- Note: the tcpm debugfs log is emptied by each read.
- P1b: connector `self-powered` (TCPM opens CC in the start-up port
  reset). Image p1b-boot.img d4bf11af… (Image.gz-dtb 690a2bf7…); DT only,
  modules unchanged. Pass: charger in through boot -> PD contract
  without replug; left host (U2) and right host (U4) still work.

### P1b results (2026-11-03): PASS

- Charger in through boot: CC opened in the start-up reset, charger
  detach 3.4 s / attach 3.8 s, PD contract 5 V / 2 A without replug.
- Left host by hand (usb_role host): mouse works. Right host
  (cosmo-fusb301a): mouse works. Charger on the left with the mouse on
  the right: PD contract 5 V / 2 A, mouse re-enumerates after the
  BC1.2 drop as in U4; BC1.2 reads CDP there (input 1.5 A, battery
  +0.56 A, as U4).
- Replug log (captured every 1 s, the debugfs log empties on read):
  attach -> Source_Capabilities 0.1 s -> request PDO 0 5 V 2 A ->
  Accept, PS_RDY -> SNK_READY in 0.45 s, PD rev3. The HARD_RESET_SEND
  lines are pending timeouts that were cancelled; no hard reset sent.

## 2026-11-03 — left USB-C PD, step P2: PPS charging (vendor PE4.0)

- Delta mt6370-charger.c (built in), linked to the TCPC by DT
  `cosmo,pd-supply`; it drives TCPM's power_supply (ONLINE 2 = PPS,
  VOLTAGE_NOW, CURRENT_NOW). Start: PPS-capable source, BC1.2 done,
  battery 16-39 C -> TE off, MIVR 4.6 V, PPS at 5 V, operating current
  = AICR = min(APDO, 3.0 A), ICHG 3.0 A (stock pe40_single_*, live stock
  CHGCTRL7 0x74). Loop every 10 s (3 s while rising): IBUS within
  100 mA of AICR - 14 % raises, 200 mA below lowers (vendor power
  rule), 5 V..min(APDO max, 11 V), MIVR = V - 1.2 V; each tick sends a
  request (PPS keep-alive). End: VBUS 2 V over request or failed request
  (until detach), power <= 5 W (until detach), temperature > 50 / < 10 C
  or charging blocked, PPS lost, detach, system suspend (PM notifier,
  PPS off before freezing). Not ported: cable resistance and source
  status queries (TCPM has none); input stays 3.0 A.
- Fixed PD contract: AICR capped at the contract current (stock PDC
  path), e.g. 2.0 A instead of the DCP 3.2 A on the 5 V / 2 A contract.
- MIVR workaround threshold 100 mA in the IIO unit (mA); upstream's
  100000 matched every reading.
- Image p2-boot.img 77171677… (Image.gz-dtb 1826077b…). Modules
  unchanged.
- Escapes: PMIC long press (observed), unplugging the charger, rollback
  p1b-boot.img (d4bf11af…).
- Pass (Anker 736 left, battery < 80 %): dmesg "PPS start"; VBUS ADC
  settles above 5.3 V; battery current above 1.6 A; no "PPS end" error,
  no hard reset, no charger fault in 5 min; unplug -> "PPS end:
  detached", replug -> PPS starts again.
  Fail: no start, VBUS above 11.5 V, battery not above 1.6 A, a
  charger fault or OVP, repeated hard resets, PPS ends with an error.

### P2 result (2026-11-03): FAIL, panics at boot

- p2 panicked during boot, with and without the charger (reported on
  glass as a USB panic; no trace kept: RAM does not survive the reset,
  pstore empty). Back on p1b.
- Suspected cause (not proven): the DT link was named
  `cosmo,pd-supply`. fw_devlink reads every `*-supply` property as a
  regulator supplier (drivers/of/property.c parse_regulators), so the
  built-in charger waited for the TCPC module, and with it the MT6370
  OTG boost -> cosmo-fusb301a left-vbus -> SSUSB vbus-supply chain.
  It is the only p2 change that acts at boot with no charger present.
- P2b: renamed to `cosmo,pd-port`; driver otherwise as p2. Image
  p2b-boot.img 3c2b45c5… (Image.gz-dtb cc0bb381…). First check: boot
  with no charger, charger probes at boot (no wait for the TCPC), USB
  gadget up; then the P2 pass/fail above. If it panics again: photo of
  the screen, back to p1b.

### P2b results and P2c (2026-11-03)

- p2 did not panic: its root boot never reported in (cosmo-boot-ok), so
  the next boot stayed in the rescue initramfs, whose USB/phy
  diagnostics on glass looked like a USB panic. p2 itself left no
  journal (the hang came before journald wrote to disk). p2b (only the
  rename) boots normally: charger probed at 0.46 s, "PD PPS charging
  enabled", USB gadget up. So the *-supply devlink hang is the cause.
- P2b on the Anker 736, battery 58 %: "PPS start: APDO 3300-16000 mV,
  5000 mA (IBUS limit 2580 mA)", AICR / ICHG 3.0 A, MIVR 4.6 V, but
  VBUS 4.6 V at IBUS 1.1 A, battery +0.43 A (worse than fixed 5 V), and
  the voltage stayed at 5 V: CHG_STAT1 0x1d0 = 0xc0 (MIVR active), so
  IBUS never neared the limit and the loop never raised. Stock avoids
  it by probing high voltage first (mtk_pe40_get_init_watt).
- P2c: MIVR active -> +200 mV per tick (3 s) and a floor at that
  voltage; the 5 W end check is skipped while MIVR is active. Image
  p2c-boot.img (hash in the commit's build).
- Pass as P2 (VBUS above 5.3 V, battery above 1.6 A, 5 min clean,
  unplug/replug restarts PPS).

### P2c results and P2d (2026-11-03)

- P2c, battery 66 %: loop stepped to 5.4 V on MIVR, then held: VBUS
  4.675 V, IBUS 2.1 A, battery +1.4 A, CHG_STAT1 0x80 (MIVR bit clear).
  TCPM contract APDO 4 at 5.4 V / 3.0 A, so the source is not current
  limiting. VBAT 4.36-4.42 V: near CV (4.40 V) already at 66 %, so the
  cell sets the current here. Hand test, 6.0 V for 3 s: VBUS 5.25 V,
  IBUS 2.1 A, battery +1.6 A; at 5.4 V the charger was holding back
  75 mV above MIVR without setting the bit.
- P2d: VBUS within 300 mV of the MIVR set for the request counts as
  MIVR (raise 200 mV, floor).
- Note on the P2 pass line: "battery above 1.6 A" was set from the 27 %
  check; at 66 % the cell is near CV. Here: compare with fixed 5 V at
  the same charge (+1.17-1.25 A at 56-58 % on p1b). The low-charge check
  (< 40 %) stays open.

### P2d results (2026-11-03): PASS at 70-73 % (low-charge check open)

- Boot with the Anker 736 in: PPS start at 21 s, loop settled at
  5.8 V: VBUS 5.05-5.15 V (500 mV above MIVR 4.6 V), IBUS 1.9-2.25 A,
  battery +1.49 A at 70 % tapering to +1.34 A at 73 %, VBAT 4.414 V
  (at CV: the cell sets the current), battery 30.0 -> 31.9 C. Fixed 5 V
  on p1b gave +1.17-1.25 A at 56-58 %.
- 6 min clean: PPS stayed on (online 2), no "PPS end", no charger fault.
- Unplug / replug within one 10 s tick: "PPS end: PPS contract lost"
  (the new attach came up on the fixed contract; AICR briefly 2.0 A =
  contract cap), "PPS start" 10 s later, 5.2 -> 5.6 V in 8 s.
- Open: battery current at low charge (< 40 %, cell below CV) against
  the 1.6 A line; PPS end at <= 5 W near full; sleep with PPS (PM
  notifier path); right-port host with PPS on the left.

### USB block reset in deep sleep: suspend works again (2026-11-04)

- Fault: since dual-role SSUSB (10-31) every suspend failed with
  `mtu3 11201000.usb: ip sleep failed!!!` (-EBUSY), deep and s2idle.
- Cause 1: deep sleep powers off the SSUSB IP. After wake IPPC
  PW_CTRL0 reads 0x10411021 (SW_RST set), PW_STS1 0, xHCI registers 0.
  Mainline expects the IP to keep its state, so USB stayed dead and
  the next suspend timed out in wait_for_ip_sleep(). Stock does not
  poll the sleep status; it runs the full init again on connect.
  Fix c1a161b: mtu3 resume re-inits the IP, gadget and host when
  SW_RST is set; xhci-mtk resume re-inits xHCI (power-lost path) when
  USBCMD.RUN is clear.
- Cause 2: with c1a161b alone, every deep suspend right after a
  re-init failed and every one after a normal resume passed. In the
  failing state xHCI stayed clocked (PORTSC 0x3c0), OTG_STS 0x5640
  (XHCI_MAS_DMA_REQ set). Hand test after a real deep sleep: rebinding
  xhci-mtk with port 0 host-owned, then switching to device: pm_test
  pass x2; the same with port 0 device-owned: fail. This is the boot
  order (xHCI starts while the port is host-owned).
  Fix 4f0717e: in device role the switch back to device mode is done
  in .complete, after xHCI has resumed.
- Result (usbs4-boot.img, 4f0717e): 6 real deep suspends in a row
  (20 s RTC wake), all CPU_SUSPEND, no "ip sleep failed", no s2idle
  fallback, re-init lines every wake; after the run USBCMD 0x5, role
  device. PASS.
- microSD with this image: one deep sleep with the card in, first
  64 MB sha256 unchanged (5795a99c...); hot-plug out ("card removed",
  /dev/mmcblk1 gone) and back in (SDR104, 192 MHz, 1.8 V, p1-p4,
  same sha256). PASS.
- Right port host across sleep (usbs4): mouse attached (role host), one
  20 s deep sleep: CPU_SUSPEND, re-init lines, "reset low-speed USB
  device number 2", same device and input node after; mouse moves.
  PASS. The earlier "right port dead after sleep" was this bug. Wake
  to panel on ~1.0 s with the device attached (USB reset in resume).
- Not re-tested yet: left port host (MT6370 OTG boost) across sleep.

## 2026-11-04 — Bluetooth, B0 research and B1 (hci_stp, modules only)

- B0: `docs/bluetooth-stock.md` (stock `stp_chrdev_bt`, nvdata `BT_Addr`,
  Gemini port lessons, BTIF_WAKEUP_IRQ 289 live).
- Change: new `bt/hci_stp.c` (MTK_WCN_BT_HCI=m) from the Gemini 6.6 port,
  without the MT6630 init script, the WAK pulse and the core quirk; adds
  `set_bdaddr` (0xfc1a). Config: BT_LE, BT_RFCOMM(+TTY), BT_BNEP
  (+filters), BT_HCIVHCI, UHID.
- Built-in kernel unchanged: vmlinux `nm` symbol list identical and same
  text/data/bss sizes as the 2504cb7 build; all config changes are in
  modules (no `=y` outside BT sub-options). Image.gz-dtb 279d5898... (not
  flashed; differs only by build stamp). Device keeps usbs4-boot.img;
  this build's modules installed, depmod.
- Test (B1), hci_stp loaded by hand, nothing at boot, no sleep while BT is
  up:
  Pass: `modprobe hci_stp` -> hci0; `btmgmt info` powered with br/edr and
  le, no HCI command timeout in dmesg; `bluetoothctl scan on` lists a
  discoverable phone (< 2 m) within 30 s; wlan0 ping keeps working during
  the scan; `rmmod hci_stp` clean, Wi-Fi still up after.
  Fail: hci0 open times out (next: PSM off as the one change), a refused
  init command (note the opcode), Wi-Fi drops.

### B1 results (2026-11-04): PASS, plus a BLE mouse

- `modprobe hci_stp` -> hci0, powered br/edr le, HCI 4.2 rev 0x1731,
  LMP subver 0x0611, MediaTek (70); no timeouts, no refused commands.
  Address 00:00:46:07:88:01 = chip default (nvdata address is B2).
- First BR/EDR scan: 6 devices (TVs, a headset), but no LE device at all.
  btmon: LE Set Scan Enable succeeds, 0 advertising reports; LE Set Event
  Mask was 0x10 only. Raw Read Local Supported Commands: octets 25-28 = 00
  (no LE commands listed) while LMP features say LE supported and LE
  features = LE Encryption. Mainline derives the LE mask from those octets
  (hci_sync.c hci_le_set_event_mask_sync).
- Fix (hci_stp `le_cmds`, default on): fill in octets 25-28 with the 4.0
  core LE set (f7 ff ff 7f) in that reply. After: LE scan 14 s, 29+ LE
  devices. Test changed from a phone to a BLE mouse (user's choice).
- Mouse (Logitech MX Master 2S, LE random): paired from the desktop;
  bluetoothd "input-hog profile accept failed" until `modprobe uhid`
  (/dev/uhid missing because uhid.ko was installed after boot; it is in
  modules.devname, so a reboot creates it). After reconnect: input
  devices "MX Master 2S Mouse/Keyboard"; user: pointer works.
- Wi-Fi with the mouse connected: 20/20 pings ~2 ms, 14 MB/s download.
  "Connection Quality is poor" / BCN_TO lines are periodic before BT too.
- `rmmod hci_stp` clean (WMT BT function off), Wi-Fi stayed up.
- Device: hci_stp.ko from this build and the B1 modules installed; not
  loaded at boot. Sleep with BT on not tested (B3).

## 2026-11-07 — BF1: binfmt_misc (box64 handler for x86 programs)

- Change: `CONFIG_BINFMT_MISC=y` in `kernel/config/cosmo.config`. Nothing
  else changed (no DT, delta or cmdline change). Reason: Linux Steam under
  box64 needs a binfmt handler; its `/bin/sh` scripts exec x86 programs
  directly (Exec format error without it). A module is not possible: the
  option adds a field to `struct user_namespace`.
- Image `out/binfmt1-boot.img` SHA256
  8b694f0090a80aaf727b5507e2487faa16ef76c6f9f5c5ce0312023c69ea04c3
  (Image.gz-dtb 4a6a3bee…). Rootfs: all 1417 modules from this build
  installed (struct layout changed), depmod, right before the flash.
- Pre-flash check. Risk flags: new kernel config (built-in). No panel,
  bias, PMIC-key, watchdog, reset or input code changed; no keyboard input
  change, so no watchdog-test boot is required.
- Escapes: power-key reset and init-owned watchdog unchanged from the
  observed kernel family (both observed, try11+); systemd handover and
  cosmo-boot-ok tripwire to the rescue initramfs unchanged (observed try20).
- Rollback: `logo1-boot.img` (current image, staged on Dragon) plus the
  logo1 build's modules (reinstall from a logo1 rebuild if needed).
- Pass: boots to the desktop; `/proc/sys/fs/binfmt_misc` mounted; Wi-Fi,
  panfrost, audio, Bluetooth modules load as before (no new dmesg
  warnings vs logo1). Fail: any boot hang (escapes), new module errors.

### BF1 result (2026-11-07): PASS

- Flashed binfmt1-boot.img; first boot ran the new kernel with the old
  modules (no errors), then the 1417 modules from this build were
  installed (root:root), depmod, reboot.
- Second boot: panfrost and the cosmo sound card up, Wi-Fi up, no oops or
  module errors; /proc/sys/fs/binfmt_misc mounted. Rootfs
  /etc/binfmt.d/box64.conf points x86-64 at box64 0.4.4 (box32 build,
  ~/bench/box64-0.4.4-box32) instead of Debian box64 0.3.4; the existing
  x86 entry (/usr/local/bin/box86) is unchanged. Only failed unit:
  smartmontools (no SMART on eMMC).

### H1 eMMC HS400 (2026-11-08): PASS

- Change (35a95e7): `&mmc0` gains `mmc-hs400-1_8v` and
  `mediatek,hs400-ds-dly3 = <20>`. Stock runs msdc0 in HS400 at 192 MHz
  from the 384 MHz source, with DS DLY3 fixed at 20
  (ComboA/mt6771/autok_cust.h `ds_dly3_hs400`) and DLY1 tuned at run
  time; mtk-sd `msdc_execute_hs400_tuning()` scans DLY1 the same way. No
  driver change. Card: EXT_CSD DEVICE_TYPE 0x57 (HS400 1.8 V).
- Pass/fail fixed before the flash: HS400 in `ios`, no mmc errors, faster
  1 GiB direct read than HS200, file checksum unchanged, 3 deep sleeps
  with HS400 kept.
- Boot: `mmc0: new HS400 MMC card`, `Final PAD_DS_TUNE: 0x12c14`
  (DLY_SEL 1, DLY1 11, DLY3 20; stock's DLY1 pass window on this unit is
  1..18). `ios`: timing 10 (HS400), actual clock 191.99 MHz.
- Read: `dd if=/dev/mmcblk0 of=/dev/null bs=4M count=256 iflag=direct`
  289 / 291 MB/s (HS200 on r1: 171 / 171). sha256 of a 178 MB file
  (libQt6WebEngineCore.so.6.8.2) same as on HS200.
- Sleep: 3 deep suspends (PCM timer wake), no mmc errors; the card
  resumes on first access (`ios` reads legacy until then), re-tunes to the
  same PAD_DS_TUNE 0x12c14, reads 263-265 MB/s after each wake, 291 MB/s
  afterwards; checksum unchanged.

### K1 kernel config trim (2026-11-08): PASS (one open item)

- Change: the build no longer starts from `make defconfig` (every arm64
  platform). `kernel/config/cosmo_defconfig` is a Cosmo-only base
  (savedefconfig, 619 lines); `cosmo.config` is merged on top as before
  and every fragment line is still checked. `bin/build-kernel.sh` takes an
  optional `KLOCAL=-k1` suffix so a test kernel gets its own
  `/lib/modules/<release>`; with module versioning off, sharing one tree
  between two configs would load mismatched modules without an error.
- Dropped: every `ARCH_*` except MEDIATEK, ACPI, EFI, PCI, SATA/AHCI,
  NVMe, MTD, Xen and virtio guest drivers, VFIO, SCSI SAS/UFS, platform
  Ethernet NICs and their PHYs, other SoCs' clock/pinctrl (MT8183 kept),
  PMICs, regulators, chargers, RTCs, MMC/USB controllers, panels, bridges,
  GPU and sound drivers, ARM SCMI/SCPI/SMMU, Chrome EC, Qualcomm
  remoteproc/GLINK. Kept: KVM (nVHE initialises on this unit), MTK SCP and
  simpledrm (both in the DT), USB host classes, Bluetooth profiles.
- Added as modules (not in h1 either): exFAT, NTFS3, ISO9660/UDF, NLS
  UTF-8, WireGuard, nftables with NAT/masquerade, dm-crypt, UAS, RNDIS and
  CDC EEM host, PL2303/CH341 serial, USB audio. zram/zsmalloc/lz4 as
  modules (were hand-installed on the rootfs).
- Checks before the flash: the 90 drivers bound on the device (h1,
  `/sys/bus/*/drivers`) all present in the new vmlinux or modules (the
  two others, megaraid_sas and atkbd, had no devices); no unresolved
  module symbols; watchdog, PMIC keys, mtk-sd, ext4, devtmpfs, debugfs,
  USB gadget Ethernet (rescue initramfs) and CMA built in.
- Numbers, h1 -> k1: clean build on hydra 11 min 10 s -> 4 min 9 s
  (81 -> 30 CPU-minutes); Image.gz 15.2 -> 8.1 MB; boot image 18.1 ->
  11.0 MB; modules 1417 (81 MB) -> 363 (25 MB); kernel boot 0.89 ->
  0.69 s; RAM used at the desktop 1206 -> 1021 MB.
- Image `k1-boot.img` sha256 0bf64a04...6389 (Image.gz-dtb 6579cbb7...),
  release 6.18.58-cosmo-k1, modules installed next to the h1 tree.
- Result: greeter and Plasma, Wi-Fi, Bluetooth (keyboard), speaker and
  headphones, microSD (SDR104), charger with PD PPS, lid, keys, 5 deep
  sleeps with wake; no new kinds of kernel warning vs h1.
- Open: right-port USB host after sleep. A full-speed device enumerated on
  the right port, then after sleeps with it attached the port detached on
  resume, `xhci-mtk: HC died`, and a re-plug did not enumerate until a
  reboot. U4 recorded a mouse surviving deep sleep; the same failure has
  been seen before. Next: the same sequence on h1 to tell whether the trim
  is involved.
- New known-good: `k1-boot.img` (way back: `h1-boot.img` plus the
  6.18.58-cosmo module tree, still on the rootfs).

## 2026-11-09 — Bluetooth audio and sleep (B2c, B3)

- B2c PASS: A2DP audio to Bluetooth headphones works well.
- B3 PASS: paired Bluetooth devices reconnect by themselves after
  sleep.
- Both added to `docs/beta-testing.md`; Bluetooth audio removed from
  the README's known issues.
- Wi-Fi reconnects by itself after sleep (added to the beta checks).

## 2026-11-18 — Camera M3 (seninf streams) and M4 start (ISP pass 1 port)

### dr10 (flashed 2026-11-18; pre-flash check NOT written before the flash)

- Logged after the fact: dr10 added a new kernel config
  (`CONFIG_VIDEO_MTK_SENINF=m`) and went out under the standing debug
  approval without the written check this file requires. Risk was low
  (module only, camera rails already proven in M1, no panel, PMIC-key,
  watchdog, reset or input change), but the rule was missed.
- Change: dr9 DTS (seninf node, gc5035 <-> seninf CSI1, CAM power domain
  kept) + ChromeOS 5.10 `mtk_seninf.c` ported to 6.18 in
  `kernel/delta/drivers/media/platform/mediatek/seninf/`, plus a TEST-ONLY
  debugfs hook (`/sys/kernel/debug/mtk-seninf/{stream,status}`, strip before
  commit). Release 6.18.58-cosmo-dr10; image dr10-boot.img SHA256
  5367f8e24ca3827b02424366b62a0826852049b4b0a7bfc693d8d628718751bb
  (Image.gz-dtb 98604c78…). Packed from dr9-boot.img's ramdisk and
  cmdline via bin/mkbootimg.py (dr9 repack byte-identical first).
- Driver fixes found on the device: lane count was only stored in the async
  bound callback (needs a bound P1), so `SENINF3_CSI2_CTL` lane bits were 0
  and nothing arrived; now stored at DT parse time. `remove()` did not
  unregister the async notifier (rmmod + modprobe gave -EEXIST); fixed.
- Result M3 PASS: GC5035 CSI1 -> SENINF_3 -> mux0. `CSI2_DBG_PORT` packet
  counter climbs during a frame and restarts each frame; with the sensor in
  standby (0x3e = 0x01, seninf left on) it freezes at 0x799 = 1945 (1944
  lines, 2592x1944 mode) and status stays 0; streaming again restarts it.
  `CSI2_INT_STATUS` 0x44 on every read, +0x9000 on reads spanning a frame
  boundary; bit meanings not verified (no bitfield source found).
- Found: larb6 (camera DMA ports) has `SMI_LARB_NONSEC_CON` bit 0 (M4U
  enable) set on all ports read (0-19) with the CAM domain on; larb3 ports
  0-4 too. larb0 display ports 0-4 read 0x2 (bit 0 clear), matching the
  display's physical scanout. Read via /dev/mem, `python3` mmap.

### dr11 pre-flash check (ISP pass 1, first boot only, no streaming)

- Change: ChromeOS 5.10 `isp_50/cam` (P1) ported to 6.18 in
  `kernel/delta/drivers/media/platform/mediatek/isp-p1/`
  (`CONFIG_VIDEO_MEDIATEK_ISP_PASS1=m`, module mtk-cam-isp): async API,
  media_pipeline_start/stop on pads, min_queued_buffers, active sensor found
  through seninf's enabled sink link (entity stream_count is gone), void
  remove, ChromeOS-only MTISP fourccs defined in mtk_cam.h,
  dma_unmap_resource for the two dma_map_resource mappings. Board addition:
  optional `larb6` reg; runtime resume clears larb6 bit 0 on ports 0-30
  (other bits kept). DT: camisp@1a000000 (stock cam1..4 addresses and IRQs
  253-256, CAM_CAM/CAM_CAMTG clocks, CAM domain, mediatek,scp, no iommus)
  linked to seninf port@4.
- Image dr11-boot.img SHA256
  3ac27bdd88d9a75a7d28e12e5504d2802517c766b9edb5c6d0421676cf0323f8
  (Image.gz-dtb 40366e83…), release still 6.18.58-cosmo-dr10; its modules
  installed on the device (depmod) before the flash.
- Risk flags: new kernel config (module). Probe only maps registers, gets
  the SCP and takes 2 MiB from the SCP pool (scp_fw_mem, 41 MiB); no P1,
  larb or SCP-ISP message is touched until a stream is started by hand. No
  panel, bias, PMIC-key, watchdog, reset or input change, so no
  watchdog-test boot is required.
- Escapes: power-key reset and init-owned watchdog unchanged from the
  observed kernel family (try11+); systemd handover and cosmo-boot-ok
  tripwire unchanged (try20). The camera stack is modules only.
- Rollback: beta1-boot.img (release kernel 6.18.58-cosmo, its modules
  untouched on the device).
- Pass: boots to the desktop; mtk-cam-isp probes, /dev/media0 shows
  gc5035 -> seninf -> P1 entities and video nodes; SCP still running;
  sensors still read. Fail: boot hang (escapes), probe errors, SCP crash.

### dr11 result (2026-11-18)

- Boot OK. P1 probe failed first: 6.18 media_entity_pads_init() checks pad
  flags, ChromeOS set them after the call (fixed for the subdev and video
  pads, module only). SCP stayed offline: the fresh release rootfs has no
  mediatek/mt8183/scp.img and the kernel has no compressed-firmware
  loader (`# CONFIG_FW_LOADER_COMPRESS is not set`); hand-installed
  /usr/lib/firmware/mediatek/mt8183/scp.img (from a linux-firmware-mediatek
  20261019 scp.img.zst, decompressed, sha256 401e9c02…). PACKAGING GAP:
  the rootfs must ship it.
- With both fixed: media0 graph gc5035 -> seninf:1 -> seninf:4 -> P1:11 ->
  "main stream" /dev/video1 (+ meta nodes). seninf pads must be set to
  SRGGB10_1X10/2592x1944 (one media-ctl -V per pad), else STREAMON EPIPE.
- Non-request QBUF on the image node hit an out-of-bounds write
  (mtk_isp_enqueue indexes meta counters by node_id - META_OUT_0); guarded,
  image buffers need the Request API. Test tool p1req (Request API) on the
  device: SCP acks frames 1-3, but no P1 interrupt ever; cam_a/b/c
  (0x1a004000/6000/8000) INT_EN, CQ_THR0_BASEADDR, TG_SEN_MODE, TG_VF_CON
  all 0 during the stream; larb6 NONSEC_CON ports 0, 1, 2, 12, 30 read 0
  (bit clear works); seninf receiving (mux DEBUG_2 0x0a200798). The kernel
  only writes CQ_THR0_BASEADDR from the SOF IRQ; first programming is the
  SCP's job on ISP_CMD_STREAM, and it did not happen.

### dr12 pre-flash check (SCP console log via cros-ec)

- Change: `CONFIG_CHROME_PLATFORMS=y`, `CROS_EC`, `CROS_EC_PROTO`,
  `CROS_EC_RPMSG`, `MFD_CROS_EC_DEV`, `CROS_EC_DEBUGFS` (=m); every other
  cros-ec default switched off in cosmo.config (HW prober (built-in),
  PCHG charger, chardev, lightbar, sensorhub, sysfs, VBC, USB-PD notify,
  LEDs, hwmon). Config diff vs dr11 = exactly these 6 lines. DT: &scp child
  `cros-ec-rpmsg` (google,cros-ec-rpmsg, as mt8183-kukui.dtsi). Camera
  modules unchanged from dr11 + fixes above (still -DDEBUG, TEST ONLY).
- Image dr12-boot.img SHA256
  815fe9c103e240f570d3267f4c557ed112d5f701e277a9cdf4c55592a9409e46
  (Image.gz-dtb 7481e750…), release 6.18.58-cosmo-dr10; full module tree
  from this build installed + depmod before the flash.
- Risk flags: new kernel config (modules + a menu bool). cros-ec sends host
  commands to the SCP firmware only; no subdrivers are built, so no
  charger, keyboard, Type-C or sensor function is taken over. No panel,
  bias, PMIC-key, watchdog, reset or input change; no watchdog-test boot
  needed.
- Escapes: power-key reset and init-owned watchdog unchanged (observed
  try11+); systemd handover + cosmo-boot-ok tripwire unchanged (try20).
- Rollback: beta1-boot.img (release kernel, modules untouched).
- Pass: boots to desktop; cros-ec probes on the rpmsg channel ("No handler
  for ipi id = 13" gone); /sys/kernel/debug/cros_ec/console_log readable;
  SCP running; sensors read. Fail: boot hang, cros-ec errors, SCP crash.

### dr12 result (2026-11-18): PASS (SCP log), P1 still no frames

- Boot OK; cros-ec-rpmsg registered ("CrOS System Control Processor MCU
  detected"), ipi-13 messages gone, SCP running, /sys/kernel/debug/cros_scp/
  console_log readable (returns only lines new since the last read).
- p1req (3 requests): SCP log shows CQ init (CQ at 0x50800000, SCP view
  0x30800000), camTgCtlConfig crop 0xA20x0x798 (2592x1944, continuous,
  pixmode 1), ISP_CMD_STREAM:1, then `[P1][E]cmos_en is still off,start
  fail`. Matches the AP read of cam_b TG_SEN_MODE = 0 (dr11). Full log:
  bring-up notes.
- Open: who sets TG CMOS_EN before stream-on. Leads, unverified: the
  ChromeOS kernel only sets it in system resume (mtk_isp_pm_resume); the
  firmware may expect it set by the AP, or its own TG writes may not land
  (SCP access to camsys registers: bus remap / DEVAPC, set up by coreboot on
  Kukui, by preloader/ATF here).

### dr13 (2026-11-19): AP CMOS_EN write, module-only test (no flash)

- Change (TEST ONLY): mtk_isp_stream() sets cam_b TG_SEN_MODE.CMOS_EN
  from the AP before ISP_CMD_STREAM on, logs the readback. Only
  mtk-cam-isp.ko rebuilt and insmod'ed by hand on dr12.
- Result: AP write lands (TG_SEN_MODE 0 -> 1). /dev/mem read mid-stream,
  after the firmware's check: 0x1a006230 = 1 (cam_a 0x1a004230 = 0).
  SCP still logs `cmos_en is still off,start fail` 1.6 ms after
  ISP_CMD_STREAM:1. The SCP's read of the cam_b register does not
  return the real value: SCP -> camsys access (bus remap, DEVAPC or
  similar) is the open question.

### dr13 result (2026-11-19): DEVAPC blocks the SCP from camsys (no flash)

- Module-only test on dr12: AP write of cam_b TG_SEN_MODE.CMOS_EN lands
  and stays 1; the SCP firmware still reports "cmos_en is still off".
- Read-only checks: SCP remap = Kukui values (0x105c0120/124/128 =
  07060504/02010008/10090a03, DISABLE_REMAP 0); SCP DRAM writes land
  (CQ descriptors at 0x50800000); its TG crop writes do not (GRAB
  registers at reset values).
- DEVAPC reporting (APC_CON 0x10207F00 set to 0x80000000 by hand, then
  restored to 0x4): VIO_STA word 8 bit 8 = slave 264 CAMSYS_CAM_B;
  shift readout: WRITE, domain 3, master 0x26, address 0x1a00619c.
  Cleared and one capture: the same violation returned.
- Kukui TF-A puts the SCP in domain 1 (devapc set_master_domain) and
  leaves CAM_A/B/C open to it; the stock MT6771 ATF does not. The master
  domain registers (DEVAPC AO 0x1000E000) are secure-world only. P1 via
  the SCP is closed on this board without an ATF change.

### dr14 pre-flash check (CAMSV raw path, test DTB)

- Change: DTB only (kernel Image.gz = dr12, release 6.18.58-cosmo-dr10,
  same ramdisk and cmdline; dr12 repack verified byte-identical first).
  New node camsv@1a050000 ("mediatek,mt6771-camsv": stock camsv1 reg,
  IRQ SPI 258, clocks CLK_CAM_CAM/CAMTG/CAMSV0, CAM power domain, larb6
  reg); seninf port@4 (cam mux 0) now links to CAMSV; camisp (P1)
  status = "disabled". Decompiled DTB diff vs dr12: only these nodes.
  Driver: kernel/delta/drivers/media/platform/mediatek/camsv (MT8365
  ISP3.0 CAMSV v8 port), built OUT OF TREE (M=), no kernel config
  change; the module is copied to the device and loaded by hand only.
- Image dr14-boot.img SHA256
  e151f0473acea0bc38de7f960c152e99909c0e12feb910f10cc7e45b4d8eff4e
  (Image.gz-dtb d9abedce…).
- Risk flags: new DTB node in camsys (module not autoloaded: not in the
  module tree). No panel, bias, PMIC-key, watchdog, reset, input or
  kernel config change; no watchdog-test boot needed. When loaded, the
  driver writes larb6 M4U-bypass bits (as P1 did) and, only on stream
  start, CAMSV registers at partly DERIVED offsets (FMT_SEL, CLK_EN, PAK,
  TG GRAB/PATH_CFG, IMGO sizes); a wrong offset could hang camsys or
  send DMA astray (watchdog/power-key reset recovers).
- Escapes: power-key reset and init-owned watchdog unchanged (observed
  try11+); systemd handover + cosmo-boot-ok tripwire unchanged (try20).
- Rollback: dr12-boot.img (P1 path) or beta1-boot.img.
- Pass (boot): desktop; mtk_cam_isp not bound (camisp disabled).
  Pass (probe, insmod): /dev/media + video node for mtk-camsv, seninf
  bound, debugfs regs dump readable; reset values consistent with the
  derived layout (TG GRAB 0x238/0x23C = 7fff0000/3fff0000 as on cam_a/b).
  Then one stream test. Fail: boot hang, probe error, dump hang.

### dr14 result (2026-11-19): CAMSV raw capture PASS (front camera, 8-bit + 10-bit)

- Boot OK; P1 not bound (camisp disabled); mtk-camsv loads by hand after
  videobuf2_v4l2 + videobuf2_dma_contig (not auto-loaded as deps of an
  out-of-tree insmod). media0: gc5035 -> seninf:1 -> seninf:4 -> camsv
  -> /dev/video0; plain mmap streaming (no Request API).
- Reset-value dump: TG GRAB 0x238/0x23C = 7fff0000/3fff0000, MODULE_EN
  0x510 = 0x40000000 (DB_EN), SW_CTL 0x520 = 0x2, 0x53C = 0x20150120
  (looks like a version/date register). IMGO block does NOT follow
  MT8365: it follows stock isp_50 P1 IMGO (XSIZE +0x10, YSIZE +0x14,
  STRIDE +0x18, CON +0x1C = 0x80000080 at reset, CON2/CON3 +0x20/+0x24).
  Fixed; all programmed values read back (FMT_SEL 0x514, INT_EN 0x518,
  CLK_EN 0x530, PAK 0x54C, PATH_CFG 0x240 are real R/W registers).
- PAK modes (GC5035 colour bars, RG/GB red bar row): MT6771 0 = 8-bit,
  1 = 10-bit, 2 = 12-bit, 3 = 14-bit (reverse of MT8365). Packed output
  is MediaTek packing (little-endian bit stream, MSB-aligned to the mode
  width), not MIPI. Formats now: MTISP 10-bit (MBRA etc., PAK 1, bpl
  3240) PASS; Sxxxx8 from the 10-bit bus (FMT_SEL RAW_10 + PAK 0, bpl
  2592, 8 MSBs) PASS; PAK disabled with 16-bit lines FAILS (IMGO errors).
- First real frame: ceiling and light, correct geometry, no white balance
  (notes only). Sensor digital_gain defaults to 1023 (max).
- Hang: PAK 0 with a 3240-byte line (length mismatch) gave an IMGO_ERR
  flood; the next command never returned, screen frozen, no panic, and
  the watchdog did NOT reset the board within ~3 min (power-key reset
  worked). Driver now stops the IMGO DMA and IRQs after 8 IMGO errors
  per stream; a later RG10 mismatch stopped cleanly, no hang.
- OPEN: why the watchdog did not fire on that hang (escape rule 5).

### libcamera on dr14 (2026-11-19, no flash)

- Debian trixie libcamera 0.4.0-7 rebuilt with one simple-pipeline entry
  { "mtk-camsv", {}, true } (software ISP on) as 0.4.0-7+cosmo1, in a
  debian:trixie arm64 container (~5 min); 5 missing deps
  (lttng-ust x3, libevent-core/-pthreads) fetched there. Installed on
  the device by hand.
- seninf fix: source (cam mux) pads now carry the selected sink port's
  format and sink set_fmt propagates to them (libcamera needs it).
  CAMSV enum_fmt lists every fourcc for a bus code; the non-working
  unpacked 16-bit formats are gone.
- cam -l: 'gc5035' listed (pipeline gc5035 -> seninf:4 -> camsv -> video).
  cam -C5 1296x972 SRGGB8: 29.9 fps, no IMGO errors. Software ISP off:
  "Could not open any dma-buf provider" (no DMABUF_HEAPS/UDMABUF; udmabuf
  cannot be built out of tree: memfd_fcntl is not exported).

### dr15 pre-flash check (dma-buf heaps + CAMSV in tree)

- Change: kernel config (cosmo.config): CONFIG_DMABUF_HEAPS=y,
  DMABUF_HEAPS_SYSTEM=y, DMABUF_HEAPS_CMA=y (+ DMABUF_HEAPS_CMA_LEGACY=y,
  Kconfig default), CONFIG_VIDEO_MTK_CAMSV=m (driver now in
  drivers/media/platform/mediatek/camsv, hooked into Kconfig/Makefile).
  seninf format-propagation fix in the module. DTB identical to dr14
  (decompiled diff empty). Same ramdisk and cmdline.
- Image dr15-boot.img SHA256
  8d8a808464ab8f270986160cff3cba493598d0d257ef5603aab331806cfd04a8
  (Image.gz-dtb 2a0cd359…), release 6.18.58-cosmo-dr15; module tree
  installed on the device + depmod before the flash (dr10 tree kept).
- Risk flags: new kernel config (heaps are allocator-only; the CMA heap
  exposes the existing 256 MB CMA to userspace). mtk-camsv now autoloads
  and probes at boot (runtime-suspended until a stream starts). No panel,
  bias, PMIC-key, watchdog, reset or input change; no watchdog-test boot
  needed.
- Escapes: power-key reset and init-owned watchdog unchanged (observed
  try11+); systemd handover + cosmo-boot-ok tripwire unchanged (try20).
  NOTE: the watchdog did not fire on the CAMSV IMGO-flood hang today
  (power key did); that hang path is now guarded in the driver.
- Rollback: dr14-boot.img (dr10 module tree) or beta1-boot.img.
- Pass: boots to desktop; /dev/dma_heap/{system,linux,cma} present;
  mtk-camsv probed; cam -l lists gc5035 with the software ISP enabled
  (no DmaBufAllocator error); cam capture in a processed format (RGB/
  YUV). Fail: boot hang, heap/probe errors.

### dr15 result (2026-11-19): PASS, front camera through libcamera + PipeWire

- Boot OK, release 6.18.58-cosmo-dr15. /dev/dma_heap/{system,
  default_cma_region,reserved}; mtk-camsv autoloads, seninf binds gc5035.
- libcamera (0.4.0-7+cosmo1): software ISP on (no DmaBufAllocator error).
  cam 1296x972 BGR888 (output 1292x972): ~29.5 fps, neutral white
  balance, AGC converges; full 2588x1944 ABGR8888 ~20 fps (CPU debayer).
- Normal user: heaps are root 0600 by default -> software ISP disabled.
  Fix: udev rule SUBSYSTEM=="dma_heap", GROUP="video", MODE="0660"
  (hand-installed as /etc/udev/rules.d/70-cosmo-dma-heap.rules).
- PipeWire 1.4.2: libspa-0.2-libcamera (trixie, unmodified) -> node
  "gc5035" Video/Source (default). gst pipewiresrc 60 frames 640x480
  RGBA OK (~30 fps) once the client sets media.type=Video (bare
  pipewiresrc does not; WirePlumber 0.5.8 find-best-target.lua asserts on
  a nil media.type -> "target not found"). wpctl also lists a raw v4l2
  device "mtk-camsv" (PipeWire v4l2 monitor) next to the libcamera one.

### GC5035 gain fixes + libcamera sensor helper (2026-11-19, dr15, module only)

- gc5035.c: digital gain default 1023 (~16x) -> 64 (1x = 0xb1/0xb2 0x01/0x00,
  as the stock driver). Back-to-back capture (same scene): neighbour-pixel
  noise 2.68 -> 0.86, light fixture no longer clipped.
- gc5035.c: analogue_gain control is now an index 0..16 into the stock gain
  table (0xb6 codes 0,1,2,3,8..20; gain x256 256..3994, ~1.19x/step); the
  ChromeOS driver wrote 0..31 raw into 0xb6 (codes 4-7, 21+ unused by stock).
  Exponential fit gain = 2^(0.2471*index), max error 1.5%.
- libcamera 0.4.0-7+cosmo2: + CameraSensorHelperGc5035 (black level 64 @
  10 bit = 4096, AnalogueGainExp{1.0, 0.2471}) + gc5035 sensor properties
  (1.12 um cells, colour bars = 1, delays 2 = GC05A2/GC08A3 guess). Soft
  IPA uses it for black level and gain conversion; same-scene result equal
  to cosmo1 (exposure max 1992, gain index 9). Remaining look = 0.4 soft
  ISP limits (no CCM, fixed gamma). trixie-backports has libcamera 0.7.1.

### libcamera 0.7.1 + PipeWire 1.6.9 (2026-11-19, PipeWire from backports)

- libcamera 0.7.1-1~bpo13+1+cosmo1 (trixie-backports source + the two Cosmo
  patches; container build). Built with SoftISP GPU: cam uses
  EGL/GLES 3.1 on the Mali-G72 (Mesa 26.1.6), XRGB8888 output; 1296x972 at
  20 fps (exposure-limited in that light). AWB neutral (0.4 had a magenta
  cast); contrast unchanged (no tuning file yet). Faint coloured line on
  the top/left edge of GPU output. New deps: libpisp1, libpisp-common,
  libboost-log1.83.0.
- PipeWire 1.4.2's libcamera plugin does not build against libcamera 0.7
  (string_view camera model, Span planes) and pins libspa-0.2-modules to
  its exact version -> PipeWire 1.6.9 + WirePlumber 0.5.12 from
  trixie-backports (19 packages incl. new onnxruntime/dnnl/xnnpack deps of
  libspa-0.2-modules). No local PipeWire/WirePlumber configs in the image.
  After restart: Built-in Audio sink present (state kept), camera node via
  libcamera 0.7.1; gst pipewiresrc 640x480 RGBA, 60 frames in 2.4 s (with
  media.type set). Audio/BT/sleep retest pending.

### Camera tuning pass 1 (2026-11-19, libcamera 0.7.1+cosmo2)

- Black level check: darkest raw pixels per channel ~15-17 of 255 (8-bit)
  = ~64 at 10 bits, as the helper says. The "haze" is the default tone
  curve, not a black-level error.
- Same-scene contrast series (cam --script): 1.0 p1 luma 49, 1.3 -> 21,
  1.6 -> 3 (crushed). Saturation (needs a Ccm entry; identity for now):
  1.3 gives warmer, more natural skin, chroma spread +30%.
- 0.7.1 cannot set Adjust defaults from YAML: libcamera patch 3 (cosmo2)
  reads optional Adjust "contrast"/"saturation" (clamped 0..2) as the
  starting knobs; apps can still override. gc5035.yaml (installed by hand
  in /usr/share/libcamera/ipa/simple/):
  BlackLevel, Awb, Ccm identity, Adjust 1.3/1.3, Agc. Verified: frame
  metadata Contrast 1.3 / Saturation 1.3 with no app controls.
- GPU debayer edge artefact: column 0/1 (and row 0) blue-heavy (col0 B 178
  vs R/G ~105); CPU path crops to 1292 wide. libcamera DebayerEGL border
  sampling; cosmetic, upstream-able fix later.

### dr16 pre-flash check (camera fixes)

- Change: DTB only adds orientation = <0> (front) and rotation = <0> to
  camera@37 (stock libcameracustom.so table: sub dir 1 = front, orient 0;
  file offset 0x1b7908 = VA 0x1c7908 via PT_LOAD). Kernel config and
  Image.gz identical to dr15 (release 6.18.58-cosmo-dr15). Modules:
  gc5035 (v4l2_fwnode_device_parse + v4l2_ctrl_new_fwnode_properties ->
  CAMERA_ORIENTATION/SENSOR_ROTATION controls; get_selection for
  NATIVE_SIZE/CROP_BOUNDS/CROP_DEFAULT = 2592x1944, per-mode CROP left out:
  1280x720 crop window undocumented), mtk-camsv (min_queued_buffers 1 so
  the first delivered frame is sequence 0). Both installed into the dr15
  module tree on the device + depmod before the flash.
- Image dr16-boot.img SHA256 4b538212b1cfc07088a465f41d0869fbd3880bd691211a38368e77446db45fbc
- Risk flags: DTB property + camera modules only. No panel, bias, PMIC-key,
  watchdog, reset, input or kernel config change.
- Escapes: unchanged (power key observed today; watchdog did not fire on
  the CAMSV IMGO-flood hang, guarded since).
- Rollback: dr15-boot.img (same module tree; the new modules work with it
  too).
- Pass: boot; cam -l without the location/rotation/rectangle warnings;
  first frame sequence 0; capture OK.

### dr16 result (2026-11-19): PASS, camera fixes

- Boot OK. gc5035 exposes camera_orientation = Front, camera_sensor_rotation
  = 0 (from the DT). First delivered frame is sequence 0 (CAMSV
  min_queued_buffers = 1).
- gc5035 get_selection: NATIVE_SIZE/CROP_BOUNDS/CROP_DEFAULT = 2592x1944;
  CROP (active) = full array for the 2592x1944 and 1296x972 (2x2 binned)
  modes, -EINVAL for 1280x720 (window undocumented). Module-only follow-up
  (same Image.gz-dtb). libcamera cam: no WARN/ERROR lines left.
- libcamera 0.7.1+cosmo3 (patch 4): GPU debayer samples the input inset by
  2 px (even offset keeps the Bayer phase). Cause: libcamera picks the
  2592x1944 mode and the GPU scales to 1296x972, so the outer output
  pixels interpolated from the raw image edge. Column 0 blue excess +72 ->
  +1.8 (= interior). Static client-side coordinate array (GL reads it at
  draw time).

### 10-bit input (2026-11-19): works, no visible gain at this light, +43% CPU

- CAMSV unpacked output: PAK bypass (MODULE_EN PAK_SEL) + FMT_SEL IMGO_BUS_SIZE_16
  + STRIDE BUS_SIZE_EN|BUS_SIZE_16 = 16-bit words with the 10-bit data in bits
  13:4 (internal bus 14 bits, MSB-aligned; colour bars 1020 -> 0x3fc0). Without
  PAK_SEL: IMGO errors (guard stopped it). Exposed as standard Sxxxx14 (RG14...),
  listed before 8-bit. Raw check at fixed exposure: 14-bit/64 == 8-bit per
  channel (R 37.12/37.22, G 38.32/38.41, B 26.97/27.08), low 4 bits always 0.
- libcamera patch 5 (+cosmo5): unpacked 14-bit input on CPU (debayer14, stats14)
  and GPU (RAW14 fetch from a GL_RG texture: (lo*255 + hi*65280)/16383).
  Upstream 0.7.1 bug found: stats for unpacked >8-bit input are summed in raw
  units but AWB subtracts an 8-bit black level -> wrong AWB at 10/12 bit (mild)
  and 14 bit (B gain 1.69 vs 2.07). Our stats14 sums in 8-bit units.
- 2x2 same-light test (+cosmo5): 8-bit vs 14-bit identical AE/AWB (B 2.07/2.10)
  and output (GPU luma p50 105 both, neutral). Shadow crops identical (noise
  2.79 vs 2.77; no histogram gaps either way): sensor noise >> 8-bit step here.
- Cost: cam 100 frames CPU user 2.88 s (8-bit) vs 4.12 s (14-bit), same 20 fps.
- Separate 0.7.1 behaviour: CPU soft ISP output brighter (p50 184 vs 105) and
  blue-leaning vs GPU at BOTH depths (not ours). TEST knob mtk-camsv
  allow_14bit (sysfs, hides the 14-bit formats).

### Binned-mode brightness = AGC gain stall (2026-11-19, fixed; modules + libcamera)

- Symptom: binned 720p darker than full. Cause (both modes): soft IPA AGC saw MSV
  1.19-1.35 (target 2.5 +-0.2) and asked for ~x1.1 gain steps, but gc5035's
  analogue_gain was an index into the 17 coarse stock steps (x1.19 each); the
  requested gain was truncated back to the same code every frame -> gain stuck
  at ~2x.
- Fix (stock behaviour, gc5035mipiraw_Sensor.c set_gain): analogue_gain is now
  the total gain x256 (256..3994); the driver writes the largest stock step <=
  it to 0xb6 and the remainder (x digital_gain control / 64) to 0xb1/0xb2.
  libcamera GC5035 helper: AnalogueGainLinear{1, 0, 0, 256} (+cosmo6).
- Result: AGC converges (MSV 2.46-2.70), gain 4.4-5.4x in this light; binned
  luma 152-155 = full 147-160; binned noise 2.0 vs 4.8.
- GPU debayer artefacts found while testing: libcamera 0.7.1 DebayerEGL samples
  on texel boundaries; with scale 2 the border is tinted, at non-integer scales
  (1296x972 -> 1280x720) single rows/columns get the wrong Bayer phase (dashed
  lines). The old "2 px inset" patch made the scale non-integer and caused the
  same seams in full mode (and the 0.7.2 column line); replaced by a
  border-wrap shader patch (+cosmo7), which is not sufficient (top-edge tint,
  binned seams remain). Real fix: snap sampling to texel centres (upstream).
- Workaround in place: /etc/libcamera/configuration.yaml software_isp mode cpu.
  CPU path crops instead of scaling: 720p30 clean (row/col dev < 2.2), CPU user
  4.27 s vs 2.76 s per 100 frames (GPU).

### GPU debayer sampling fix (2026-11-19, libcamera +cosmo8): PASS

- Patch 4 v3 (replaces the inset and border-wrap attempts): in bayer_unpacked.frag
  pick one input texel per output pixel, p = floor(center.zw - firstRed + 0.25),
  take the Bayer phase from p and fetch the centre and all neighbours at texel
  centres around p (wrap by +-2 texels outside the image). Upstream derived the
  phase from floor() but sampled at continuous positions; at 2:1 the position
  sits exactly on texel boundaries, at other scales it crosses them.
  glslangValidator: compiles (ES 100; plain, RAW14, SWAP_BLUE variants).
- Result (GPU path, both modes): row/column colour deviation interior <= 1.9,
  edges <= 3.0 (cosmo7: up to 57 / 79). AGC converges (MSV 2.35-2.42), 20/30 fps.
  Colour neutral-warm (B/G 0.91-0.92 under warm room light).
- /etc/libcamera/configuration.yaml back to software_isp mode gpu (CPU path is
  ~55% more CPU and renders bluer in 0.7.1).

### libcamera 0.7.2 + colour matrix (2026-11-19)

- 0.7.2-0cosmo2 (upstream 0.7.2 + current patch set) installed: no line artefacts
  (row/col dev <= 6.5), highlights stay white under a CCM (0.7.2 clamp), noise
  unchanged with the CCM. AGC/AWB normal. Kept installed.
- Fitted CCM (colour-only, chart3) makes whites yellow-green (wall B/G 0.918
  identity, 0.856 at 75%, 0.829 at 100%). Cause: the simple IPA's grey-world AWB
  misses by 10-20% depending on the scene (chart3 greys B/G ~1.2 after AWB, today's
  wall 0.92) and a CCM with B-row ~2.4 amplifies any WB error ~2-2.5x. Fitting the
  CCM to one capture's AWB state (V1/V2, ccm-awbfit.json) bakes in that scene's
  error. Decision: identity CCM + contrast/saturation 1.3 stays; the CCM needs a
  calibrated AWB (per-CT white points, as rpi/rkisp1 IPAs) first.

### Speaker loudness (2026-11-19): generic PipeWire profile muted the speaker drive

- Symptom: speaker very quiet. The AW8738 amps are fed from the MT6358 HP outputs
  (stock SPK_PATH_HP); stock drives them at Headset_PGA_GAIN -2 dB (Gemian capture
  2026-10-31 cap-spk). With no UCM (alsa-ucm-conf not installed), WirePlumber used
  the generic analog-output path, which treats "Headphone" as a separate jack and
  sets its gain to minimum (-10 dB) and its switch off -> speaker 8 dB below stock
  at any desktop volume.
- Fix: alsa-ucm-conf + /usr/share/alsa/ucm2/conf.d/cosmo/{cosmo,HiFi}.conf (HiFi
  verb = playback route; Speaker device: 'Headphone Volume' 8,8 = -2 dB, Speaker
  Switch on, PCM 0; software volume on top). PipeWire: profile HiFi, sink
  "Built-in Audio Speaker"; codec stays at -2 dB across idle. Test tone audible
  at 60%.
- Kernel (module, sound/soc/codecs/mt6358.c now in kernel/delta): HP/lineout
  volume controls report the stored gain (priv->ana_gain) instead of the
  powered-down register (-10 dB), so mixers and alsactl store/restore see the
  real setting.
- Side note: libcamera's format enumeration triggers the kernel WARN "Unknown
  pixelformat 0x4152424d" (MBRA) in v4l_enum_fmt: CAMSV driver should fill the
  description for the MTISP fourccs.

### dr17 pre-flash check (cleanup before commit)

- Change: test-only code removed and the P1 path dropped. Kernel config:
  CONFIG_VIDEO_MEDIATEK_ISP_PASS1 and the SCP-console test block
  (CHROME_PLATFORMS, CROS_EC, CROS_EC_PROTO, CROS_EC_RPMSG, MFD_CROS_EC_DEV,
  CROS_EC_DEBUGFS) removed -> back to the dr11 state for those. DT: camisp node
  and the &scp cros-ec-rpmsg child removed (decompiled diff vs dr16: only those).
  Drivers: seninf debugfs stream/status test hook and -DDEBUG removed; CAMSV
  debugfs register dump removed; CAMSV enum_fmt names the MTISP formats (no more
  "Unknown pixelformat 0x4152424d" WARN); comments no longer point at isp-p1.
  Module tree 6.18.58-cosmo-dr17 installed on the device + depmod.
- Image dr17-boot.img SHA256
  a1f96b905d9507f9800f57e19bb5eb2ff597730d7ff65e15ad5364f99259d45a
- Risk flags: new kernel config (removals only); no panel, bias, PMIC-key,
  watchdog, reset or input change.
- Escapes: power-key reset (observed this week) and the init-owned watchdog
  (observed try11+; did not fire on the CAMSV IMGO-flood hang, guarded since).
- Rollback: dr16-boot.img (dr15 module tree kept).
- Pass: boot; camera through libcamera/PipeWire (gc5035 listed, frames, no
  enum_fmt WARN in dmesg); speaker profile active; Wi-Fi, BT, sensors as before.

### dr17 result (2026-11-19): PASS

- Boot OK (6.18.58-cosmo-dr17); dmesg has no WARNING/Oops and no "Unknown
  pixelformat" after libcamera enumerates the formats.
- Camera: cam 1280x720 at 29.9 fps, no errors; PipeWire source delivers frames.
- Audio: HiFi UCM profile active, "Built-in Audio Speaker", codec at -2 dB.
- Wi-Fi connected; Bluetooth hci0 powers on/off; IIO sensors present.

### Bluetooth: BLE mice paired but never connected (2026-11-19, hci_stp)

- Symptom: LE mice paired and bonded, then disconnected within seconds; no
  input device. btmon: LE connect, SMP pairing and encryption succeed, but
  the host sends no ATT/GATT traffic and drops the link ~2 s after pairing.
- Cause: every HCI power-off switches the WMT BT function off, which resets
  the MT6631, including its BD address. cosmo-bt sets the nvdata address once
  through mgmt (Set Public Address -> one HCI_CONFIG power-on); later
  power-ons left the chip default 00:00:46:07:88:01, while bluetoothd's ATT
  listener stayed bound to 00:03:AA:C7:F4:6D, so LE connections got no GATT
  channel. Desktops power the adapter off/on routinely (saved state, toggle).
- Fix: hci_stp sets HCI_QUIRK_NON_PERSISTENT_SETUP and a setup hook that
  re-programs hdev->public_addr (vendor command 0xfc1a) on every power-on.
- Test: address 00:03:AA:C7:F4:6D after load and after a power cycle (was the
  chip default before); a BLE mouse pairs after a power cycle and works.
  Bonds made while the adapter had the default address need re-pairing once.

### IOMMU C1: display through the M4U (2026-11-20)

- Problem: the display ran without the M4U (LK leaves larb0 ports 0-4 with
  the MMU off and scans out physical addresses). mediatek-drm could import
  only physically contiguous (CMA) buffers, so every panfrost buffer KWin
  offered failed: `mtk_gem_prime_import_sg_table: sg_table is not
  contiguous` plus `swiotlb buffer is full` from the OVL device, a short
  burst in every Plasma session and thousands per minute while plasmashell
  redrew nonstop (the first-login Kickoff loop, fixed in gemini-debian
  75ba76c: skel scale 2.25).
- Stock: display through the M4U (DISP_OPT_USE_M4U, vendor m4u driver),
  boot framebuffer kept readable with direct-mapping IOVA regions
  (pseudo_reserve_dm). Vendor SMI tables in smi_configuration_mt6771.c.
- Change: DT enables iommu, smi_common and larb0 (other larbs stay off;
  CAMSV keeps larb6 in bypass itself), gives OVL0/OVL_2L0/RDMA0 their
  iommus back and adds /lk-scanout@7df70000 (LK's mblock-7-framebuffer
  range, 0x7df70000 + 0x1f90000) with iommu-addresses for OVL0/OVL_2L0
  (1:1 map), referenced by memory-region. mtk_iommu.c: get_resv_regions
  also calls iommu_dma_get_resv_regions (reads iommu-addresses); map,
  unmap, iova_to_phys, iotlb_sync and sync_map return early before the
  first attach (no page table/bank yet; the core maps direct regions
  before attach and retries after attach when that fails). mtk-smi.c: the
  MT8183 common and larb0 resume paths write back LK's values (read on the
  device with the display running: common L1LEN 0xb, 0x230-0x23c
  f21d1f00/06080608/05070507/05070507, DCM 0x4ff, DUMMY 0x1; larb0 0x024
  0x00370246, SW_FLAG 0x1, OSTD 0x200-0x208 0x1f1f), so cosmo-smi-restore
  is disabled in DT (it would read larb0 with its clock gated). Kernel
  config unchanged.
- Found on the way: lk-scanout first sat in /reserved-memory -> boot
  stopped on LK's orange screen ~20 s, watchdog reset, kernel never printed
  (c1, c1b). Outside /reserved-memory LK boots it (c1c). Then (MTK_IOMMU=m,
  loaded by hand with panic_on_oops=0): NULL dereference in
  mtk_iommu_iova_to_phys, then in mtk_iommu_iotlb_sync, both from
  iommu_create_device_direct_mappings before attach -> the guards above.
- Result (c1-boot.img, 6.18.58-cosmo-c1, sha256 ede34c89...): M4U probes at
  0.32 s, OVL0/OVL_2L0/RDMA0 in iommu group 0; picture normal from LK
  through SDDM; 0 import/swiotlb errors and no IOMMU faults (13 test
  logins incl. the Kickoff loop, 3 deep sleeps, camera, WebGL); 3/3 deep
  sleeps with picture back, SMI registers back to the values above after
  sleep (larb0 display ports 0x1 = MMU on; bus select 0x4414 = mainline);
  camera 5 frames ~20 fps; WebGL (get.webgl.org) smooth, no panfrost
  errors. Suspend refuses (mtu3 ip sleep failed, -EBUSY) while a PC uses the
  USB gadget link: test sleep with the cable unplugged.

## 2026-11-20 — Plasma frame-pacing profiling: tr1 tracing kernel

### tr1 pre-flash check

- Purpose: test-only kernel for frame-pacing profiling (DRM vblank and
  flip-event delivery, drm_sched job queue/run/done, dma_fence, CPU/GPU
  frequency, sched_switch). Not for release.
- Change: Beta1.2 (afaebca) + kernel config CONFIG_FTRACE=y,
  CONFIG_ENABLE_DEFAULT_TRACERS=y, CONFIG_FUNCTION_TRACER=n. Resulting
  .config vs the running Beta1.2 kernel: only tracing options added
  (TRACING, EVENT_TRACING, TRACEPOINTS, RING_BUFFER, NOP/CONTEXT_SWITCH
  tracers, PROBE/UPROBE/EPROBE/DYNAMIC_EVENTS, BPF_EVENTS) plus toolchain
  version lines (Dragon cross gcc 16.2.0). No source, DT or other config
  change. No function tracer, so no mcount patching of the hot path.
- Release 6.18.58-cosmo-tr1 (own module tree, installed on the device +
  depmod; 6.18.58-cosmo untouched). Image.gz-dtb 11f126b6…; packed with
  Beta1.2's ramdisk and cmdline via bin/mkbootimg.py (Beta1.2 repack
  byte-identical first). tr1-boot.img SHA256
  f805e2b19319f8d295f422e301af30c346a4ef6d26d403d4564e432d7e2cda3b
- Risk flags: new kernel config (additions, tracing only). No panel, bias,
  PMIC-key, watchdog, reset, input or voltage change.
- Escapes: power-key reset (observed, try11+ and since) and the
  init/systemd-owned watchdog (observed try11+, try20); unchanged code.
- Rollback: readytoflash/release-beta1.2/cosmo-boot-beta1.2.img.
- Pass: boots to Plasma as 6.18.58-cosmo-tr1; /sys/kernel/tracing has
  drm, gpu_scheduler, power, devfreq events; Wi-Fi, sound, BT as Beta1.2.

### tr1 result (2026-11-20): PASS

- Boots 6.18.58-cosmo-tr1 to Plasma; /sys/kernel/tracing has drm,
  gpu_scheduler, power, devfreq, thermal, sched, dma_fence events;
  Wi-Fi, speaker sink, Bluetooth up.

### Plasma frame pacing (tr1, DRM flip events)

- Vblank IRQ fires twice per refresh (120 Hz by DRM seq; pairs <2 ms
  apart): the LK-left OVL INTEN state. Flip seq deltas of 2 = on time.
- Overview x3: 21 % late frames; GPU at 900 MHz throughout, ~16-18 ms
  GPU per frame (fill-bound at 1080x2160, linear AR24 scanout, no AFBC
  on this OVL). At a fixed 300 MHz: ~47 ms per frame (20 fps).
- Cursor-only motion: ~no GPU work (hardware cursor plane-3).
- Window drag (Meta-drag Konsole, uinput at 125 Hz): simple_ondemand
  2.4 % and 34.2 % late (same test twice; clock swinging 300-900 MHz),
  fixed 900 MHz 1.6 % / 2.0 %, fixed 300 MHz 0.4 %. KWin per-frame GPU
  time up to ~14 ms at 300 MHz. Cause: clock changes, not low clock.
- A udev rule holding min_freq at 900 MHz removed the drops but kept the
  GPU at 900 MHz (0.900 V) whenever it is awake. Not kept: the clock should
  rise only when there is drawing to do. The default simple_ondemand
  (300-900 MHz) stays. A better-behaved devfreq policy (raise at once,
  lower slowly) is a possible later change.
- Overview cost: KWin's Overview draws a FastBlur (radius 64) of the
  wallpaper on every frame, with no option to turn it off (same in KWin
  master). Accepted as is.
- Input latency: cursor motion to flip ~8 ms, window drag to flip ~22 ms
  median (about one frame). No extra buffering and no tearing.
- Start menu (Kickoff): plasmashell's main thread is busy for 0.6-0.9 s
  after each open and close, ~2.4 s CPU per open+close. perf (DWARF):
  KSvg::FrameSvg::mask() is rebuilt about 15 times per open+close,
  ~140 ms each (frame image decoded from the KSvg cache, premultiplied,
  scaled at scale 2.25, turned into a QRegion). Triggers: every Kirigami
  colour setter on a focus change (FrameSvgItem::setColor ->
  repaintNeeded -> FrameSvg::clearCache drops the cached masks ->
  maskChanged -> PlasmaWindow re-reads the mask), plus
  physicalDpiChanged when the window appears and goes away. KSvg 6.13;
  6.18 batches the colours (one rebuild per change), not fixed upstream.
  Turning off the inactive colour effects saved only ~14 % (reverted).
  Upstream KDE behaviour; no patch shipped.
- Tools: tools/frame-pacing/.

## 2026-11-24: headphone jack detection J1 (hj1, MT6358 ACCDET EINT0)

### hj1 pre-flash check

- Change: new driver sound/soc/codecs/mt6358-accdet.c (CONFIG_SND_SOC_MT6358_ACCDET=m,
  selected by SND_SOC_MT6771_COSMO): register sequence from the vendor
  drivers/misc/mediatek/accdet/mt6771/accdet.c (EINT0, SW mode, level low,
  dtbo fragment@13 values); reports "Headphone Jack" (SND_JACK_HEADPHONE).
  EINT0 masked over suspend (mt6358-irq sub-IRQs wake deep sleep), state
  re-read on resume. MFD cell mt6358-accdet (ACCDET/EINT0/EINT1 IRQs). Codec:
  the mainline "accdet s/w enable" write ACCDET_CON13 = 0x700e removed (stock
  value 0, Gemian idle dump ~/cosmo-backup/gemian-audio-20261031/idle-ana.txt).
  Machine driver: mediatek,accdet phandle + Headphone Jack in late_probe. DT:
  &pmic accdet node, sound mediatek,accdet. UCM (device, test copy; Beta1.2
  copy in /root/HiFi.conf.beta12): Headphones device, JackControl
  "Headphone Jack", priority 200, conflicts with Speaker.
- Release 6.18.58-cosmo-hj1 (own module tree, installed + depmod).
  Image.gz-dtb 493d8abe…; packed with Beta1.2's ramdisk and cmdline via
  bin/mkbootimg.py (Beta1.2 repack byte-identical first). hj1-boot.img SHA256
  ef9ae10a736d20903d9e7986ad861562ee1432614a41d02223db0c78b0fdc17b
- Risk flags: new kernel config (one new module). PMIC register writes in the
  audio/ACCDET block only (0x2220 bit 1, 0x2394, 0x239c, 0x239e, 0x250a-0x2538);
  MICBIAS1 power bit stays off. No panel, bias, PMIC-key, watchdog, reset,
  input or voltage change.
- Escapes: power-key reset (observed, try11+ and since) and the init/systemd
  watchdog (observed try11+, try20); unchanged code.
- Rollback: readytoflash/release-beta1.2/cosmo-boot-beta1.2.img + restore
  /root/HiFi.conf.beta12.
- Pass (fixed in advance): boots to Plasma as 6.18.58-cosmo-hj1; ACCDET
  registers match the Gemian idle dump (CON01 0x4, CON02 0x808, CON13 0,
  CON15 0x2671, CON24 0xc018, ANA_CON6 0x60, CON10 0x64, CON11 0x807);
  plug/unplug x5: "Headphone Jack" follows each time and PipeWire switches
  Speaker <-> Headphones by itself; nothing plugged = speaker as Beta1.2;
  plug change during lid-close sleep detected after wake; no wake from the jack.

### hj1 result (2026-11-24): FAIL (fix found)

- Boots 6.18.58-cosmo-hj1; "cosmo Headphone Jack" input created; ACCDET
  digital registers = Gemian idle dump (CON01 0x4, CON02 0x808, CON03/04
  0x4ff, CON05 0x81f0, CON13 0, CON15 0x2671, CON24 0xc018, ANA_CON6 0x60).
- Wrong: ANA_CON10 0x60 (stock 0x64) and ANA_CON11 0 (stock 0x807): the
  update_bits masks left out the bits being set. Fixed in the driver.
- Blocker: EINT0 pending (ACCDET_CON12 0x4, AUD_TOP_INT_STATUS0 0x40) but
  ACCDET_EINT0 count 0; TOP_INT_STATUS0 (0x19e) = 0x80 and mt6358-irq
  (EINT 182) looping ~14k/s. Vendor upmu_hw.h: TOP_INT_STATUS0 bit 6 = XPP,
  7 = AUD, 8 = MISC; mainline enum mt6358_irq_top_status_shift has no XPP,
  so AUD = 6 and MISC = 7: AUD interrupts are never dispatched. Fix: delta
  include/linux/mfd/mt6358/core.h adds MT6358_XPP_TOP (upstream bug).
- Loop stopped by unbinding mt6358-accdet (rate 0 after).

### hj2 pre-flash check

- Change vs hj1: MT6358_XPP_TOP added to the top-status enum (AUD -> bit 7,
  MISC -> bit 8, as vendor upmu_hw.h); ACCDET ANA_CON10/11 masks fixed.
  Release name unchanged (6.18.58-cosmo-hj1; module tree replaced + depmod).
  Image.gz-dtb 1a999047…, hj2-boot.img SHA256
  00f63913494949b839662d72987199798f673a388b96d76823fddc6e7f72ca0d
- Risk flags as hj1, plus: MISC-group PMIC interrupts now read bit 8 (none
  requested on the Cosmo). PSC group (power key) unchanged at bit 2.
- Escapes, rollback, pass criteria: as hj1, plus ANA_CON10 0x64, ANA_CON11
  0x807 and mt6358-irq rate near 0 when idle.

### hj2 result (2026-11-24): PASS (jack detection, step 1)

- Boots 6.18.58-cosmo-hj1 (hj2-boot.img). ACCDET registers = Gemian idle
  dump incl. ANA_CON10 0x64, ANA_CON11 0x807; TOP_INT_STATUS0 0; mt6358-irq
  0 per 3 s idle.
- Plug/unplug x5: 10 ACCDET_EINT0 interrupts, "jack plugged"/"unplugged"
  in order; PipeWire switches Speaker <-> Headphones by itself (Speaker
  Switch off while plugged = amps off); per-port volume kept.
- 2 s 440 Hz tone with headphones in: heard in the headphones only (user).
- Sleep: lid closed, headphones plugged in while asleep, lid opened. Deep
  sleep, r12 0x40 = lid wake (not the jack); "jack plugged" 32 ms after
  resume; sound on the headphones only (user).
- Side note: with USB to Dragon the suspend attempts before failed with the
  known mtu3 "ip sleep failed" -EBUSY (14 failures); unplugged = deep OK.

### Headset mic, first capture (hj2, 2026-11-24): all-zero samples

- By hand: Mic Type Mux ACC, PGA L Mux AIN1, ADC L Mux Left Preamplifier,
  PGA Volume 2, UL1_CH1/CH2 ADDA on; arecord hw:0,3 30 s while the user
  counted into the Apple headset mic: every sample 0. DAPM: AIN1 "in 0
  out 0" (Off): the card is fully_routed and nothing routes to AIN0/1/2, so
  the capture path never powers.

### hj3 pre-flash check

- Change vs hj2: machine driver widgets "Headset Mic" + "Built-in Mic"
  (with pin switches); DT audio-routing "AIN0" <- "Built-in Mic", "AIN1" <-
  "Headset Mic" (docs/audio-stock.md "Microphones"). Release name unchanged
  (6.18.58-cosmo-hj1, module tree replaced + depmod). Image.gz-dtb
  53e51cc8…, hj3-boot.img SHA256
  0ab8e32cfdf29627b61ade4a3a2c1c1d79a7ebdb027dfbf3310d2c465d2f493e
- Risk flags: routing only; no new config, no register change beyond what
  DAPM does for capture (MICBIAS0/1 as stock values 0x21 / 0x61).
- Escapes, rollback: as hj1.
- Pass: AIN1 reachable in DAPM; headset-mic recording has speech-level
  RMS while the user counts, near-silence otherwise; jack detection as hj2.

### hj3 result (2026-11-24): routing PASS, level far too low

- AIN1 "On in 1 out 1" while recording, ANA_CON10 0x0061 (stock value).
  User counted into the Apple headset mic: L RMS 10-23 vs ~2 silent (about
  -64 dBFS); R 0 (R ADC not routed). Cause (read from stock): MICBIAS1 reaches
  the headset through the ACCDET unit, which stock enables on plug-in
  (enable_accdet: CON01 EN, CON02 0x7 + PWM idle). Our stage-1 driver left
  the unit off; mainline's dropped CON13 0x700e had forced it on in SW.

### hj4 pre-flash check

- Change vs hj3: mt6358-accdet enables the ACCDET unit on plug-in as stock
  (seq init, CON02 PWM idle 0x700 + 0x807, ANA_CON10 LOWP, CON01 EN); ACCDET
  IRQ reads CON14 AB state: 01 = headset (SND_JACK_HEADSET, CON09
  DEBOUNCE3*30, CON06 0x400 as stock), 00 = headphones; headphones-only turns
  the unit off after 6 s (stock micbias_timer); plug-out = stock
  disable_accdet. ACCDET IRQ requested, both IRQs masked over suspend.
  Machine driver: jack pins Headphone + Headset Mic ("Headphone Jack",
  "Headset Mic Jack"). UCM (device test copy): Headset capture device, AIN1
  to both ADCs, PGA 3 (18 dB), JackControl "Headset Mic Jack".
- Release 6.18.58-cosmo-hj4 (own module tree). Image.gz-dtb a54e9262…,
  hj4-boot.img SHA256
  e71992e8a9c3543da4f35693890125882826b87c18619adcf4dc00493e83e611
- Risk flags: as hj1 (PMIC ACCDET/audio block only; MICBIAS1 in ACCDET
  low-power PWM while a headset is plugged in, as stock).
- Escapes, rollback: as hj1.
- Pass: headset -> "headset with mic" + Headset Microphone source in
  PipeWire; counting gives speech-level RMS (> ~-40 dBFS); headphones-only
  plug (if available) -> no mic; speaker unplugged as before.

### hj4 result (2026-11-24): headset mic PASS

- Boots 6.18.58-cosmo-hj4 with the Apple headset in: "jack plugged", then
  "headset with mic" 80 ms later; Headphone Jack + Headset Mic Jack on;
  PipeWire default source "Headset Microphone".
- Levels (user counting, pw-record): PGA 18 dB (stock Audio_PGA1_Setting 3,
  Gemian idle-amixer) quiet speech -57 dBFS; PGA 24 dB -48 dBFS RMS / -30
  peak; + source volume 150 % (3.375 linear) normal voice -37 dBFS RMS,
  -22 dBFS peak, floor -63, no clipping. UCM PGA 4,4; WirePlumber
  device.routes.default-source-volume = 3.375 for fresh installs (gemini-debian).
- Unplug on hj4: "jack unplugged"; ACCDET back to idle (CON01 0x4, CON02
  0x808, CON12 0); both jack controls off; sink back to Speaker (user:
  sound on the speakers); Headset Microphone source gone. PASS.

## 2026-11-24: WPA3 (SAE) on the Cosmo: not in the driver, mixed networks fixed

- The gen3 WLAN driver (delta drivers/misc/mediatek-connectivity/wlan/gen3)
  has no SAE code at all; neither has the stock 4.4 vendor driver
  (drivers/misc/mediatek/connectivity/wlan/core/gen3). 802.11w (PMF) is on
  in both (config.h CFG_SUPPORT_802_11W 1 for non-x86). wpa_supplicant 2.10
  on the device lists no "sae" in the interface KeyMgmt capabilities.
  Real WPA3 would need a newer MediaTek driver and probably newer CONNSYS
  firmware; none found for MT6771. Not pursued for Beta 2.
- Mixed WPA2/WPA3 networks: Plasma still saves new profiles as key-mgmt
  sae. gemini-wifi-fixup (gemini-debian) rewrites them to wpa-psk. Its
  immediate retry ran as root; with the password in the user's wallet
  (psk-flags 1) that failed with "no secrets" and the user had to click
  again (2026-11-09). Test 2026-11-24 (LogosWiFi forgotten and rejoined from
  Plasma): rewrite at +1 s, the SAE attempt timed out at +26 s, and
  NetworkManager's own auto-activation connected at +30 s with the wallet
  password; a retry run as the profile owner from the service was refused
  by polkit ("Not authorized to control networking"). Fix: retry only when
  the password is stored system-wide (psk-flags 0).

## 2026-12-01: Firefox prefs and Mesa +astro5 from the Astro

The Astro's Firefox/Mesa fixes (astro-linux618 docs/firefox-perf.md,
Findings 1-5) brought over; Cosmo on 10.0.20.183, Mozilla Firefox
161.0~build1, kernel 6.18.58-cosmo-hj4.
- Firefox prefs (gemini-debian 0dafd14,
  overlay-cosmo/usr/lib/firefox/defaults/pref/cosmo-webrender.js):
  `gfx.webrender.draw-calls-for-texture-copy=true` (WebRender treats
  Panfrost as ARM's "Mali" driver and copies glyph uploads with one blit
  each) and `widget.wayland.vsync.enabled=false` (Firefox's own vsync
  thread instead of main-thread Wayland frame callbacks).
- Mesa 26.1.6-1~bpo13+1+astro5 (was +astro1, held): adds Mesa MR !42613
  backport (GPU PBO texture uploads, on for arch >= 6, so the G72 too) and
  upstream 4fd93a00 (no flush-all around blits). Same debs as the Astro;
  gemini-debian bin/build-mesa-astro.sh now builds this series and both
  images install it.
- Test (astro-linux618 tools/browser-bench/ab-config.sh, fresh instance per
  config, Mesa from /proc/PID/maps and prefs checked; run under
  kde-inhibit, the session auto-locked mid-run the first time):

  | | +astro1, no prefs | +astro1 + prefs | +astro5 + prefs |
  |---|---|---|---|
  | rotating text n=10 | 1.9 fps | 11.2 fps | 11.1 fps |
  | rotating text n=100 | 0.4 fps | 1.0 fps | 1.1 fps |
  | MotionMark Images c=1, frames > 25 ms per run | 9, 47 | 4, 0 | 5, 4 |
  | MotionMark Canvas Lines c=1 | 25.9 fps | 27.7 fps | 50.7 / 49.1 fps |
  | pattern.html wrong pixels (of 1896480) | 0 | 0 | 0 |

- Installed on the device (user, sudo): mesa-upgrade.sh -> +astro5 held
  (libegl-mesa0 libgbm1 libgl1-mesa-dri libglx-mesa0 mesa-libgallium),
  cosmo-webrender.js sha256 597c3c98...becb37.
- Open: rotating text n=10 stays ~11 fps (84 ms frames; the Astro gets 59)
  and Canvas Lines c=1 has ~1 in 5 frames over 25 ms; not profiled.

## 2026-12-01 (later): Firefox rotating-text gap on the Cosmo: glyph rasterization

Rotating text n=10 (work.html, Firefox 161, Mesa +astro5, prefs on) runs
10-18 fps on the Cosmo vs 59 on the Astro. Profiled
(astro-linux618 tools/browser-bench/glyph-perf.sh: fresh instance, perf of
the WrGlyphRasterizer thread; at perf_event_paranoid 2 user-space perf of
own processes works with `--all-user -e cpu-clock:u -g --user-callchains`).
- Not the GPU: Renderer thread 26 %, PAN_MESA_DEBUG=perf shows only normal
  "Gallium flush" (578 in 14 s), no blit flushes.
- Not the power profile: the device was in cosmo-saver (persisted Plasma
  choice); Balanced (full tables) gives the same 17.6-18.5 fps.
- The WrGlyphRasterizer thread: 80 % of one big core; 60 % FreeType, 30 %
  libxul (stripped), 7 % libc.
- Lever = fontconfig hint style (test Firefox only, FONTCONFIG_FILE with
  /etc/fonts/fonts.conf + an override; DPR 2, viewport 1080x439):

  | hintstyle / rgba | fps n=10 | glyph-thread samples in 8 s |
  |---|---|---|
  | slight / none (Cosmo default) | 17.6 | 12552 |
  | slight / rgb | 9.9 | 14364 |
  | full / none | 49.8 | 5429 |
  | full / rgb (the Astro user's Plasma setting) | 37.8 | 6887 |

  Both devices: Noto Sans Regular, libfreetype6 2.13.3+dfsg-1+deb13u2.
  WebRender (gfx/wr/wr_glyph_rasterizer/src/platform/unix/font.rs:486,
  Firefox main) disables hinting for rotated/skewed font transforms, so the
  hint style mattering means these glyphs are rasterized hinted, untransformed,
  and re-rasterized as the text moves. Open: why the glyph cache churns.
- Side bug: after suspend/resume (14:49) CPUs 4-7 come back with
  scaling_max_freq reset to 2106 MHz while tuned still says cosmo-saver;
  cosmo-power-profile limits are not reapplied on resume (policy0 keeps
  them, CPU0 never goes offline).
- Switching the profile over SSH is refused by polkit (Unauthorized); the
  first applet switch did not reach tuned-ppd (no D-Bus/polkit trace), the
  second did.

## 2026-12-01 (later): full hinting default; MotionMark 1.3 Firefox vs Chromium

- Full font hinting installed (gemini-debian 5cf50ad,
  /etc/fonts/conf.d/11-cosmo-hinting-full.conf + /etc/xdg/kdeglobals;
  fc-match hintstyle 3). Rotating text with the system config: n=10
  49.6 fps (was 17.6), n=100 11.3 fps (was ~1).
- MotionMark 1.3 (cosmo-balanced, battery 46 %, page untouched; Firefox 161
  with Mesa +astro5 and the prefs checked in the instance; Chromium 156):

  | | Firefox 161 | Chromium 156 |
  |---|---|---|
  | **Score** | **209.70** | **212.54** |
  | Multiply | 139.43 | 352.85 |
  | Canvas Arcs | 335.31 | 421.09 |
  | Leaves | 80.19 | 190.28 |
  | Paths | 2166.08 | 4269.79 |
  | Canvas Lines | 1150.38 | 5622.12 |
  | Images | 68.68 | 13.42 |
  | Design | 33.14 | 35.18 |
  | Suits | 175.87 | 12.99 |

  Firefox gaps (Multiply, Leaves, Paths, Canvas Lines) match the Astro's
  (astro-linux618 docs/firefox-perf.md Finding 5), so they are Firefox-side,
  not Cosmo-specific.
- Tool note: mm-quiet.sh's GPU watchdog reads panfrost fdinfo engine times,
  which stay 0 unless .../13040000.gpu/profiling = 1 (root); on the Cosmo it
  killed a healthy run after 80 s. Firefox was rerun without it (mm-ff.sh).

## 2026-12-02: USB ports after sleep; left-port host brown-out (OT1)

- Right port (hj4): Apple keyboard with hub, host role, three lid-close
  deep sleeps: back after each wake (xhci "lost power in sleep, re-init",
  devices reset in place), no "HC died". README known issue removed.
- Left port (hj4), host by hand: host role first, then plug in -> works
  and survives three deep sleeps in host role. The "left VBUS stops after
  the first sleep" known issue is not reproduced as written.
- Left port failures: (a) keyboard already plugged in, then host role ->
  board powers off within ~0.5 s (twice; live capture: last poll 0.5 s
  after the role write, charger still offline, no uevent; the
  charger-buzz then fires as the board goes down); (b) one device-role
  deep sleep, host role, then plug in -> powers off; (c) after several
  sleeps (right-port host in between) host role gave no VBUS at all.
- Stock (Gemian 4.4 mt6370_pmu_charger.c mt6370_enable_otg, 2151-2280):
  hidden mode unlocked (0x07..0x0A = 96 69 C3 3C), OTG OC 500 mA,
  LG_CONTROL 0x33 = 0x7C ("slow low side MOS gate driver slew rate for
  decline VBUS noise"; 0x73 when leaving), OPA_MODE, 20 ms, read back,
  CHGHIDDENCTRL6 0x35 = 0x00 (0x0F when leaving). WDT only with en_wdt
  (commented out in the Cosmo DTS). Nothing OTG-specific in suspend.
  Ours (mainline regulator) only set OPA_MODE.

### ot1 pre-flash check

- Change vs hj4: mt6370-charger OTG regulator enable/disable follow stock
  mt6370_enable_otg (0x133 slew, 0x135 workaround, 20 ms + read back,
  hidden mode locked again after). Nothing else.
- Release 6.18.58-cosmo-ot1 (own module tree, installed on the rootfs).
  Built on Dragon; image = hj4's ramdisk + cmdline (repack reproduces
  hj4-boot.img byte for byte). Image.gz-dtb bb2bc380..., ot1-boot.img
  SHA256 5910b8902fcade56ba9d0dab633d7d691508645a2cb83b67ca97421f19e77db1
- Risk flags: MT6370 charger/boost registers, written only when the left
  port is switched to host by hand; boot does not run the new code.
  Not keyboard input, reset, watchdog, PMIC keys or panel.
- Escapes (observed): power-key reset, watchdog; short power press
  restarts after a brown-out (observed today). Rollback: hj4-boot.img.
- Pass: (1) keyboard plugged in, then host role -> keyboard works, no
  power-off; (2) one device-role sleep, host role, plug in -> works.

### ot1 result (2026-12-02): PASS

- Flashed ot1-boot.img (5910b890...), boots 6.18.58-cosmo-ot1, 75 modules.
- (1) Keyboard plugged in, then host role: hub + keyboard enumerate in
  ~1 s, board stays on, keyboard types (hj4: power-off twice).
- (2) Device role, s2idle sleep, host role, plug in: types.
- (2b) Device role, deep sleep (16:14:37-16:15:57), host role, plug in:
  types (hj4: power-off).
- Not retested: host role giving no VBUS at all after several sleeps with
  right-port host use in between (hj4, first boot of the day).
- Seen on the way: one lid-close sleep was s2idle with mem_sleep [deep];
  cause not found.

## 2026-11-30: lower cover button (GPIO11) as a gpio-key

- The lower button next to the fingerprint side key gives no input event
  on 6.18 (all event devices watched while pressing it). Measured with
  /sys/kernel/debug/pinctrl/*/pins on an SSD2092 unit: GPIO11 DI 1 -> 0
  while held. Stock DWS: eint11 "FINGER_KEY", level, active low, 256 ms
  debounce, GPIO11 input pull-up. It is not on the SoC keypad
  (kp@10010000): those pins are GPIO or other functions in the stock pin
  setup.
- DT: gpio-keys key-cover-lower, GPIO11 active low, KEY_PROG3, pins
  cover_key_pins (input, pull-up). No config change.
- Pre-flash check (approved by the owner): DT-only change, the kernel
  Image taken unchanged out of the boot image already on the unit,
  power-key and watchdog settings untouched, old and new DTB differ only in
  the new node, its pins and phandle renumbering. Booted; the key reports
  KEY_PROG3 on the gpio-keys device. PASS. Not tested on an NT36672 unit.
- Used by cosmo-codi (gemini-debian) as the right mouse button while the
  cover display is a touchpad.

## 2026-11-30: SSD2092 unit: first boot with the stock dtbo, locked LK; panel on

Unit: SSD2092 panel (LK "aeon_ssd2092_fhd_dsi_solomon"), LK locked (green),
stock `dtbo` left alone, Planet multiboot (Android in `boot`, this kernel
in the `DEBIAN_KDE` slot, root on the `linux` partition). How to build and
install for such a unit: `docs/ssd2092.md`.

- Boot path: board DTB mt6771-cosmo-communicator-ssd2092-stockdtbo (inert
  /mtk-lk-sink homes for the 61 labels of the unit's stock dtbo,
  bin/lk-stock-dtbo.py gen/check) in the DEBIAN_KDE slot. The locked LK
  boots the unsigned image from that slot. No unlock, no dtbo write.
- cosmo.scratch=EMPTY_NORMAL_BOOT_4 (initramfs/init, cosmo-boot-ok): boot
  log and tripwire flag off `cache`, which Android mounts as ext4.
  EMPTY_NORMAL_BOOT_4 was NOT empty on this unit (2023 4.4 kernel image);
  backed up, then overwritten.
- Stage 1 (cosmo.noroot): 6.18.58-cosmo up, 8 CPUs, eMMC, USB telnet,
  watchdog, LK framebuffer console. PASS.
- Stage 2 (root on `linux`, cosmo.root=linux): screen went dark after a few
  lines, board hung, watchdog reset, next boot stayed in rescue (tripwire
  worked). Log: "Wait DSI IRQ(0x00000002) Timeout", "sending dcs data 28
  failed: -62".
- Cause: mtk_dsi_probe() registers the DSI host before it requests the IRQ.
  With the panel driver already loaded, attach, bind and the first fbdev
  modeset run inside mipi_dsi_host_register(); the panel's first DCS write
  waits for CMD_DONE with no handler. Evidence: DSI_INTSTA stayed 0x2
  through the 2 s wait and the IRQ line appeared in /proc/interrupts only
  afterwards; loading the panel module last gave "panel on", 186 DSI
  interrupts, stable for 100 s. Ruled out: LK leaving DSI_MODE_CTRL=1
  (stopping video mode by hand first changed nothing).
- Fix: kernel/delta/drivers/gpu/drm/mediatek/mtk_dsi.c, IRQ requested
  before host registration. Installed on the unit as the one module file
  (mediatek-drm.ko, md5 405e295a...). Root boot: Debian first-setup screen
  on the panel (user), no hang in 70 s, sshd up. PASS.
- Touch (cosmo-ssd2092-ts) and keyboard on the first-setup screen: both
  work (user). PASS.
- Korean keycaps: the image has only cosmo(gb) and cosmo(us). A cosmo(kr)
  variant was added on the unit by hand (Shift+, . = < >, Fn+G H J K L =
  | \ _ ? ;, Fn+M = /, Fn+7 8 9 0 = { } [ ], Fn+1 2 = ~ `); it belongs in
  gemini-debian, not here.
- Open: one rescue run lost USB about 10 s after "panel on"; not
  reproduced in the next identical run. Why the NT36672 unit does not hit
  the probe-order race is not checked (module load order is the likely
  difference). The mtk_dsi.c change is NOT tested on an NT36672 unit.
  Sleep, rotation and the cover display are not tested on this unit.

## 2026-12-04: PR #3 (SSD2092) + PR #4 (lower cover key) on an NT36672 unit

Test branch `test-pr3-pr4` (main 1d1c80c + PR #4 50261f2 + PR #3
86a7157, both from yangzepa; session-log conflicts resolved by keeping
both entries). Review before the build: whole-file deltas (mtk_dsi.c,
touchscreen Kconfig/Makefile, ASoC files not included here) diffed
against build/src; only the described lines differ.

Pre-flash check (explicit yes given before flashing):
- Change: mtk_dsi_probe requests the DSI IRQ before
  mipi_dsi_host_register (display path); gpio-keys key-cover-lower on
  GPIO11 (KEY_PROG3, not a wakeup source); new config
  DRM_PANEL_COSMO_SSD2092=m and TOUCHSCREEN_COSMO_SSD2092=m (not probed:
  the default DTB names neither); initramfs cosmo.scratch= / cosmo.root=
  (inactive unless set; default path unchanged).
- Risk flags: display path (DSI probe order); initramfs tripwire code
  edited (argument handling only).
- Escapes: power-key reset (observed 2026-10-25, PMIC keys untouched,
  build-boot-img check passed); watchdog reset (observed 2026-10-25,
  untouched); tripwire to rescue (observed try20, default unchanged).
- No dedicated watchdog-test boot: the new key is a gpio-keys entry, not
  keyboard input or the PMIC keys.

Build: KLOCAL=-pr34, release 6.18.58-cosmo-pr34, appended DTB
mt6771-cosmo-communicator (default). Image.gz-dtb 7e249000...,
pr34-boot.img 3d8aca03f9951dda607d4c5c6889998464a6a2f02d7360660b71ea4237a824bf.
Modules installed to /usr/lib/modules/6.18.58-cosmo-pr34 (374, depmod).

Result on the NT36672 unit: PASS.
- Boots 6.18.58-cosmo-pr34; panel-cosmo-nt36672 "panel on" at 3.44 s; no
  "Wait DSI IRQ" or DCS errors; kernel error/fail line count 15 vs 14 on
  the previous ot1 boot.
- Lower cover button: two presses read on event2 as EV_KEY 202
  (KEY_PROG3) 1/0, 1/0; nothing else.
- Lid sleep: deep, 14:20:24 -> 14:21:09; "panel off, bias off" and
  sleep-guard "panel bias off (vpos 0 vneg 0)" before sleep; panel on and
  picture back after wake.
- Not tested here: the SSD2092 parts (no such unit), the locked-LK /
  stock-dtbo path, cosmo.scratch= and cosmo.root=.

## 2026-11-30: modem (MD1) bring-up, experimental, out of tree

Not part of the kernel delta: out-of-tree module (now modem/cosmo-md1/),
test DTB mt6771-cosmo-communicator-ssd2092-stockdtbo-md1
(branch lte-md1). Lab notebook with every register value and log:
../device-info/lte-stage0/NOTES.md. Calibration partitions were backed up
cold in two places first and were never mounted or written; the modem was
served a COPY of its NVRAM directories by a sandboxed userspace daemon.

Reached on the SSD2092 unit in one day: MD1 MTCMOS on/off, MD PLL, modem
released, HS1, runtime data, RPC answers, NVRAM over /dev/ccci_fs, HS2
(MD READY), AT port (ATI MOLY.LR12A.R3.MP.V145.3, valid IMEI, CFUN 0),
CLDMA started with a raw-IP net device ccmni0 (radio off, no traffic yet).
Later the same day, with an LG U+ SIM: SoC AUXADC enabled in the test DTB
and its raw values given to the modem; registration on LTE (needs the
initial attach APN set before CFUN=1), a default bearer, and IP traffic
over ccmni0: ping 10/10 at about 90 ms, 5 MB download at 21 Mbit/s, no
CLDMA errors. Still experimental: hand-loaded module, staged by scripts,
no suspend handling, no error recovery, IPv4 only.

## 2026-12-01 to 12-02: calls, SMS/MMS, modem across sleep, phone app

Still out of tree and not in the images; now collected in this repository:
`modem/` (driver, ModemManager plugin, ccci-fsd), `rootfs/` (services and
the phone app) and the sound delta for the modem speech path. Overview and
install: `modem/README.md`. Lab notebook: ../device-info/lte-stage0/NOTES.md.

With a KT SIM on the SSD2092 unit:
- SMS and MMS both ways (`+CSMS=0`; mmsd-tng patched to send national
  numbers without spaces, not in this repo).
- Calls both ways with the earpiece (MT6358 RCV + GPIO108; GPIO107 picks
  the end, following the BMI160) or the loudspeaker; speech control over
  `/dev/ccci_aud`; PCM2 at 8 kHz (the mainline PCM2 rate field fix lets 16
  and 32 kHz program correctly, not used yet).
- Calls on the cover display; the silver key answers.
- Modem kept running across deep sleep: CLDMA register restore in
  resume_noirq, ModemManager `--test-no-suspend-resume`, ccci-fsd EINTR
  retry, plugin skips `+EBOOT=0`/`+EFUN=0` on a running modem. An incoming
  call wakes the system (lid closed) and is answered on the cover.
- GNOME Calls replaced by cosmo-phone (its portrait call view does not fit
  960x480 logical at scale 2.25) and cosmo-callaudio.
- Fixes found on the way: ringtone left the codec back end at 48 kHz
  (silent earpiece; PipeWire sinks are now suspended during calls);
  `+CIEV: 5, 1` in the `ATA` reply failed early accepts; the bearer moves to
  CCMNI indexes up to at least 15 (driver table now 21); ended calls must be
  deleted from ModemManager.
Open: secondary mic when held upside down, early wakes (R12 0x100/0x101),
battery cost of keeping the modem up, VoLTE.

## 2026-12-02: automatic rotation, cover touchpad switch

- Rotation: iio-sensor-proxy picked its buffered driver for the BMI160 and
  failed every claim (no trigger), so no orientation ever reached KWin. A
  udev rule now selects the polling driver. The mount matrix makes the lid
  open landscape pose "normal": Plasma takes the panel as landscape, and a
  matrix built with portrait as normal turned every pose by 90 degrees.
  Checked upright both ways and lid open. KWin does not claim the sensor
  again after iio-sensor-proxy restarts; toggling Automatic rotation does.
- Cover touchpad: held upright, the hand rests on the cover display and the
  pointer jumps. cosmo-codi now keeps a mode (on, off, auto: off while held
  upright, from the accelerometer with hysteresis), turns the cover keys'
  mouse buttons off with it, and writes the live state to
  `/run/cosmo-codi.touchpad`. A tray icon (PyQt6) shows that state, toggles
  on click and confirms with the Plasma OSD.
- Panel in portrait: 540 px wide, and the launcher, pinned apps, tray and
  clock left the open windows a few pixels each. Tried and dropped: moving
  the tray and clock to a top panel (a scripted tray comes up without its
  applets until plasmashell restarts) and two panels side by side on the
  bottom edge (Plasma stacks them instead). Kept: `cosmo-panel-rotate`
  watches the screen and, while upright, moves only the task bar into a
  panel of its own, which Plasma stacks above the main one, so the bottom
  shows two rows; the main panel stops floating while upright so the rows
  meet. Back in landscape the task bar is added at the launcher's side
  (a widget added with a position lands there; AppletOrder cannot be
  changed from a script). On this unit the pager and the show-desktop
  button were also removed (one virtual desktop).
- Centring the two rows: panels sized to their contents (lengthMode fit),
  stacked on one edge, sent plasmashell into a layout loop (100% CPU, no
  D-Bus reply) when the launcher opened. Both rows now stay full width with
  flexible spacers at their ends and a task bar that does not fill. The
  spacers are removed in a script of their own before the task bar goes
  back: a position only lands right once the panel has laid out again.

## 2026-12-05: maintainer review of draft PR 5, cleanup

- Review: the upstream maintainer asked for the committed
  `__pycache__/*.pyc` to be dropped, and for the top-level README to keep
  listing only what ships in the images, so the mobile line stays "not
  supported" for now. He wants the modem (driver, ModemManager plugin,
  ccci-fsd) to stay in our fork as an experimental add-on, and listed what
  he would need to bring it in later, starting with the design notes the
  driver refers to (REVIEW2.md, REVIEW3.md, SPEECH-PROTOCOL.md).
- Cleanup, local commits only (not pushed, PR untouched):
  - Removed `rootfs/usr/local/bin/__pycache__/` from git; `.gitignore` now
    ignores `__pycache__/`, `*.pyc` and `.omc/`.
  - `README.md` restored to the upstream main text (mobile, cover touchpad
    and automatic rotation lines go back; the rotation and touchpad work
    is moving to the gemini-debian repo). `modem/README.md` now says at the
    top that the modem is an experimental add-on, not part of the release
    images, tested on one unit with one Korean carrier SIM.
  - Copied the three notes into `modem/docs/` with a short README. Read in
    full and grepped for identifiers (long digit runs, phone number
    prefixes, IMEI and similar, MAC addresses, network names, home paths,
    host names, IP addresses); nothing needed masking. No vendor source is
    quoted at length. The section numbers the code cites exist in the
    notes. The line numbers inside REVIEW3.md refer to the 5722-line draft,
    not the current `cosmo-md1.c`.

## 2026-12-05: modem node for the default board, NVRAM extraction script

Prepared for what the upstream maintainer asked for before the modem driver
could be taken in. Local commits on branch modem-upstream-prep (from
modem-calls, origin/main merged in so the SSD2092 variants and the COSMO_DTB
build selection exist); not pushed, PR untouched, no device touched, no image
built or flashed.

- Device tree: `mt6771-cosmo-md1-draft.dtsi` (node disabled by default) and
  three "-md1" board DTBs that include and enable it: the default NT36672
  board, SSD2092, and SSD2092 with the stock dtbo. The DTBs that ship are
  unchanged. Read against `md1_probe()`: every reg-name, interrupt-name,
  reset-name, syscon phandle and the vmodem supply the driver asks for is in
  the node; the clock names are not read by the driver (bulk get). Stale
  comments fixed (CLDMA registers and interrupt are used now). The node is
  value for value what the DTB the SSD2092 unit boots with the modem
  (boot-stockdtbo-md1-adc.img, 2026-11-30) contains, decoded from that DTB;
  no register range overlaps another node there. The AUXADC is enabled in
  the variants because cosmo-lte reads it for the modem's raw ADC values;
  the driver itself does not touch it. Not done: no DTB compiled (no dtc
  here, pinned 6.18.58 tree not present); NT36672 variant not booted, in
  particular whether LK provides /chosen ccci,modem_info_v2 and the mblock
  ccci carve-outs on that board with the no-op dtbo.
- Script: `rootfs/usr/local/sbin/cosmo-nvram-extract` (see modem/README.md).
  Tested only locally with fake partition files and a stub debugfs: dry run,
  missing partition, non-root refusal, non-empty destination refusal,
  --force keeps the old data, ext4 journal flag refusal, missing md,
  partitions byte-identical after. Real debugfs rdump (modes and owners it
  restores), real block devices and a real unit were not exercised.
