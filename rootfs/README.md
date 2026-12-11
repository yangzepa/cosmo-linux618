# rootfs: files installed on the Cosmo's Debian root system

Paths mirror the device. Install as root with root ownership, e.g.
`tar -C rootfs -cf - <paths> | ssh <cosmo> 'sudo tar --no-same-owner -C / -xf -'`,
then `systemctl daemon-reload` for units.

- `etc/systemd/system/cosmo-boot-ok.service`, `usr/local/sbin/cosmo-boot-ok`:
  clear the initramfs tripwire (COSMO-OK in `cache`) once multi-user.target
  is reached (no SSH or network dependency).
  Enabled for multi-user.target.
- `usr/local/bin/cosmo-power` (+ `reboot`, `shutdown`, `poweroff`, `halt`
  links), `etc/sudoers.d/cosmo-power` (mode 0440): any user may reboot or
  power off without a password.
- `usr/local/sbin/cosmo-power-key`, `etc/systemd/system/cosmo-power-key.service`
  (enabled), `etc/systemd/logind.conf.d/cosmo-power-key.conf`: hold the power
  (Esc) key 4 s = clean power off; a tap is Esc; logind ignores power keys. Needs mt6358-keys on.

## Modem and calls (experimental, see `modem/README.md`)

- `usr/local/sbin/cosmo-lte`, `etc/cosmo-lte.conf`,
  `etc/systemd/system/cosmo-lte.service` (+ `.timer`),
  `usr/lib/systemd/system-sleep/cosmo-lte-sleep`: boot the modem
  (`/usr/local/lib/cosmo-lte/cosmo-md1.ko`, `/usr/local/sbin/ccci-fsd` on the
  NVRAM copy in `/var/lib/ccci-fs`) and keep it healthy; `MODE=mm` hands
  registration, data and SMS to ModemManager; `SUSPEND_MODEM=keep` keeps it
  running across sleep.
- `etc/systemd/system/ModemManager.service.d/cosmo-no-suspend-resume.conf`:
  ModemManager must not re-probe the modem after sleep.
- `DATA=daemon` in `etc/cosmo-lte.conf` with
  `etc/NetworkManager/conf.d/cosmo-lte-unmanaged.conf`: the data connection
  is cosmo-lte's (through ModemManager), not NetworkManager's, which would
  take it down at every sleep. NetworkManager then reports no connectivity
  while only LTE is up; its mobile data switch does not act on LTE.
- Sleep with the lid closed: the hook turns Tailscale off before sleep and on
  after (its relay traffic woke the system at once);
  `usr/local/sbin/cosmo-lid-dark` keeps the screen off after a wake with the
  lid closed; `etc/systemd/logind.conf.d/cosmo-holdoff.conf` sleeps again
  8 s after such a wake.
- `usr/local/sbin/cosmo-voice`, `etc/systemd/system/cosmo-voice.service`,
  `etc/default/cosmo-voice`: call audio (speech control, routes, earpiece
  end from the accelerometer, sleep inhibitor during calls, control socket
  `/run/cosmo-voice/ctl.sock` for the loudspeaker and mute).
- `usr/local/bin/cosmo-phone`, `usr/lib/systemd/user/cosmo-phone.service`,
  `usr/share/applications/kr.cosmo.Phone.desktop`: the phone app.
- `usr/local/bin/cosmo-callaudio`, `usr/lib/systemd/user/cosmo-callaudio.service`,
  `usr/share/dbus-1/services/org.mobian_project.CallAudio.service`:
  CallAudio stand-in on the session bus.
- `usr/local/sbin/cosmo-esim`, `usr/local/lib/cosmo-lte/aw6302.py`: eSIM
  through the AW6302 SIM switch (needs `lpac`). `usr/local/sbin/cosmo-imei`:
  show the IMEIs.

## Moved to gemini-debian

The cover display link (cosmo-codi, with calls on the cover), automatic
rotation, the accelerometer rebind after sleep, the cover touchpad and the
portrait panel are no longer kept here: they are changes to gemini-debian's
`overlay-cosmo`, so there is one copy only. Until they are merged there,
the branches are in https://github.com/yangzepa/gemini-debian
(`cosmo-codi-uart-xoff`, `cosmo-codi-calls-solo`, `cosmo-desktop-extras`,
`cosmo-codi-touchpad`). cosmo-voice reads the accelerometer and needs the
rebind hook from there after deep sleep.
