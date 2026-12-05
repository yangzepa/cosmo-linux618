# cosmo-md1 third draft review (LK tag fallback, ADC answers, CLDMA, ccmni0)

Written on 2026-11-30. The subject is `cosmo-md1.c` alone in the same directory. `cosmo-md1.dtsi`, `Makefile` and the files under `ref/` were not changed. No device tree change is needed (it uses only the `cldma-ao`, `cldma-pdn` and `cldma` interrupt of the existing nodes, the `cldma-bclk` clock, and the `cldma-ao`/`cldma-pd` resets). Nothing was compiled and nothing was loaded onto the device. The line numbers below are for the new `cosmo-md1.c` (5722 lines).

## 0. Overview

### 0.1 Source abbreviations

The abbreviations of the first and second drafts (PLAT, SYS1, CREG, MODEM, HIFC, HIFI, PCFG, PROX, PRPC, PRPCH, COMH, CORE, DTBO and so on) are used unchanged. All vendor files are under `src-kernel-4.4/drivers/misc/mediatek/`.

| Abbreviation | File |
|---|---|
| CLD | eccci/hif/ccci_hif_cldma.c |
| CLDH | eccci/hif/ccci_hif_cldma.h |
| PNET | eccci/port/port_net.c |
| CCMNI | ccmni/ccmni.c |
| CCMH | ccmni/ccmni.h |
| ADC | auxadc/mtk_auxadc.c |
| ADCH | auxadc/mt6771/mtk_auxadc_hw.h |
| UTIL | ccci_util/ccci_util_lib_fo.c |
| FSM | eccci/fsm/ccci_fsm.c |
| MRE | `work/lte-prior-art/nixos-agm-m7/docs/MODEM-RE.md` |
| PCL | `work/lte-prior-art/nixos-agm-m7/docs/CLDMA.md` (summary of the CLDMA from the prior research) |
| IIO | mainline `drivers/iio/adc/mt6577_auxadc.c` (6.4 tree `src-linux-mt6771-affenull`) |

### 0.2 New module parameters

| Name | Default | Meaning |
|---|---|---|
| `cldma_early` | 0 | If 1, `cldma_reset` and `cldma_start` are done at the vendor positions inside 1b (SYS1:407, 412). The rings are allocated at the start of 1b before anything is written |
| `allow_net` | 0 | Allows the `net` stage |
| `cldma_dma_bits` | 36 | Width of the CLDMA DMA mask (32 to 36). It can only be set at load time (0444). See section 3 |
| `net_log_pkts` | 16 | After CLDMA starts, logs the first N packets in each direction |
| `adc_raw` | all -1 | Raw codes of AUXADC channels 0 to 15 (0 to 4095). -1 means "not provided". See section 5 |

### 0.3 New stage and order

| Command | Condition | What it does |
|---|---|---|
| `net` | `allow_net=1`, after 1d (fs and at may or may not be finished), HS2 received, no exception and no WDT | If CLDMA has not been started yet (`cldma_early=0`), allocates the rings, `cldma_reset`, `cldma_start`. Then registers `ccmni0` (raw IP). The interface is down and carrier is off |
| `off` | any time | First blocks ccmni0 transmit and unregisters it, then the power-off order of the second draft, and then CLDMA cleanup (wait, stop, hardware reset, release) at the vendor position (SYS1:549) |

`net` does not change `md->stage`. So the order `1d`, `net`, `fs`, `at` is allowed and so is the order `1d`, `fs`, `at`, `net`.

The reason `cldma_early` defaults to 0: the vendor resets and starts CLDMA right after releasing the MD, before HS1 (SYS1:404-412). On this device, however, the modem has already reached HS1 and HS2 without CLDMA (NOTES.md 1b, second run of fs). Not touching a path that already works is the least invasive, so the default is the late start (`net`), and `cldma_early=1` is used only when one wants to reproduce the vendor order exactly. Whether the modem accepts a late start is not yet known (section 7).

## 1. Places changed in existing code

The newly added functions and definitions do not mix with the existing paths. Below is every place changed inside code that was already working. Where it says "same", it means the behaviour is the same as before if the new parameters are not used.

| Lines | Location | What changed | Reason and effect |
|---|---|---|---|
| 13-31 | File header comment | Added the `net` stage, `lk_tags_live` and a CLDMA description. Replaced the sentence "No net device and no CLDMA queue is ever started" | Comment only |
| 68-75 | Source list | New abbreviations | Comment only |
| 79-128 | `#include` | Added build_bug, ctype, dma-mapping, firmware, if_arp, ip, ipv6, netdevice, rcupdate, skbuff, tcp, net/ipv6 | For the new code |
| 441-531 | Constants | LK firmware name, ADC, CLDMA registers and bits, number of queues, ccmni constants | New definitions only, no existing value changed |
| 566-590 | Module parameters | The five of section 0.2 | With the defaults the behaviour is the same as the existing one |
| 620 | Forward declaration | `struct md1_cldma;` | |
| 697-719 | End of `struct cosmo_md1` | LK source, CLDMA state, ccmni0 pointer and mapping fields | The positions of existing fields are unchanged |
| 2047 | Before RPC | Forward declaration of `md1_net_remap` | |
| 2255-2323 | RPC | ADC channel table and `md1_adc_channel_num`, `md1_adc_val`, `md1_adc_sum` (new functions) | T2 |
| 2325-2386 | `md1_rpc_gpio_adc` | Added `md` to the arguments. The ADC part is implemented exactly as the vendor (PRPC:420-443, 483-506). Before, for a "values only" request it only wrote `0 - count` | T2. If the ADC channel name is in the table or `adc_raw` is given, the answer differs from before. The GPIO part is unchanged |
| 2437-2449 | `md1_rpc_helper`, op 0x4003 | The table search result instead of `FS_FUNC_FAIL` | T2. The previous answer was always -5 |
| 2489-2500 | Same function, op 0x4007 | The result of `md1_adc_val`. 0x4006 (GPIO) is -1 as before | T2. If there is no value, the same -1 as before plus a loud error log |
| 2517 | Same function, op 0x4009 | Added `md` to the call arguments | |
| 2530-2536 | Same function, op 0x400d | Passes the mapping to `md1_net_remap` | The answer (0, 0) is the same as before (PRPC:945-951) |
| 2853-4132 | New section | The whole CLDMA and ccmni0 | New code |
| 4227-4231 | Start of `md1_power_off` | Calls `md1_net_teardown` | T4. If there is no net device there is nothing to do (it only restores the default mapping) |
| 4245-4249 | Same function, MTCMOS off failure path | Calls `md1_cldma_clear` | T4. If CLDMA was not allocated it returns immediately, so same as before |
| 4283-4284 | Same function, the SYS1:549 position | Calls `md1_cldma_clear` instead of a comment | Same position as the vendor. Same if there is no CLDMA |
| 4412, 4421-4430 | Start of `md1_stage_1b` | If `cldma_early`, allocates the rings. On failure returns without writing anything | Same if `cldma_early=0` |
| 4475-4487 | Same function, the SYS1:407/412 position | If `cldma_early`, `md1_cldma_reset` and `md1_cldma_start`. Otherwise only the warning text changed | Same (only the log text differs) |
| 5013-5085 | `md1_stage_net` (including the comment before it) | New stage | |
| 5142-5153 | `md1_stage_dump` | One CLDMA register line (read only, only when the clock is on) | Not read if the clock is off |
| 5218-5287 | New functions | `md1_lk_check`, `md1_lk_from_firmware` | T1 |
| 5326-5345 | `md1_parse_lk` | Copies the live block to `lk_live`, validates it, and on failure uses the firmware file. Logs the source | If the block is normal, the same result from the same data. However, a block without `smem_layout` now makes `tags_ok` false (before, it was true and only `have_smem_layout` was false). The result that 1a rejects is the same |
| 5432-5433 | `md1_run_write` | `net` command | |
| 5463-5466 | `md1_status_show` | Shows the LK source | |
| 5504-5531 | End of the same function | CLDMA and ccmni0 state. This part takes `md->lock` | While a stage is running (the HS1 wait of 1b is excluded because it releases the lock), `cat status` waits until that stage finishes. Before, it did not wait |
| 5626-5656 | `md1_probe` | `devm_ioremap` of the two CLDMA regions (no access), requests the `cldma` IRQ in the disabled state, sets the DMA mask. On failure only a warning and only the net path is blocked | The conditions under which probe fails do not increase |
| 5664-5669 | Same function | debugfs `lk_tags_live` (0400 blob) | T1 |
| 5686-5687 | `md1_remove` | `md1_net_teardown`, `md1_cldma_clear` (both idempotent) | T4 |

Not a single line was changed in the code of the power, PLL, reset, HS1, 1c, ring transmit and receive, fs and at paths. In RPC, only the ADC part of 0x4003, 0x4007 and 0x4009 and the side effect of 0x400d changed.

## 2. CLDMA register order and descriptors

AO is `cldma-ao` (0x10014000) and PD is `cldma-pdn` (0x1021b000). The register offsets are CREG:44-132. All accesses are 32-bit. The vendor's "dummy read" (reading the same register after writing it) is kept as well.

### 2.1 Reset (`md1_cldma_reset`, vendor `cldma_reset` 6293 branch)

| Step | Write | Value | Vendor |
|---|---|---|---|
| 0 | (already in 1a) INFRA 0x140/0x144 bit 6, 0x150/0x154 bit 2, 0xc00 bit 1 | reset controller | PLAT:74-110, SYS1:385 |
| 1 | Initialise the software sequence number | 0 | CLD:1696 |
| 2 | AO+0x418 `DL_MTU_SIZE` | 3584 | CLD:1718 |
| 3 | AO+0x400 `SO_CFG` | the value read OR 0x1 | CLD:1721-1722 |
| 4 | (addition) read only: log SO_CFG and DL_MTU | | Same meaning as the check at CLD:1781-1782 |

On 6293, SO_CFG bit 2, bit 6 and UL_CFG bit 6 are not written (CLD:1701-1716 is for 6292 and below only).

### 2.2 Start (`md1_cldma_start`, vendor `cldma_start` CLD:1726-1769)

| Step | Write | Value | Vendor |
|---|---|---|---|
| 1 | Enable IRQ | `enable_irq` | CLD:1733 |
| 2 | TX q=0..3: PD+0x000+4q | lower 32 bits of the first TGPD | CLD:1738-1739, CREG:189 |
| 3 | PD+0x010 `UL_START_ADDR_4MSB` | bits 35:32 in the nibble at position q*4 | CREG:190, 165-175 |
| 4 | AO+0x004+4q `UL_START_ADDR_BK` | same address | CLD:1740-1741, CREG:195 |
| 5 | AO+0x014 `UL_START_ADDR_BK_4MSB` | nibble | CREG:196 |
| 6 | AO+0x404 `SO_START_ADDR_0` | lower 32 bits of the first RGPD | CLD:1745-1746, CREG:201 |
| 7 | AO+0x40c `SO_START_ADDR_4MSB` | nibble 0 | CREG:202 |
| 8 | `wmb()` | | CLD:1749 |
| 9 | `txq_started = 0`, `txq_active |= 0xf` | software | CLD:1751-1752 |
| 10 | PD+0x404 `SO_START_CMD` | 0xf, read back | CLD:1753-1754 |
| 11 | `rxq_active |= 0xf` | software | CLD:1755 |
| 12 | PD+0x808 `L2TIMCR0` | 0xfff (unmask TX done, empty, error) | CLD:1758-1759 |
| 13 | Read AO+0x808, clear 0x7 and write it back, then AO+0x804 `L2RIMCR0` | 0x7 | CLD:1761-1762, CLD:124-141 (6293 ao_misc special case) |
| 14 | PD+0x820, 0x824, 0x848, 0x84c (unmask L3) | 0xffffffff | CLD:1764-1767 |
| 15 | (addition) read only: log SO_STATUS, UL_STATUS, L2TIMR0, L2RIMR0, SO_CFG | | |

The TX queues are not started here. They are started at the first transmit (2.3).

### 2.3 Transmit of one packet (`md1_cl_send`, vendor `md_cd_send_skb` CLD:2189-2383, `cldma_gpd_bd_handle_tx_request` CLD:2069-2137)

| Step | Action | Vendor |
|---|---|---|
| 1 | Inside the ring lock, check that the `tx_xmit` request is empty and budget > 0. If not, stop the net queue (TX_FULL), and if UL_STATUS bit q is 0 write PD+0x034 = 1<<q, `-EBUSY` | CLD:2243-2248, 2306-2358 |
| 2 | Increase the sequence number (channel 22, or ACK channel 64), assert bit 1 | CLD:2249, HIFI:93-108 |
| 3 | Map the data `DMA_TO_DEVICE` (on failure, drop it. The vendor reduces the budget and then ignores the failure) | CLD:2108-2113 |
| 4 | TBD: data pointer (lower 32 bits and msb nibble), len, dbg 1, EOL 1 | CLD:2105-2121 |
| 5 | TGPD: len (psn 0), netif = ccmni number (data[0]), dbg 1 | CLD:2122-2128 |
| 6 | After `dma_wmb()`, inside `cl_lock`, HWO 1 if `txq_active` | CLD:2129-2133 |
| 7 | Advance `tx_xmit` | CLD:2255 |
| 8 | If first time, PD+0x030 `UL_START_CMD` = 0xf and read back; afterwards, if UL_STATUS bit q is 0, PD+0x034 `UL_RESUME_CMD` = 1<<q, and read 0x034 back | CLD:2268-2292 |

Transmit completion (`md1_cl_tx_work`, `md1_cl_tx_collect`, vendor CLD:789-897, 1032-1095): collects in order the TGPDs whose HWO is 0 and which have an skb, unmaps and frees them, wakes the net queue if the budget exceeds 1/8 of the ring length (CLD:841-844), and does a RESUME if the immediately preceding TGPD still has HWO 1 and UL_STATUS bit q is 0. Finally, if PD+0x860 `IP_BUSY` is not 0, it writes the value read back (CLD:885-893). Then it reads PD+0x800, handles empty if an empty bit is set, and if a done bit is set it clears only that bit and runs again after 1 jiffy (CLD:1066-1072); if none is set, it unmasks with PD+0x808 = done|empty bits (CLD:1074-1083).

### 2.4 Receive (`md1_cl_rx_collect`, vendor `cldma_gpd_rx_collect` CLD:464-730)

| Step | Action | Vendor |
|---|---|---|
| 1 | If the `tr_done` RGPD has HWO 0 and a buffer, process it; otherwise finish | CLD:509-514 |
| 2 | Allocate a new 3584-byte skb and map it `DMA_FROM_DEVICE`. On failure return LOW_MEMORY (retry after 10 ms) | CLD:516-521, 609-620 |
| 3 | Unmap the old buffer, length = RGPD `data_buff_len`, pass it up | CLD:526-584 |
| 4 | Fill the same slot with the new buffer: data pointer, len 0, `dma_wmb()`, flags 0x81 | CLD:607-629 |
| 5 | If AO+0x414 `SO_STATUS` bit 0 is 0, PD+0x408 `SO_RESUME_CMD` = 1 and read back | CLD:650-657 |
| 6 | Break off every 512 packets or 2 jiffies and reschedule | CLD:663-669, 2394-2395 |
| 7 | At the end check resume once more, gather PD+0x830, and if done write PD+0x830 = bit 8, bit 0 in that order, clean up PD+0x860 and start again from the beginning | CLD:679-708 |
| 8 | When fully emptied, L2RIMCR0 = 0x3 in the AO misc manner (unmask) | CLD:2401-2404 |

The vendor handles RX q0 in a hi tasklet (CLD:1298-1311). Here it is a delayed work on an ordered workqueue (`cosmo-md1-cldma`, WQ_HIGHPRI). This is as the assignment instruction ("work item with a budget") says.

### 2.5 Interrupt (`md1_cl_isr`, vendor `cldma_irq_work_cb` CLD:1312-1430)

| Step | Action | Vendor |
|---|---|---|
| 1 | Read PD+0x800 `L2TISAR0`, PD+0x830 `L2RISAR0`, PD+0x804 `L2TIMR0`, AO+0x800 `L2RIMR0` | CLD:1318-1321 |
| 2 | TX = status AND NOT mask. RX = gather(status) AND NOT mask, the value to write is the scatter | CLD:1331-1336, 435-460 |
| 3 | For error bits, log PD+0x810/0x814 or PD+0x838/0x83c and UL_ERROR/SO_ERROR (rate limited) | CLD:1342-1349 |
| 4 | If there is TX, PD+0x800 = the TX value. For each queue with done, PD+0x80c = done|empty bits (mask), schedule the TX work after 1 jiffy. If empty, handle empty | CLD:1372-1404 |
| 5 | If there is RX, PD+0x830 = the scatter value, PD+0x860 = the value read. If done or empty, L2RIMSR0 = 0x3 (mask) in the AO misc manner, read back, schedule the RX work | CLD:1407-1428 |
| 6 | (addition) If 1000 interrupts in a row have no unmasked status at all, turn the line off and log an error | Storm prevention. The same method as the CCIF of the second draft |

Empty handling (`md1_cl_tx_empty`, CLD:990-1030): PD+0x800 = 1<<(q+4); if there is a TGPD waiting, RESUME; if there is none, UL_STATUS bit q is 0 and IP_BUSY is not 0, write IP_BUSY back.

### 2.6 Stop and cleanup (`md1_cldma_stop`, `md1_cldma_clear`)

| Step | Action | Vendor |
|---|---|---|
| 1 | (take the net device down first, the off row of section 1.1) | FSM:339 WAITING_TO_STOP |
| 2 | Power the MD off (existing code) | SYS1:546 |
| 3 | At most 5 times, at 20 ms intervals, check that AO+0x414 & 0xf == 0 and PD+0x860 == 0 | CLD:2001-2014 (msleep instead of mdelay) |
| 4 | `running = 0`, clear `txq_active`, PD+0x038 `UL_STOP_CMD` = 0xf and read back | CLD:1471-1474 (6293 does not wait for the status, CLD:1475-1477) |
| 5 | Clear `rxq_active`, PD+0x40c `SO_STOP_CMD` = 0xf and read back | CLD:1502-1508 |
| 6 | PD+0x800, 0x830, 0x810, 0x838, 0x814, 0x83c = 0xffffffff | CLD:1534-1543 |
| 7 | PD+0x80c = ~0, AO misc L2RIMSR0 = ~0, PD+0x828, 0x850, 0x82c, 0x854 = ~0 | CLD:1545-1554 |
| 8 | `disable_irq` (synchronous), cancel the RX and TX works (synchronous) | CLD:1562-1571 |
| 9 | (addition) read UL_STATUS, SO_STATUS and log them | |
| 10 | Hardware reset (existing `md1_cldma_hw_reset`, INFRA 0x140/0x144, 0x150/0x154, 0xc00) | CLD:2064 = PLAT:74-110 |
| 11 | After the reset, read the state again and log it. If the reset failed and a queue is still active, do not release the rings and leave them deliberately (a leak) | addition |
| 12 | Unmap the TX skbs and RX buffers, release the descriptors and structures | The vendor does not release them and reuses them at the next boot. Here they are released at power-off |

This order is the same in the normal path of `off` (the SYS1:549 position), in the MTCMOS off failure path, in the 1a/1b failure paths (all go through `md1_power_off`), in module removal and in `shutdown`. If CLDMA has been started and the clock is off (which does not happen in the normal flow), it does not touch the registers, only turns off the IRQ and the works, and leaves the memory. It was arranged so that on no path does the hardware write into released memory.

### 2.7 Descriptor layout (all 16 bytes, little endian)

TGPD (CLDH:252-265)

| Byte | Field | Value |
|---|---|---|
| 0 | flags | bit 0 HWO, bit 1 BDP, bit 7 IOC. Initial value 0x82 (CLD:1170) |
| 1 | non_used | the old checksum position. On 6293 it is debug: 1 waiting to send, 2 completed (CLDH:254, CLD:823, 2128) |
| 2 | msb | [3:0] data/BD pointer bits 35:32, [7:4] next pointer bits 35:32 (CLD:143-168) |
| 3 | netif | ccmni number (5 bits) = ccci_header data[0] (CLD:2126) |
| 4-7 | next_gpd_ptr | lower 32 bits |
| 8-11 | data_buff_bd_ptr | lower 32 bits of the first TBD address (when BDP is 1) |
| 12-13 | data_buff_len | packet length. The vendor writes it as 32 bits, so psn becomes 0 (CLD:2124) |
| 14-15 | psn | 0 |

RGPD (CLDH:267-280): 0 flags (0x81 = IOC|HWO, CLD:1126), 1 non_used, 2-3 data_allow_len (3584, CLD:1125), 4-7 next, 8-11 data, 12-13 data_buff_len (written by the hardware), 14 msb, 15 reserved.

TBD (CLDH:282-295): 0 bd_flags (bit 0 EOL), 1 debug (1/2), 2 msb, 3 reserved, 4-7 next_bd_ptr, 8-11 data_buff_ptr, 12-13 data_buff_len.

Checksum: there is no code on the 6293 path that computes a GPD or BD checksum. Byte 1 is used only as a debug marker. The hardware does not do the network checksum either, so RX is `CHECKSUM_NONE` (CCMNI:1115).

Ring configuration (6293, CLD:67-91, CLDH:32-38): TX 4 queues x 256 TGPD, each TGPD with 1 TBD (the vendor chains `MAX_SKB_FRAGS + 2`, but with a linear skb only the first is used and EOL is set on it, CLD:1180-1193, 2092-2121). RX 1 queue x 512 RGPD, buffer 3584 bytes. The ring is a closed loop and the last next points to the first. The descriptors are placed in one block of coherent DMA memory at 16-byte intervals (vendor `dma_pool` with 16-byte alignment, CLD:2519-2520). The TX net device does not enable SG and uses `skb_linearize`. The vendor enables SG with `mediatek,cldma_capability = <6>` (DTS:1292, TXBUSY_STOP|SGIO). This difference is only a matter of performance.

## 3. DMA mask

Decision: default 36 bits (`cldma_dma_bits=36`), can be lowered to 32 with the parameter.

Grounds

| Ground | Location |
|---|---|
| The vendor gives this platform's device a 36-bit mask | SYS1:1178-1179 `cldma_dmamask = DMA_BIT_MASK(36)`, SYS1:1216-1217 |
| Each start address has a 4-bit upper address register, one nibble per queue | CREG:49, 60, 73, 78, 89, 165-203 |
| Bits 35:32 are written in the msb byte of the GPD/BD | CLD:143-251 (`CONFIG_ARCH_DMA_ADDR_T_64BIT`, always on for arm64) |
| The shipped kernel (same SoC, same 6 GB device) does data communication with this setting | The code above is the Cosmo 4.4 kernel itself |

Counter-grounds and risk: on 6292 and below, using 36-bit addresses requires turning on bit 6 of UL_CFG and SO_CFG (CLD:1708-1713), and the 6293 branch does not write this bit. Whether the 6293 hardware always writes the upper nibble without this bit cannot be settled from the source alone. The fact that the shipped kernel worked with 6 GB is the only ground. If this is wrong, DMA to a buffer above 4 GB would be written to an alias address below 4 GB and could corrupt arbitrary kernel memory. Therefore for the first experiment it is recommended to load with `cldma_dma_bits=32`. In that case the DMA API allocates coherent memory below 4 GB and bounces streaming mappings through swiotlb, so the upper nibble is always 0 and it is safe regardless of how the hardware interprets it. The cost is only copying. The 36-bit verification comes after that (whether normal communication works when the ring addresses in `status` and in the `CLDMA: rings allocated` log are above 4 GB).

Whether 36 bits is enough: if the 6 GB of RAM starts at 0x40000000, its end is 0x1_c000_0000, far below 2^36 (0x10_0000_0000). Check the actual layout in the System RAM lines of `/proc/iomem` (this was not checked).

Memory lifetime: the descriptors use `dma_alloc_coherent` and the buffers use `dma_map_single`. Release happens in `md1_cldma_clear` only after the stop commands, the synchronous IRQ disable, the synchronous work cancel and the hardware reset are all done. The defects of the prior-art driver (PORTING-PLAN A.4 item 1 "if the module is unloaded, DMA goes to released memory", item 16 "fixed 32-bit mask and msb 0") were avoided in this way.

## 4. Queues and channels

| Item | Value | Ground |
|---|---|---|
| Number of TX queues / number of RX queues | 4 / 1 | CLDH:32-38 |
| Net queue mask | TX 0xf, RX 0x1, all net queues | CLD:84-91 |
| ccmni0 RX channel / TX channel / DL ACK channel | 20 / 22 / 64 (used only inside the software) | CORE:224, 226, 263, PNET:46-53 |
| ccmni0 TX queue / ACK TX queue / RX queue | 0 / 1 / 0 | PCFG:37-39, 54 |
| ACK decision | TCP, no SYN/FIN/RST, no payload, IP total length 112 or less | CCMNI:94-131, 335-348, PNET:53, 311 |
| Net device TX queues | 2 (0 normal, 1 ACK) | CCMH:200-201, CCMNI:916 |
| RX distribution | Finds the ccmni number from lhif_header.netif (lower 5 bits of byte 3). Not the channel number | CLD:558-562, PROX:905-910, COMH:85-92 |
| TX header | The vendor attaches the 16-byte ccci_header (PNET:264-269), but the 6293 HIF strips it and sends only data[0] as the TGPD netif (CLD:2082-2085, 2125-2127). Only the IP packet goes to the hardware | |
| Sequence number | Applies `ccci_md_inc_tx_seq_num` with a separate array for CLDMA (channel 22/64, assert bit 1). Because the header is stripped, the modem does not see it. The RX sequence check is not done on 6293 | CLD:2249, HIFI:93-108, CLD:602-605 |
| RPC 0x400d `{net_if, lhif_q}` | lhif_q 2 (`LHIF_HWQ_AP_UL_Q0`): TX 0, ACK 1. lhif_q 3 (`LHIF_HWQ_AP_UL_Q1`, IMS): TX 3, ACK 3. Anything else only an error log. The answer is always 0, 0 | PRPC:509-534, 925-951, PRPCH:90-98 |

According to MRE:338, after PDN activation the modem sends `{net_if 0, lhif_q 2}`. This is the same as the default (TX 0, ACK 1). A packet that arrives with a netif other than ccmni0 is dropped with a log (TODO, outside the assignment scope).

Net device format: `ccmni%d` (usually ccmni0), `ARPHRD_RAWIP`, `IFF_POINTOPOINT | IFF_NOARP`, no header, MTU 1500, maximum 1500 (CCMH:47, CCMNI:545-555), `tx_queue_len` 1000 (CCMH:48). The vendor ccmni makes an Ethernet device with the header operations emptied and writes a fake Ethernet header in front on every RX (CCMNI:65-92, 835-878, 1080-1105). That is because the vendor user space expects the Ethernet format. Leaving it as header-less raw IP like mainline WWAN drivers needs no ARP and no fake MAC, and packets pass as they are. That is why raw IP was chosen. The protocol is decided by the version nibble of the first byte (IPv6 if 0x6, otherwise IPv4, CCMNI:1102-1113).

Transmit policy: at registration, carrier off and down. Only when user space does `ip link set ccmni0 up` are carrier on and the queue started (CCMNI:350-383). Before HS2, after an exception, after a WDT and during `off`, packets are dropped (the vendor returns BUSY at these times and creates a retry loop, but dropping is safer). When the ring is full, the corresponding net queue is stopped inside the ring lock and `NETDEV_TX_BUSY` is returned, and it is woken in the completion handling inside the same lock. Caution: when the interface is brought up, the kernel itself creates an IPv6 link-local address and sends RS/MLD. To send nothing to the modem, do `sysctl -w net.ipv6.conf.ccmni0.disable_ipv6=1` before bringing it up, and make sure NetworkManager or systemd-networkd does not manage this device.

## 5. ADC answers and the values user space should provide

Channel table (vendor `g_adc_info[]`, in the order of ADC:1761-1852, ADC_CHANNEL_MAX 16 = ADCH:47). This device's overlay (DTBO:1542-1548) has three properties, and the default DTS has no `mediatek,adc_channel` node.

| No. | Name | Channel | Source |
|---|---|---|---|
| 0 | `ADC_RFTMP` | 0 | DTBO:1544 `mediatek,temperature0`, ADC:1763-1768 |
| 1 | `ADC_APTMP` | 1 | DTBO:1545 `mediatek,temperature1`, ADC:1770-1775 |
| 2 | `ADC_FDD_Rf_Params_Dynamic_Custom` | 2 | DTBO:1546, ADC:1777-1786 |
| 3-15 | empty name | 0 | static 0 initialisation |

The name search is, as in the vendor, `strncmp(request, table name, request length)` and returns the first matching entry (ADC:517-535). So if the request length is 0 it gives entry 0, and sending only the front part of a name also matches. If the request starts with a NUL byte it matches the empty-name entry (channel 0). All of this is the same as the vendor.

RPC answers

| op | Vendor behaviour | This driver |
|---|---|---|
| 0x4003 GET_ADC_NUM | `get_md_adc_info(name, len)`, -5 if negative. Both answer slots have the same value (PRPC:592-608) | Table search. -5 if not found |
| 0x4007 GET_ADC_VAL | `get_md_adc_val(num)` once (PRPC:818-831) | `adc_raw[num]`. If absent or outside 0..4095, -1 and `dev_err`. If num is 16 or more, -1 (the vendor reads outside the array) |
| 0x4009 GET_GPIO_ADC, ADC part | With both PIN and VALUE: finds the channel by name and, if found, adcChNum and the sum of adcChMeasCount reads. PIN only: the channel. VALUE only: the sum using the adcChNum of the request (PRPC:420-443, 483-506). The output initial value is filled with 0x0f (PRPC:864, 878) | Same. The sum is `value x count` (u32, the remainder modulo 2^32). It does not repeat count times |

Unit of the value: what `get_md_adc_val` returns is the `*rawdata` of `IMM_GetOneChannelValue`, that is, a single 12-bit raw code of the AUXADC data register (ADC:347-350, PRPC:82-90). Calibration (cali) goes only into `data[]` and not into the raw value (ADC:351). It is not millivolts. 0x4009 is the sum of this raw code added as many times as the modem specifies. If there is no driver, the vendor returns -1 (PRPC:84-90).

What user space has to do: mainline `mt6577_auxadc` (auxadc@11001000, `mediatek,mt8183-auxadc`) does not export the raw value and produces only `in_voltageN_input` (the processed value). The processed value is `raw x 1500 / 4096` rounded down, in millivolts (IIO:91-92, 193-207; mt8183 is mt8173 compatible, so it reads as without calibration, to be checked again on 6.18). Therefore for each channel N

```
mv=$(cat /sys/bus/iio/devices/iio:deviceX/in_voltageN_input)
raw=$(( (mv * 4096 + 1499) / 1500 ))     # round up, error within about 2.7 codes
```

restore the raw code, and before 1c (since the modem receives RPC at 1d, at the latest before 1d)

```
echo <raw0>,<raw1>,<raw2> > /sys/module/cosmo_md1/parameters/adc_raw
```

is written. `iio:deviceX` is the device whose `name` file says auxadc. Channel 0 appears to be the RF temperature NTC, 1 the AP temperature, and 2 the voltage for RF parameter selection (an estimate from the names, not confirmed against the schematic). In the records so far (md1-fs2.txt and others) the modem has not yet asked for 0x4003/0x4007/0x4009. It may ask once the radio is turned on.

## 6. AT sequence for the first data bearer (as in MRE)

MRE is a record of the same 6293 generation (MT6739, MOLY.LR12A.R2.MP.V96.6) and this device is MOLY.LR12A.R3.MP.V145.3. The commands themselves are carried over as they are from MRE:332-338 (the order captured from the LineageOS RIL) and MRE:347 (the ModemManager order). The APN `internet` is the value of the carrier there, so it has to be changed to the value that fits this device's SIM.

| Step | Command | Description in MRE | Whether it transmits over the air |
|---|---|---|---|
| 1 | `ATE0` | Echo off (MRE:347) | No |
| 2 | `AT+CMEE=1` | Error number format (MRE:347) | No |
| 3 | `AT+CPIN?`, `AT+CFUN?`, `AT+ERAT?`, `AT+ESIMS?`, `AT+CEREG?`, `AT+CGREG?`, `AT+COPS?`, `AT+CGATT?` | Queries | No (queries only) |
| 4 | `AT+EBOOT=0` | Sent by ModemManager. Its meaning is not in MRE (MRE:347) | Unknown. It need not be sent (it is not in the LineageOS RIL order) |
| 5 | `AT+EFUN=0` | "SIM on" (MRE:347) | According to MRE, SIM power only |
| 6 | `AT+CFUN=1` | Radio on. SIM READY and network registration (MRE:324, 347) | **On. Transmission starts from here** |
| 7 | `AT+EIFCONFIG=3`, `AT+EIAREG=1`, `AT+EDALLOW=1` | Data settings. Sent right after CFUN=1 (MRE:332, 355). `AT+EIAREG=1` is harmless even if CME 100 appears (MRE:347). There is a record in which `AT+EDALLOW=1` in GSM state stalled the AT channel once (MRE:348) | Settings. But EDALLOW allows data, so it affects the registration state |
| 8 | `AT+CGATT=1` | LTE packet attach (MRE:347). Without CLDMA, the modem died at errc_chm_main.c:8554 on this command (MRE:326); when CLDMA is run, the attach succeeds (MRE:330). Two records of the AT channel stalling in GSM state (MRE:348) (translator's note: the original wording, a number followed by the Korean counter for occurrences, can mean twice or number 2; read here as twice) | **Transmits (attach procedure)** |
| 9 | `AT+EAPNSET="internet",1,"internet","internet"` and the second `+EAPNSET` of MRE:333 | APN table. If it is already in this device's NVRAM, `CME ERROR: 5841` (MRE:348) | Settings |
| 10 | `AT+EIAAPN="internet",0` | Initial attach APN (MRE:334) | Settings (if attached it may trigger a reattach; there is no record in MRE) |
| 11 | `AT+EAPNACT=1,"internet","default",0` | PDN activation. `+EIF: 100, ifup, 1, <ipv4>, 0`, `+EIF: 100, mtu, 1500`, `+CGEV: ME PDN ACT 0` (MRE:335) | **Transmits (PDN activation)**. RPC 0x400d comes after this (MRE:338) |
| 12 | `AT+EPDN=0,"ifst",20` | `+EPDN: 0, "new", 1, 100, 1500, 1, "<ipv4>"` (MRE:336) | Close to a query |
| 13 | `AT+EIF=100,"ifst","up",1` | Interface confirmation. Before this, the modem accepts upstream but does not send downstream (MRE:337, 339) | Settings |
| 14 | Host: `ip addr add <ipv4>/32 dev ccmni0`, `ip link set ccmni0 up`, route | (MRE:340) | From here the AP sends data |

Also see: the record in which `AT+EAPNACT` fails without steps 1 to 3 (MRE:339) (translator's note: the original phrase is elliptical: it reads literally as "before 6, from 1 to 3, without the steps", and is translated here as "without steps 1 to 3"; what the "before 6" part refers to is not clear), the fact that with `AT+EGTYPE=1` the attach is automatic about 15 seconds after CFUN=1 (MRE:356), and for turning the radio off `AT+CFUN=4` (SIM kept, MRE:357) and `AT+CFUN=0` (SIM also off). The commands that turn the radio on are 6 (`+CFUN=1`), 8 (`+CGATT=1`) and 11 (`+EAPNACT`), and `+EGTYPE=1` turns on automatic attach at the next CFUN=1. The rest are queries or settings. The interface id 100 is n=1 and ccmni0 in "100 x n + ccmni number" (MRE:338).

Recommended timing: send step 6 and later only when CLDMA is running through the `net` stage (or `cldma_early=1`) and `rxq0` and `CLDMA: ... started running` are visible in `status`. The incident of MRE:326 is the case where 8 was sent without CLDMA.

## 7. What is not certain

1. Whether the modem accepts a late CLDMA start (`net`). The vendor always starts it before HS1. If it does not accept it, use the vendor order with `cldma_early=1` (in that case the first thing to check is whether HS1 arrives in 1b as before).
2. Whether the 6293 hardware writes the upper 4 bits without SO_CFG/UL_CFG bit 6 (section 3). Before this is confirmed, `cldma_dma_bits=32` is recommended.
3. When the modem empties the ACK queue (TX q1) and the IMS queue (q3). The vendor record (PCL section 4 [L]) shows use of q0 and q1.
4. Using only one TBD in TX. The vendor 6293 always uses the BD method and here too the BD method is used, but with 1 BD. The prior research recorded that it also worked with a plain TGPD without BD (MRE:330, PCL 3.4).
5. The meaning of each bit of `IP_BUSY` (PD+0x860) and the meaning of the L3 status bits are not in the source (same as PCL 7.4).
6. The interrupt line is level high, but the L3 error status is not cleared in the ISR (same as the vendor). If the error stays asserted, the storm prevention may turn the line off.
7. The RX work is run together with TX completion in one ordered workqueue. The vendor uses a hi tasklet and per-queue workqueues. The throughput may be lower.
8. In `md1_cl_send`, TX start/resume is done with registers inside `cl_lock`. The lock scope is the same as the vendor, but because net transmit runs in softirq, latency may arise.
9. ADC: the error when restoring the raw code from the mainline IIO processed value (at most about 3 codes). The actual use of channel 2. Whether `mt6577_auxadc` on 6.18 applies calibration on mt8183 (if it does, the restored value differs slightly from the vendor raw value).
10. The LK tag validation rules are the ones this document set (the vendor does not validate). The case in which a live block passes validation by chance after the modem has run was not considered. The firmware dump is the stage 0 value of this device, so it must not be used on another device or after LK has changed.
11. 6.18 API: `DEV_STATS_INC/ADD`, `alloc_netdev_mqs`, `ndo_select_queue` (sb_dev argument), `netif_rx` (allowed in process context), `debugfs_create_blob`, `request_firmware_direct`, `platform_get_irq_byname_optional` were checked only on the 6.4 tree. It was not compiled.
12. Because `md1_status_show` now takes `md->lock`, `cat status` waits while a stage is running.
13. When the interface is brought up, the kernel sends IPv6 packets by itself (section 4). This too happens only "after user space brings it up", so the assignment condition is kept, but if unwanted, use `disable_ipv6`.

## 8. What to look for in the device log

### probe

- `CLDMA: AO/PDN mapped, IRQ <n> (disabled), DMA mask 36 bits` (or 32). If it is absent, the warning before it says the reason. Only the net path is blocked and the rest is as before.
- Right after boot: `LK tags: using the live block`. When reloaded after the modem has run once: `LK tags (live block): tag <i> ... does not validate` followed by `LK tags: using the firmware file cosmo-md1-lk-tags.bin ...`. If both fail it is `neither the live block nor /lib/firmware/... is usable` and 1a refuses. The firmware file is made by copying `device-info/lte-stage0/lk-ccci-tags.bin` (3016 bytes) to `/lib/firmware/cosmo-md1-lk-tags.bin`. A new dump is obtained right after boot with `cat /sys/kernel/debug/cosmo-md1/lk_tags_live > file`.

### 1b (differs only when `cldma_early=1`)

- `CLDMA: rings allocated: 4 TX queues x 256 TGPD+TBD, RX q0 512 RGPD x 3584 bytes; TX ring q0 at <address>, RX ring at <address>`
- `W CLDMA_AO+0x418 = 0x00000e00 [CLD:1718]`, `CLDMA reset: SO_CFG 0x...1` (bit 0 must be 1)
- The start writes, and then `CLDMA started: SO_STATUS 0x1 UL_STATUS 0x0 L2TIMR0 0x...000 L2RIMR0 0x...0 SO_CFG 0x...1`. If SO_STATUS bit 0 is 0, the RX queue has not come up. In that case look at `SO_CUR`, `SO_ERR`, `DMA_ERR` of `dump` and the 4MSB line (`CLDMA 4MSB: ...`).
- After that HS1 must arrive as before (NOTES.md 1b: around 55 ms). If it does not arrive, CLDMA is a candidate cause, so go back to `cldma_early=0`.

### net

- `net: CLDMA reset and started late ...` (for a late start), the same start logs as above, `net done: ccmni0 registered (raw IP, MTU 1500, TX q0 / ACK q1, down)`.
- At this point there may be no reaction on the modem side. `CLDMA: hw ok, ... started running, active tx 0xf rx 0xf, irqs 0` in `status`.
- Failures: `allow_net is 0`, `needs 1d done, HS2 seen`, `rings not available`.

### After turning on the radio and the bearer with AT

- `RPC LHIF mapping: net_if 0 lhif_q 2` and `remap port ccmni0 Tx to cldma0, ACK to cldma1`.
- `CLDMA rx: len <n> lhif <4 bytes> (pdcp .. flow .. f .. netif 0 nw_type ..) <first part of the IP header>`. If netif is not 0, `has no ccmni port in this draft: dropped`.
- `ccmni0 up`, then at the first transmit `CLDMA: first TX, UL_START_CMD = 0xf`, `CLDMA tx q0: netif 0 len ...`.
- Bad signs: `CLDMA Tx error` or `CLDMA Rx error` (the L3 value is recorded), `CLDMA: interrupt storm`, `bad length`, `out of memory`. On the modem side, an exception message on the control channel, an MD WDT, or CCIF channel 20 (peer wakeup) pouring in (this driver does not log channel 20 separately, so it is judged by whether the ccif1 count in `/proc/interrupts` grows quickly, MRE:326). If a memory anomaly (random oops) appears, turn it off immediately and try again with `cldma_dma_bits=32`.
- Whether `txq0 budget` in `status` falls from 256 and comes back, whether `freed` follows `sent`, whether `rx` grows.

### off and module removal

- `ccmni0 (ccmni0) unregistered` comes first.
- After the existing power-off log, `CLDMA clear: RX status 0x0 IP_BUSY 0x0 after 0 wait(s)` (if the wait was 5 times, the vendor wording "wait md tx done failed" is appended), the stop writes, `CLDMA stopped: UL_STATUS 0x0 SO_STATUS 0x0`, `CLDMA after hardware reset (0): UL_STATUS 0x0 SO_STATUS 0x0`, `CLDMA: freeing rings (...)`.
- If `rings LEFT ALLOCATED (leaked)` is seen, it means it could not be sure the hardware had stopped and the memory was deliberately left. Reboot.
- `off` during traffic: releasing the net device finishes after waiting for the transmit in progress, RX is dropped as `nodev`, and then it stops in the order above.

## 9. What was wrong or out of date in earlier documents

- The comments in `cosmo-md1.dtsi`, "AP_CLDMA_AO ... not used by the draft" and "CLDMA, not requested", are no longer correct. The device tree is already on the device, so it was not corrected.
- Lines 6-7 of `cosmo-md1.c`, "1d, fs and at have never been compiled or loaded", do not match NOTES.md (the run records of 1d, fs, at). It is a comment unrelated to behaviour, so it was left as it is.
- "TX with the CCCI header the vendor puts in front" and "RX demux by channel" in the assignment description do not apply to the 6293 CLDMA. The header is stripped in the HIF (CLD:2082-2085, 2159-2161) and only the netif goes into the TGPD, and RX is divided by the netif of lhif_header (CLD:558-562, PROX:905-910). On 6293 the CLDMA RX sequence check is not done (CLD:602-605).
- "4GB-mode bits" in the assignment description: there is no such bit write on the 6293 path (section 3).
- The RPC 0x400d comment "TODO (CLDMA, out of scope)" in the second draft code and "if HS1 never comes, this is suspect one" in 1b have been resolved.
