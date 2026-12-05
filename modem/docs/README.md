# Design notes for the cosmo-md1 driver

These are the notes that comments in `modem/cosmo-md1/cosmo-md1.c` and in
`rootfs/usr/local/sbin/cosmo-voice` refer to by file name. They are working
notes written while the driver was being drafted, kept close to how they were
written. They were checked for device and subscriber identifiers (none found)
and otherwise left unedited. They are not polished documentation.
`REVIEW2.md` and `REVIEW3.md` were translated from Korean working notes;
`SPEECH-PROTOCOL.md` was written in English.

| File | What it is |
|---|---|
| `REVIEW2.md` | Second draft review (2026-11-30): ring transmit from the application processor to the modem, the RPC op table with what the vendor kernel answers and what this driver answers, the `/dev/ccci_fs` and AT character ports, channel and queue numbers, open questions. Section numbers 1 (ring TX), 2 (RPC) and 3 (character ports) are the ones the code cites. |
| `REVIEW3.md` | Third draft review (2026-11-30): LK tag block fallback, AUXADC answers for the modem, the CLDMA network path and the `ccmni0` device, DMA mask choice, the first data bearer AT sequence. Section 1 (changes and the T1 to T4 items), section 5 (ADC) are the ones the code cites. The source line numbers it gives for `cosmo-md1.c` refer to the 5722-line draft it was written against, not to the current file. |
| `SPEECH-PROTOCOL.md` | What the Android audio HAL sends the modem for circuit-switched speech (English, 2026-12-01): `/dev/ccci_aud` framing, the message table, `sph_info_t`, call sequence, AFE side. Written from static analysis of the vendor binaries; the code cites section 1.1 (transport), 2.1 (message table) and 5. |

Source citations in the notes (vendor kernel 4.4 file and line, modem source
of an older build, register values) are given as the authors saw them and are
not re-checked here. The vendor trees and firmware they cite are not part of
this repository.
