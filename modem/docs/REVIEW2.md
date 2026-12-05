# cosmo-md1 second draft review (ring transmit, 1d, fs, at)

Written on 2026-11-30. The subject is `cosmo-md1.c` in the same directory (appended to the first draft) and the new `ref/dtbo-entry0.dts`. The `Makefile` was not changed. Nothing was compiled and nothing was loaded onto the device. The content of the first draft is kept unchanged in `REVIEW.md`.

## 0. Overview

### 0.1 Source abbreviations

The abbreviations of the first draft (PLAT, SYS1, MODEM, HIFC, RBUF, FSM, COMH, CORE and so on) are used unchanged. The new abbreviations are below, and all vendor files are under `src-kernel-4.4/drivers/misc/mediatek/`.

| Abbreviation | File |
|---|---|
| RBUFH | eccci/hif/ccci_ringbuf.h |
| HIFI | eccci/hif/ccci_hif_internal.h |
| HIFP | eccci/mt6771/ccif_hif_platform.h |
| PCFG | eccci/port/port_cfg.c |
| PROX | eccci/port/port_proxy.c |
| PCHR | eccci/port/port_char.c |
| PRPC | eccci/port/port_rpc.c |
| PRPCH | eccci/port/port_rpc.h |
| PSYS | eccci/port/port_sysmsg.c |
| POLL | eccci/fsm/ccci_fsm_poller.c |
| CFG | eccci/mt6771/ccci_config.h |
| DTS | `src-kernel-4.4/arch/arm64/boot/dts/mediatek/mt6771.dts` |
| DTBO | `work/lte-driver/ref/dtbo-entry0.dts` |
| FSD | `work/lte-prior-art/ccci-fsd/src/main.rs` |

`ref/dtbo-entry0.dts` is the result of decompiling entry 0 of `device-backup/dtbo.img` (an Android DT table with 3 entries) with dtc inside docker. The three entries were identical in size (54231 bytes) and in decompiled output. Line numbers of this file are cited, so the file must not be modified.

### 0.2 New stages and their order

| Command | Condition | What it does |
|---|---|---|
| `1d` | 1c finished, no WDT and no exception | Turns RPC answering on and answers, in order, the RPC requests that piled up after 1c. From then on an RPC is answered as soon as it arrives. HS2 is logged whenever it arrives |
| `fs` | `allow_fs=1`, 1d finished | Registers `/dev/ccci_fs` (misc, 0600) |
| `at` | `allow_at=1`, fs finished | Registers `/dev/cosmo_md1_at` (misc, 0600) |
| `off` | any time | First stops transmit, removes the two devices, wakes pending reads and writes with `-EIO`, empties the queues. After that the power-off order of the first draft is followed unchanged |

The stages form a single line. at is allowed only after fs has finished (this follows the assignment instruction "the next stage only after the previous one finished" literally). To look at AT without using FS, this order has to be changed.

There are four new module parameters. `allow_fs` (default 0), `allow_at` (default 0), `log_traffic` (default 1; 0 turns off the log written for each single FS and AT packet; RPC, control and system messages are always logged), `rpc_tx_timeout_ms` (default 1000; the maximum time a packet sent by the kernel waits for room in the ring).

### 0.3 What changed in 1c and the receive path

As the assignment instructed, the power, PLL, reset and HS1 paths and the order of 1c were not touched. Only the following five places were added to.

1. `md1_ext_prepare` is called at the start of `md1_stage_1c` (after the shared memory check, before the runtime data buffer is allocated). It creates the FS port object and the AT port object, and initialises the transmit sequence number and the copy of the transmit write pointer to 0 and the receive sequence number to -1. This has to be done before the doorbell so that an FS packet arriving right after 1c is not lost.
2. If 1c succeeds, `tx_ok` is turned on. Before 1d no code uses this path. If 1c fails, item 1 is undone with `md1_ext_teardown`.
3. `md1_ring_rx`, which used to copy a packet only up to 64 bytes, now copies up to 4096 bytes (`MD1_RX_MAX`) and passes it to `md1_dispatch`. The order of validation and the update of the read pointer are unchanged. If the port queue is full, the read pointer is not moved and the packet is left in the ring. The seq and assert bits were added to the log line. After 64 packets in a row, the work is rescheduled so that the same queue is looked at again (HIFC:546-551, 563-565).
4. When an exception channel (CCIF 16 to 19) is seen, `md_ee` is turned on. After that all transmit is refused.
5. `md1_ext_teardown` is called at the very beginning of `md1_power_off` (right after the first state log) and in `md1_remove`.

## 1. Ring transmit (AP to MD) algorithm

### 1.1 Ring layout (exactly as the first draft made it)

Each queue is laid out in smem in the order `[0xEE0000EE 0xEE0000EE][rx read, rx write, rx length, tx read, tx write, tx length][rx buffer][tx buffer][0xFF0000FF 0xFF0000FF]` (RBUF:137-171, RBUFH:26-34). The tx buffer starts at `buffer + rx_control.length` (RBUF:225). The AP writes tx write and the MD writes tx read. The queue sizes are the values for 6293 at HIFC:126-132 (tx: 128K, 40K, 8K, 40K, 20K, 20K, 64K, 0).

### 1.2 Step-by-step comparison

| Step | This draft (`md1_ring_tx_locked`, `md1_tx`) | Vendor (file:line) | Difference |
|---|---|---|---|
| 1 | Queue number 0 to 7; check that the length is at least the 16-byte CCCI header | HIFC:856-869 (qno 0xFF or above 7 is rejected) | The 16-byte lower bound is an addition |
| 2 | Take `tx_lock` (a mutex) and check `tx_ok`, `md_ee`, `wdt_fired`, `rings_ready`, queue tx length not 0, queue not stopped | HIFC:873 `tx_lock` spinlock. The state checks are at PROX:695-709 | The vendor has a spinlock per queue; this draft has one mutex for everything. It does not sleep while holding the lock |
| 3 | Read tx read, tx write and tx length from smem | RBUF:181-183 | Same |
| 4 | Check that length equals the value that was created, that read is below length and a multiple of 8, and that write equals the value this driver wrote last. On a mismatch, transmit on that queue is stopped | None | Addition. The only value the MD can change is tx read, so the others are compared with the copy |
| 5 | If the packet length is larger than length, `-EINVAL` | RBUF:184-187 | Same |
| 6 | Required size = (length + 8 + 8) rounded up to a multiple of 8 | RBUF:188-190 | Same |
| 7 | Free space = length-1 if read and write are equal, length-write-1+read if read is smaller, read-write-1 if read is larger | RBUF:191-198 | Same |
| 8 | Writes only if the required size is smaller than the free space (cannot write if equal). If it cannot write, `-EAGAIN` | RBUF:205, 220-221, HIFC:875 | Same |
| 9 | If the channel is below 256, seq = per-channel counter, counter += 1 (wraps to 0 at 15 bits), assert bit 1. If the channel is 33 (RPC_TX) or 15 (FS_TX) and HS2 has already been received, assert 0. Third header word = channel + seq<<16 + assert<<31 | HIFI:93-108 (`seq_nums[OUT][ch]++`; being a short array it wraps to 0 in the 15-bit field). Incremented only right before the write (HIFC:875-880) | The vendor limit is `CCCI_MAX_CH_NUM` (about 190). This draft sends only channels 1, 3, 12, 15 and 33, so the result is the same |
| 10 | At the write position, the 8 bytes `[0xAABBAABB, length]`; wraps to the start when it goes past the end | RBUF:226-231 | Same |
| 11 | write += 8; if it is length or more, subtract length | RBUF:229-231 | Same |
| 12 | Writes the whole packet (including the CCCI header), wrapping | RBUF:232 | Same |
| 13 | Fills the leftover bytes used for 8-byte alignment with 0 | None (the previous content stays) | Addition. The MD does not read these bytes |
| 14 | write += length rounded up to a multiple of 8, wrap | RBUF:234-237 | Same |
| 15 | The 8 bytes `[0xCCDDEEFF, 0xCCDDEEFF]`, write += 8, wrap | RBUF:238-242 | Same |
| 16 | After `mb()`, update tx write in smem and update the copy as well | RBUF:247-249 | Same |
| 17 | If bit q of the AP_CCIF BUSY register is set, the doorbell is skipped and only a log is written. Otherwise `BIT(q)` is written to BUSY and q to TCHNUM | md_ccif_send HIFC:592-607; channel number H2D_RINGQ0+q = q (HIFP:43-64) | Same. When it skips, the vendor also returns 0 |
| 18 | When there is no room: if non-blocking, `-EAGAIN`. If blocking, release the lock, sleep 2 ms and try again. For user writes until a signal or teardown, for answers sent by the kernel until `rpc_tx_timeout_ms` | HIFC:922-959 (on 6771, which has no flow control, it retries forever without sleeping; for non-blocking, PROX:284-285 turns `-EBUSY` into `-EAGAIN`) | The waiting method and the limit differ |

### 1.3 Bounds and locking

- Every write position satisfies `pos < length` and the write size satisfies `n <= length`, so wrapped writes do not go outside the tx buffer. Because every position is a multiple of 8 and the queue size is a multiple of 8, the result is the same as the vendor's wrap by a single subtraction.
- The lock order is `md->lock`, `rx_lock`, `tx_lock`. The receive work sends RPC answers while holding `rx_lock`, so it takes `tx_lock` inside it. Teardown takes `tx_lock` briefly to turn `tx_ok` off, releases it, and only then takes `rx_lock`, so the two are not held at the same time.
- The sending side does not sleep while holding `tx_lock`, so off waits at most as long as one ring write.
- The runtime data of 1c goes over the SRAM path and does not increase the sequence number (HIFC:1218-1240). Therefore the seq of the first control channel packet that goes over the ring is 0.
- The receive-side sequence check (HIFI:110-133) only writes a log. The vendor forces the MD to assert when it mismatches. The seq of HS1 (0) is put in as the initial value of channel 0, so it starts from the same state as the vendor (HIFC:275-276).
- The runtime data of the first draft is sent with the sequence check bit turned on in MISC_INFO_CCCI (REVIEW.md item 8). Therefore the MD checks the seq of our transmit. The prior-art driver turned this bit off and did not put in a seq; this draft keeps the bit on and puts in the seq as the vendor does. If the MD sees a seq error it reports it on CCIF channel 21 and `MD reports AP sequence error` is printed in the log.

## 2. RPC op table

### 2.1 Common handling (rpc_msg_handler, PRPC:1048-1147)

Receive checks: a packet longer than 2048 is dropped (PRPC:1063-1066). If `header.reserved` (the buffer number) is above 2 or `para_num` is above 6, it is dropped (PRPC:1067-1072). If the length of an argument is the packet length or more, it is dropped (PRPC:1078-1081); if the accumulated length exceeds 2048, it is dropped (PRPC:1082-1086). This draft added three more here: drop a packet shorter than 24 bytes, drop it if the length field of an argument is outside the packet, drop it if the argument data is outside the packet. In the last two cases the vendor reads outside the packet.

Reply format: the `data[0]` and `reserved` of the received header are left as they are, `data[1]` = total length of the reply (including the header), channel 33 (PRPC:1131-1133). The op is `op | 0xFFFF0000` (PRPC:1101), followed by the number of arguments and, for each argument, [length, 4 bytes][data, 4-byte aligned]. It is sent on queue 1 (PCFG:137-140). The vendor builds the reply inside the request skb, so the leftover bytes used for alignment keep their old content; this draft fills them with 0.

Only 0x400F goes not to a kernel port but to the user-space `ccci_rpc` port (recv_match at PRPC:1194-1251). This draft has no user-space daemon, so it only writes a log and does not answer. All other ops are received by the kernel helper, and to an unknown op it answers, as the vendor does, with a single `FS_NO_OP` (-1) argument.

Branches that are compiled on this platform: `FEATURE_RF_CLK_BUF`, `FEATURE_INFORM_NFC_VSIM_CHANGE`, `CONFIG_MTK_TC1_FEATURE` and `ENABLE_GPIO_FORMAT_SPEC` are not defined anywhere in the 4.4 tree (`grep` found no Makefile or header that defines them). Therefore 0x4008 and 0x400A take the default branch, and the GPIO number takes the `of_get_named_gpio` branch.

### 2.2 Table per op

"Board data not present" means that the failure value the vendor returns when data is missing is used as it is.

| op | Name | What the modem sends | What the vendor returns, and source | What this draft returns for this board, and why | Confidence |
|---|---|---|---|---|---|
| 0x2001 | CPSVC_SECURE_ALGO | unknown | Not in the helper's switch. default: one argument `-1` (PRPC:1035-1041) | Same | High |
| 0x2002 | GET_SECRO | unknown | Same | Same | High |
| 0x4001 | GET_TDD_EINT_NUM | name, length | If the number of arguments is not 2 to 6 or the name length is 0, `-2` twice (PRPC:559-572, 613-619). Otherwise `get_td_eint_info` is always -1, so `-5` twice (PRPC:93-96, 582-585, 602-608) | Same | High |
| 0x4002 | GET_GPIO_NUM | GPIO name, length | Looks at the conversion table first (PRPC:51-62), then finds a property of that name in the node `mediatek,gpio_usage_mapping` and returns its second cell (the MD-side number) twice (PRPC:121-178, 586-608). If absent, `-5` twice | The node content is in dtbo fragment@48 (DTBO:1887-1899): GPIO_SIM2_SIO 0x23, GPIO_SIM2_SRST 0x24, GPIO_SIM2_SCLK 0x25, GPIO_SIM1_SCLK 0x26, GPIO_SIM1_SRST 0x27, GPIO_SIM1_SIO 0x28, GPIO_SIM1_HOT_PLUG 0x2f. For these names that number, otherwise `-5`. The FDD band pin names in the conversion table are not in the dtbo, so `-5` | Medium-high. It was not possible to confirm whether the same node in the stock default DTB has more properties |
| 0x4003 | GET_ADC_NUM | ADC channel name, length | The channel number from the name table of the AUXADC driver (PRPC:98-106, mtk_auxadc.c:517-535). The name table is the DT `mediatek,adc_channel` | `-5` twice (the vendor value when CONFIG_MTK_AUXADC is absent, PRPC:103-104). This board's dtbo has temperature0 0, temperature1 1, adc_fdd_rf_params_dynamic_custom_ch 2 (DTBO:1537-1550, fragment@34), but reading values is not possible, so giving only the number would make the following value request get a bogus answer. See section 5 | Medium. May differ from the actual vendor response |
| 0x4004 | GET_EMI_CLK_TYPE | no arguments | If there are arguments, `-2` three times; if none, `get_dram_type_clk` is -1, so `-5` three times (PRPC:203-206, 622-664) | Same | High |
| 0x4005 | GET_EINT_ATTR | name (for example "MD1_SIM1_HOT_PLUG_EINT", length 0x17), name length 4 bytes, query kind 4 bytes | If the number of arguments is not 3 to 6 or the name length is 0, `-2` twice. If the kind is 7 or more, `-12` twice. If the name matches a node and the value is 0 or more, `[0][value]`, otherwise `-11` twice (PRPC:246-342, 666-729) | For the SIM1 node, the vendor conversion is computed as it is from the cells of dtbo fragment@66 (DTBO:2075-2087): kind 0 number 0, 1 debounce 100000/1000 = 100, 2 polarity 0, 3 sensitivity 0 (second cell of interrupts 8 = LEVEL_LOW), 4 socket type 0, 5 dedicated 0, 6 src_pin 1. SIM2 is an empty node at DTS:4310-4311, so every value becomes `-12` and the result is `-11`. SIM3 and SIM4 have no node, `-11` | Medium-high. The only evidence that the node exists in the default DTB is that LK stops if it cannot find the `__fixups__` labels of the overlay (header of bin/lk-stock-dtbo.py) |
| 0x4006 | GET_GPIO_VAL | GPIO number | If the number of arguments is not 1, `-2` twice. Otherwise `__gpio_get_value(num)` twice (PRPC:64-71, 805-833) | `-1` twice. Does not read the GPIO level (the vendor value when there is no pinctrl) | Medium. Differs from the real level |
| 0x4007 | GET_ADC_VAL | ADC channel number | The AUXADC measured value twice (PRPC:73-91, 805-833) | `-1` twice (the vendor value when there is no AUXADC) | Medium |
| 0x4008 | GET_RF_CLK_BUF | clkbuf input | FEATURE_RF_CLK_BUF is absent, so the default, a single `-1` (PRPC:730-804 is excluded from compilation) | Same | Medium-high. Differs if the actual Cosmo build turned this feature on |
| 0x4009 | GET_GPIO_ADC | one structure (157 bytes v1 or 425 bytes v2) | If the size is neither of the two or the number of arguments is not 1, `-2` twice. Otherwise `[0][output structure]`; the output is filled with 0x0F and then overwritten with the GPIO number and value found and the ADC number and sum (PRPC:384-507, 835-892) | The GPIO number is filled from the same table as 0x4002. The GPIO value is -1. The ADC number is not found (0x0F0F0F0F stays). For a "values only" request, sum = 0 - number of measurements (equal to what the vendor gets by adding -1 once per measurement, computed without a loop). The name length is measured only within 34 bytes (the vendor uses strlen) (translator's note: what the "values only" request is exactly is not stated in the original; it is translated literally) | Medium |
| 0x400A | USIM2NFC | 1 byte | Feature is off, default `-1` | Same | High |
| 0x400B | DSP_EMI_MPU_SETTING | unknown | Not in the switch, default `-1` | Same | High |
| 0x400D | CCCI_LHIF_MAPPING | {net_if, lhif_q} | If the number of arguments is not 1, `-2` twice. Otherwise it changes the queue of the ccmni port (the result is ignored) and returns `[0][0]` (PRPC:509-534, 925-954) | `[0][0]`. The queue change is only logged because there is no CLDMA (TODO) | High |
| 0x400E | DTSI_QUERY | {req, index, name 64 bytes} | If the number of arguments is not 1, `-2` twice. Otherwise it fills a 68-byte output with 0x0F and reads a u32 from the node `mediatek,md_attr_node` into retValue. If the node is absent the output stays as it is (PRPC:350-371, 955-983). Reply `[0][68 bytes]` | The node is in neither DTS nor DTBO, so `[0][0x0F, 68 bytes]`. The stock kernel gave the same answer on MT6739 (MODEM-RE.md line 320) | Medium-high |
| 0x400F | QUERY_AP_SYS_PROPERTY | unknown | Answered not by a kernel port but by the user-space ccci_rpcd (PRPC:1227-1229, 1235-1248) | Does not answer, only logs. If the modem waits for this answer, it stops here | High (that the vendor kernel does not answer) |
| 0x4012 | TRNG | 4 bytes | If the number of arguments is not 1, `-2` twice. Otherwise `[0][random number]` with a random number obtained through an ATF SMC (MTK_SIP_KERNEL_GET_RND) (PRPC:984-1009) | `[0][get_random_u32()]`. Does not call the SMC | Medium-high. The format is the same, only the source of the random number differs |
| 0x4321 | IT | arbitrary | `[1][0xA5A5]` (PRPC:1010-1033) | Same | High |
| others | | | default, a single `-1` | Same | High |

Every request and reply is recorded as the lines `RPC #n request`, `RPC #n in[i]`, `RPC #n answer` and `RPC #n out[i]`. A 4-byte argument is shown in hexadecimal and as a signed decimal; a longer argument is shown as hexadecimal of the first 32 bytes together with the printable characters.

### 2.3 Other control traffic

| Channel | Vendor handling | This draft |
|---|---|---|
| 0 CONTROL_RX, data[1] 0, reserved is not 0x5555FFFF | HS2. Changes the state to READY and notifies the ports (FSM:268-274, 668-673). After that `ccci_md_post_start` releases the vcore request (FSM:309, MODEM:595-598) | Logs `control: HS2, MD READY, N ms after 1c` and sets `hs2_seen`. No vcore handling |
| 0 CONTROL_RX, data[1] 4, 5, 6, 8 | Exception handler (FSM:674-679) | Logs, sets `md_ee`, refuses all transmit afterwards, prints the "run off" hint. The dump is a TODO |
| 0 CONTROL_RX, 0x205, 0x207 | C2K flow control, heartbeat | Log only |
| 0 CONTROL_RX, others | `unknown control message` (FSM:700-702) | Same log |
| 2 SYSTEM_RX 0x114, 0x116 | Sends 0x115 and 0x117 back on SYSTEM_TX with the same reserved (PSYS:38-50, 140-145). SYSTEM_TX only in READY (PROX:844-845) | After 1d and after HS2 it answers the same way (queue 0, header only, data[0] 0xFFFFFFFF) |
| 2 SYSTEM_RX 0x105 MD_GET_BATTERY_INFO | Answers with the battery voltage (mV) (PSYS:118-126) | Does not answer, warning log. There is no source for the voltage |
| 2 SYSTEM_RX others | A callback registered by another vendor driver, or ignored (PSYS:136-169) | Log only |
| 67 STATUS_RX | The AP polls only when an MD logger is present and receives the response (POLL:63-139) | Receive log only. The AP does not poll |

## 3. Behaviour of the character devices

### 3.1 Common

- misc devices, mode 0600, dynamic minor. The object is created in 1c, registered in the fs and at stages and removed in off.
- From the moment 1c finishes, FS (channel 14) and AT (channel 10) packets are put in the queue even if the device has not been opened. The vendor also receives FS_RX and UART2_RX without anyone having them open (PCHR:167-171).
- The queue limit is 32 per device (PCHR:31, 77) and a packet is at most 4096 bytes, so the memory used by one device is capped at about 128 KiB. When the queue is full, that packet is left in the ring and the read pointer is not moved. This is the same as what the vendor does on `-CCCI_ERR_PORT_RX_FULL` (PROX:544-550, HIFC:525-535). So no packet is lost on overflow, but receive on that queue (queue 4 for FS, queue 5 for AT) stops. When a read empties the queue, the ring is looked at again (PROX:167-168, 605-613).
- Only one process can open it at a time. A second open gives `-EBUSY` (PROX:77-78).
- Closing discards the packets remaining in the queue (PROX:97-108). This is the vendor behaviour as it is; when the daemon is restarted, whatever arrived in between is gone.
- `read()` returns only one packet at a time. If the buffer is smaller than the packet, it gives only the front part and gives the rest on the next `read()` (PROX:155-189). If the queue is empty it blocks (`-EAGAIN` with O_NONBLOCK), `-EINTR` on a signal. If the copy fails it is `-EFAULT` and the packet stays (the vendor loses it).
- When off or module removal starts, pending reads and writes are woken with `-EIO`, and every later call is also `-EIO`. poll gives `EPOLLERR | EPOLLHUP`. Even if open files remain, the port object stays alive through its reference count and is released at the last close. So even if the platform driver goes away while the device is open, freed memory is not touched. The module itself is not unloaded while it is open, because of `fops.owner`.
- There is no code on the kernel side that opens or reads a block device.

### 3.2 /dev/ccci_fs

| Item | This draft | Vendor | What ccci-fsd expects |
|---|---|---|---|
| Channel, queue | receive 14, transmit 15, queue 4 | PCFG:105-106, PCFG:46 | Does not use the channel |
| `read()` content | The whole packet including the 16-byte CCCI header. If data is attached to a magic packet in which only the header is meaningful (data[0] 0xFFFFFFFF), it is cut to 16 bytes | PORT_F_USER_HEADER (PCFG:106), PROX:494-514 | One packet including the header. After `read(fd, buf, 0x4000)`, ignores anything under 20 bytes, uses `pkt[12..16]` (reserved) as the slot number and bit 31 of `data[0]` as "more fragments follow" (FSD:602-617) |
| `write()` length | Under 16 bytes `-EINVAL` (addition), over 3476 bytes (CCCI_MTU 3456 + header 16 + 4) `-ENOMEM` | PROX:218-224, CFG:24 | In one `write_all`, header 16 + op 4 + at most 0xD80 = 0xD94 (3476) bytes (FSD:11-12, 577-587) |
| `write()` header handling | If exactly 16 bytes, data[0] = 0xFFFFFFFF, otherwise data[1] = the written length. The lower 16 bits of the third word (the channel) are set to 15. reserved and data[0] stay as the user's values. seq and assert are overwritten by the transmit path | PROX:248-259, HIFI:93-108 | Copies the request header and changes only bit 31 of data[0] and data[1] before sending (FSD:579-586). The channel field still holds the 14 of the request, but the kernel overwrites it with 15 |
| `write()` return value | On success the whole requested length. There is no partial write | PROX:288 | If `write_all` resent after a short write the packet would be broken, so it must be all or an error |
| Write before HS2 | Allowed | PROX:210-216 (only FS and RPC allowed) | Needed because the modem requests FS before HS2 |
| Blocking | Without O_NONBLOCK it waits until the ring has room (interrupted by a signal or off) | HIFC:941-952 retries forever | Opens in blocking mode (FSD:599) |
| poll | EPOLLIN if the queue has a packet. EPOLLOUT if the ring has room | PCHR:33-56 (the EPOLLOUT condition has a vendor bug, so it is almost never set) | Not used |
| End handling | After off, `read()` gives `-EIO` | Not applicable | `dev.read(...)?` ends with an error, so the daemon stops. Returning 0 would make the daemon print "short packet" endlessly, so 0 is not returned (FSD:606-610) |

### 3.3 /dev/cosmo_md1_at

| Item | This draft | Vendor (ttyC0) |
|---|---|---|
| Channel, queue | receive 10, transmit 12, queue 5 | PCFG:103-104, PCFG:47 |
| `read()` | Raw bytes with the CCCI header stripped. One packet at a time; a short read keeps the rest. A packet whose data is 0 bytes is not put in the queue (addition: returning 0 would look like end of file) | PCHR:90 PORT_F_ADJUST_HEADER, PROX:508-511 |
| `write()` | At most 3456 bytes (CCCI_MTU). If longer, only the first 3456 bytes are sent and that number is returned. The header is data[0] 0, data[1] length+16, channel 12, reserved 0 | PROX:227-240 |
| Write before HS2 | `-ENODEV` | PROX:210-216 |
| poll | EPOLLIN if there is a packet; EPOLLOUT if after HS2 and queue 5 has room. It does not wake up when room newly appears (there is no interrupt saying that the MD moved tx read; this is the same limitation as the TODO at vendor PCHR:42) | PCHR:33-56 |
| WWAN | Not used | |

## 4. Channels and queues

| Purpose | AP receive channel | AP transmit channel | Queue (normal) | Queue (exception) | Source |
|---|---|---|---|---|---|
| Control (HS2, exception messages) | 0 | 1 | 0 | 0 | CORE:204-205, PCFG:175-176 |
| System messages | 2 | 3 | 0 | none | CORE:206-207, PCFG:173-174 |
| AT (ttyC0, muxd) | 10 | 12 | 5 | none | CORE:214-216, PCFG:47, 103-104 |
| FS (ccci_fs) | 14 | 15 | 4 | 1 | CORE:218-219, PCFG:46, 105-106 |
| RPC (kernel ccci_rpc_k, user ccci_rpc) | 32 | 33 | 1 | 1 | CORE:236-237, PCFG:137-140 |
| Status polling | 67 | 68 | 0 | 0 | CORE:266-267, PCFG:177-178 |

The CCIF doorbell channel for transmit queue q is q (H2D_RINGQ0 = 0, HIFP:43-64), and receive queue q comes in on CCIF channel q (D2H_RINGQ0 = 0). Switching to the exception queue (RB_EXP) (HIFC:687-703) is not done.

## 5. What is not certain

1. The stock default DTB. The default DTB of the unit (the one LK applies the dtbo to) could not be seen directly. The GPIO table and the SIM1 EINT values were taken from the dtbo, and the SIM2 node and the absence of `mediatek,md_attr_node` from the vendor `mt6771.dts`. If the default DTB has `mediatek,md_attr_node`, the answer to 0x400E changes.
2. AUXADC. The default in the vendor Kconfig is `y`, so the actual stock kernel most likely gave a channel number for 0x4003 and a measured value for 0x4007. The `mediatek,adc_fdd_rf_params_dynamic_custom_ch = <2>` in the dtbo looks like the channel used for RF parameter selection (DRDI) [inference]. This draft answers a number query with failure, so the modem may use the default RF set. If an ADC request for 0x4003 or 0x4009 appears in the 1d log, this item has to be dealt with again. The AUXADC name table strings (the code in mtk_auxadc.c that fills `g_adc_info`) were not checked.
3. GPIO values. The GPIO values of 0x4006 and 0x4009 are -1. In reality the pin level is sent. It matters if the MD tries to read the SIM detect pin.
4. 0x400F. In the vendor, user space answers. The content is not known, so it is not answered. If the modem waits here, it will look as if nothing happens after 1d.
5. MD_GET_BATTERY_INFO. Not answered. It is not known whether the modem waits.
6. 0x4008 (RF_CLK_BUF). It is a branch that is not compiled in the 4.4 tree, but it is not known whether the actual Cosmo firmware turned on `FEATURE_RF_CLK_BUF` through its project configuration. The dtbo has a clkbuf configuration (DTBO:1552-1560, fragment@35).
7. Sequence numbers and the assert bit. It is the vendor code as it is, but how the MD interprets the assert bit could not be checked because the MD-side source is not available. The HS2 decision is based on the moment we received HS2.
8. The vcore handling after HS2 (`md_cd_vcore_config(md, 0)`) is not done. The first draft never raised the vcore, so it was judged that there is nothing to lower.
9. The 1 second wait limit for answers sent by the kernel. The vendor waits forever.
10. TRNG is answered with a kernel random number instead of an SMC.
11. Receive packets larger than 4096 bytes are dropped. FS is split by the MD into units of 0xD94 (CCCI-FS.md line 66), so it was judged to have no effect.
12. `wdt_fired` of the first draft is never cleared anywhere. Once a WDT has fired, even if one starts again from 1a after off, 1c refuses, so the module has to be loaded again. This was not changed this time.
13. The at stage is tied so that it is possible only after the fs stage. This is the result of following the wording of the assignment strictly.
14. The number of kept RPC requests is 16 (the queue length of the kernel rpc port at PRPC:49). If more than that arrive between 1c and 1d, the requests that overflow get no answer.
15. It was not compiled. In particular the 6.18 signatures of `container_of(file->private_data, ...)`, `stream_open` and `misc_register` relied on memory.

## 6. Logs expected on the device and where to look on failure

### 6.1 Order

`allow_fs` and `allow_at` are given when the module is loaded or turned on in `/sys/module/cosmo_md1/parameters/`. Execution order: `1a`, `1b`, `1c`, (wait a moment), `1d`, `fs`, (start the daemon), `at`, (check AT), `off`. The daemon must be started in a directory that is a copy of the NV partition.

### 6.2 Right after 1c (before 1d)

```
1c done: runtime data sent. Nothing is answered before stage 1d.
q1 rx #0: ch 32 seq 0 assert 1 len 68 ... RPC request: kept until stage 1d
```

Here the modem stops and waits (the same as the result of the first draft).

### 6.3 When 1d works

```
RPC #0 request: op 0x4005 (GET_EINT_ATTR), buffer index 0, 3 parameters
RPC #0 in[0] len 23: 4d 44 31 5f ... "MD1_SIM1_HOT_PLUG_EINT."
RPC #0 in[1] len 4: 0x00000017 (23)
RPC #0 in[2] len 4: 0x0000000N (N)
RPC EINT attr "MD1_SIM1_HOT_PLUG_EINT." len 23 (param 1 = 23) type N: ret 0 value V
RPC #0 answer: op 0xffff4005, 2 parameters, 40 bytes
q1 tx #0: ch 33 seq 0 assert 1 len 40 data 0x00000000 0x00000028 reserved 0x00000000 (tx read 0 write 56)
1d done: 1 kept RPC request(s) handled; ...
```

V is the value in the table of section 2.2 according to kind N (on MT6739 the order of the kinds was 6, 0, 5). The 40-byte reply is header 16 + op 4 + number of arguments 4 + (4 + 4) x 2, and 8 + 40 + 8 = 56 bytes go into the ring, so tx write becomes 56. After that, the SIM2 to SIM4 queries (`ret -11`) and the 0x400E DT query (`[0][0x0F x 68]`) are expected to come. Then an FS request on queue 4 (`q4 rx ... ch 14 ... FS request: queued`) comes, and if the modem waits, it is as expected. HS2 (`control: HS2, MD READY`) is likely to come after the FS reply.

### 6.4 After fs

`fs done: /dev/ccci_fs (0600), K packet(s) already queued`. When the daemon is started, a line `q4 tx #n: ch 15 ...` appears for each FS reply (when log_traffic=1), and it is a success if HS2 finally arrives.

### 6.5 After at

Before HS2 a write gives `-ENODEV`. After HS2, a write such as `printf 'ATI\r' > /dev/cosmo_md1_at` should show a `q5 tx` line and a `q5 rx ... ch 10` reply.

### 6.6 off

`/dev/ccci_fs removed` and `/dev/cosmo_md1_at removed` appear before the power-off log of the first draft, and the daemon should end with a `read` error.

### 6.7 Where to look when it does not work

| Symptom | Where to look |
|---|---|
| No `q1 tx` line | If `RPC #n: answer not sent (-5)`, `tx_ok` is off or there is an exception state. If `(-110)`, there was no room for 1 second. The `tx` and `md exception` lines of the status file |
| There is a `q1 tx` but the modem does not react | Whether `doorbell skipped` was printed (the BUSY bit does not clear). The AP_CCIF BUSY value in `dump`. Whether `q1 ... tx_wr` in status and tx read in smem become equal (if they become equal, the MD has read it) |
| `MD reports AP sequence error (ch 21)` | A problem with the seq or the assert bit. Section 1.2 item 9. For checking, an experiment of turning off bit 0 of MISC_INFO_CCCI in the runtime data is possible, but it is not included in this draft |
| `q1 tx: ring control corrupt` | The MD sees the tx area with a different layout. Re-examine the ring layout of the first draft |
| `ch N seq number out of order` | Receive seq mismatch (with the vendor, the MD asserts). Check for lost packets or a stopped queue |
| `MD exception handshake channels` or `control: MD exception message` | Modem exception. Transmit stops. Look at the boot stats and smem MDSS_DBG, and then off |
| `MD WDT interrupt` | Transmit stops. The module has to be reloaded after off (section 5 item 12) |
| `port queue full ... packet left in ring` | There is no reader of the device. Whether the fs stage was run and whether the daemon is running |
| `RPC #n: op 0x400f ... NOT answered` | Section 5 item 4. If it stopped here, the content of the answer for this op has to be found |

## 7. Out of scope (TODO)

Marked as TODO in the code. CLDMA and the net device (including the queue relocation of 0x400D), CCB, DHL, the MD logger port, audio, IMS, the exception handshake and dump (for channels 16 to 19 and control messages 4, 5, 6 and 8, only a log and stopping transmit), suspend, the battery voltage answer, status polling, the vcore handling after HS2, switching to the exception ring.

## 8. Corrections to earlier documents

1. PORTING-PLAN.md line 246 wrote the SIM hot plug EINT node as "unknown whether the dtbo fills it". dtbo fragment@66 fills `md1_sim1_hot_plug_eint` (interrupts <0 8>, debounce <0 100000>, src_pin <0 1> and so on, DTBO:2075-2087). Therefore on this board the vendor kernel does not answer -11 as on MT6739 but gives real values. Line 69 of the same document ("none" for both EINT and GPIO) is also not correct for this board. The seven GPIO names are also in dtbo fragment@48.
2. REVIEW.md line 160 wrote "since this draft does not answer status polling, the modem may raise an exception after some time". Status polling is the side the AP sends first, runs only while an MD logger is open (POLL:70-75), and it is also the AP that makes the MD assert when there is no response (POLL:80-88). If the AP does not poll, no exception arises on this path [inference: the MD-side behaviour could not be checked because there is no source].
3. The 1c item of NOTES.md wrote the RPC packet as "a string, then two 4-byte values". The second value is the name length (0x17), and the third value is the query kind, but the 1c log was cut at 64 bytes so it was not visible (the packet is 68 bytes). This draft logs the whole packet.
4. PORTING-PLAN.md line 77 wrote `/dev/ccci_fs` as mode 0660, registered at probe. This draft, as the assignment instructed, uses 0600 and registers it in the fs stage. The plan of starting the daemon first and letting it wait changes. Instead, the kernel queues FS packets from 1c on.
5. The transmit function of the prior-art driver (PA) does not put in a seq number, rings the doorbell without looking at the BUSY bit, and writes even when the free space equals the required size (mt6739-ccci.c:643-668). The vendor differs in all three (section 1.2 items 8, 9 and 17). This draft followed the vendor.
