// SPDX-License-Identifier: GPL-2.0-only
/*
 * cosmo-md1: staged power-on and first handshake of the MT6771 integrated
 * modem (MD1, modem generation 6293) on the Planet Cosmo Communicator.
 *
 * Copyright (C) 2026 Zepa Yang <https://github.com/yangzepa>
 *
 * EXPERIMENTAL, out of tree. In daily use on one unit since 2026-12-01 with
 * KT (Korea): LTE data, SMS and MMS through ModemManager, circuit-switched
 * calls with the audio daemon, and the modem kept running across system
 * sleep (resume_noirq restores the CLDMA registers deep sleep drops). Since
 * 2026-12-07 also the IMS ports and the IMS net device (ims0) that the
 * vendor's IMS daemons need for VoLTE; see modem/docs/VOLTE.md. The
 * stages are driven by rootfs/usr/local/sbin/cosmo-lte; see modem/README.md.
 * Written from the MediaTek 4.4 vendor sources (references below), with
 * itsvic-dev's mt6739-ccci.c as prior art ("PA").
 *
 * Nothing happens at load except mapping registers, parsing the LK tag
 * block from /chosen and printing state. Each stage is run explicitly:
 *
 *   echo dump > /sys/kernel/debug/cosmo-md1/run   read-only state dump
 *   echo 1a   > /sys/kernel/debug/cosmo-md1/run   clocks, resets, MTCMOS on
 *   echo 1b   > /sys/kernel/debug/cosmo-md1/run   PLL, release MD, wait HS1
 *   echo 1c   > /sys/kernel/debug/cosmo-md1/run   answer HS1 (runtime data)
 *   echo 1d   > /sys/kernel/debug/cosmo-md1/run   answer RPC (port_rpc.c), log HS2
 *   echo fs   > /sys/kernel/debug/cosmo-md1/run   /dev/ccci_fs (needs allow_fs=1)
 *   echo at   > /sys/kernel/debug/cosmo-md1/run   /dev/cosmo_md1_at (needs allow_at=1)
 *   echo net  > /sys/kernel/debug/cosmo-md1/run   CLDMA (if not started in 1b) + ccmni0
 *                                                 (needs allow_net=1, after 1d and HS2)
 *   echo aud  > /sys/kernel/debug/cosmo-md1/run   /dev/ccci_aud, speech control for the
 *                                                 audio daemon (SPEECH-PROTOCOL.md): RX ch 4,
 *                                                 TX ch 5, ring q0, user header, 0600. Needs
 *                                                 allow_aud=1 already set when 1c runs (the
 *                                                 port object, and so ch 4 queueing, exists
 *                                                 only then), and 1d done with HS2 seen. Like
 *                                                 "net" it does not change the stage, so it
 *                                                 may run before or after fs/at. q0 is shared
 *                                                 with control/system messages, so a full ch 4
 *                                                 queue drops the new packet instead of
 *                                                 leaving it in the ring (deviation, see
 *                                                 md1_port_full).
 *   echo off  > /sys/kernel/debug/cosmo-md1/run   vendor power-down, tears down all
 *   cat /sys/kernel/debug/cosmo-md1/status
 *   /sys/kernel/debug/cosmo-md1/lk_tags_live      probe-time copy of the live LK tag block
 *
 * A stage refuses to run unless the previous one completed. Any failure
 * inside 1a/1b runs "off" from the point reached. CLDMA (the network HIF)
 * starts either inside 1b at the vendor position (module parameter
 * cldma_early=1) or in stage "net"; ccmni0 is registered only by "net" and
 * stays down until userspace brings it up (REVIEW3.md). Until 1d nothing is sent to the modem after
 * the runtime data: from 1c on, RPC requests are logged and kept for 1d,
 * FS and AT packets are queued (bounded) for their character devices, the
 * rest is logged. Ring TX, 1d, fs and at are described in REVIEW2.md.
 *
 * Vendor sources (gemian cosmo 4.4 tree, drivers/misc/mediatek/ unless noted).
 * Comments cite them as TAG:line.
 *   PLAT  eccci/mt6771/md_sys1_platform.c
 *   PLATH eccci/mt6771/md_sys1_platform.h
 *   CPLAT eccci/mt6771/ccci_platform.c
 *   CREG  eccci/mt6771/cldma_reg.h
 *   MREG  eccci/mt6771/modem_reg_base.h
 *   CFG   eccci/mt6771/ccci_config.h
 *   HIFP  eccci/mt6771/ccif_hif_platform.h
 *   SYS1  eccci/modem_sys1.c
 *   MODEM eccci/ccci_modem.c
 *   MODH  eccci/inc/ccci_modem.h
 *   CORE  eccci/inc/ccci_core.h
 *   HIFC  eccci/hif/ccci_hif_ccif.c
 *   HIFH  eccci/hif/ccci_hif_ccif.h
 *   RBUF  eccci/hif/ccci_ringbuf.c
 *   FSM   eccci/fsm/ccci_fsm.c
 *   UTIL  ccci_util/ccci_util_lib_fo.c
 *   COMH  include/mt-plat/mtk_ccci_common.h
 *   PG    drivers/clk/mediatek/clk-mt6771-pg.c
 *   PA    prior art: itsvic-dev/linux-mt6739 drivers/soc/mediatek/mt6739-ccci.c
 * Added for 1d, fs, at (REVIEW2.md):
 *   RBUFH eccci/hif/ccci_ringbuf.h
 *   HIFI  eccci/hif/ccci_hif_internal.h
 *   HIFP  eccci/mt6771/ccif_hif_platform.h
 *   PCFG  eccci/port/port_cfg.c
 *   PROX  eccci/port/port_proxy.c
 *   PCHR  eccci/port/port_char.c
 *   PRPC  eccci/port/port_rpc.c
 *   PRPCH eccci/port/port_rpc.h
 *   PSYS  eccci/port/port_sysmsg.c
 *   DTBO  work/lte-driver/ref/dtbo-entry0.dts (unit's dtbo partition, entry 0 of 3, all identical)
 *   DTS   arch/arm64/boot/dts/mediatek/mt6771.dts (vendor 4.4 tree)
 *   FSD   work/lte-prior-art/ccci-fsd/src/main.rs
 * Added for LK fallback, ADC, CLDMA and ccmni0 (REVIEW3.md):
 *   CLD   eccci/hif/ccci_hif_cldma.c
 *   CLDH  eccci/hif/ccci_hif_cldma.h
 *   PNET  eccci/port/port_net.c
 *   CCMNI ccmni/ccmni.c
 *   CCMH  ccmni/ccmni.h
 *   ADC   auxadc/mtk_auxadc.c
 *   ADCH  auxadc/mt6771/mtk_auxadc_hw.h
 */

#include <linux/bits.h>
#include <linux/build_bug.h>
#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/ctype.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/firmware.h>
#include <linux/if_arp.h>
#include <linux/interrupt.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/fs.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/irq.h>
#include <linux/kernel.h>
#include <linux/kref.h>
#include <linux/list.h>
#include <linux/mfd/syscon.h>
#include <linux/minmax.h>
#include <linux/miscdevice.h>
#include <linux/skbuff.h>
#include <linux/wwan.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/random.h>
#include <linux/rcupdate.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/reset.h>
#include <linux/rwsem.h>
#include <linux/seq_file.h>
#include <linux/sizes.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/tcp.h>
#include <linux/timekeeping.h>
#include <linux/uaccess.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>
#include <net/ipv6.h>

/* ------------------------------------------------------------------ */
/* Register map                                                        */
/* ------------------------------------------------------------------ */

/* SPM, offsets in the scpsys syscon (0x10006000) */
#define SPM_POWERON_CONFIG_EN	0x000		/* PG:170 */
#define SPM_PWR_STATUS		0x180		/* PG:173 */
#define SPM_PWR_STATUS_2ND	0x184		/* PG:174 */
#define SPM_MD1_PWR_CON		0x320		/* PG:187 */
#define SPM_MD_SRAM_ISO_CON	0x394		/* PG:176 */
#define SPM_MD_EXTRA_PWR_CON	0x398		/* PG:177 */

#define PWR_RST_B		BIT(0)		/* PG:256 */
#define PWR_ISO			BIT(1)		/* PG:257 */
#define PWR_ON			BIT(2)		/* PG:258 */
#define PWR_ON_2ND		BIT(3)		/* PG:259 */
#define PWR_CLK_DIS		BIT(4)		/* PG:260 (PA:177 used BIT(5): MT6739) */
#define MD1_SRAM_PDN		BIT(8)		/* PG:418 (PA:178 used BIT(6): MT6739) */
#define MD1_PWR_STA_MASK	BIT(0)		/* PG:378 */
#define MD_SRAM_ISO_BIT		BIT(0)		/* PG:743, PG:780 */
#define MD_EXTRA_PWR_BIT	BIT(0)		/* PG:737, PG:788 */

/* INFRACFG_AO, offsets in the infracfg syscon (0x10001000) */
#define INFRA_CG0_STA		0x090		/* dump only */
#define INFRA_CG1_STA		0x094		/* dump only: CCIF/CCIF1 gates */
#define INFRA_CG2_STA		0x0ac		/* dump only: CLDMA_BCLK gate */
#define INFRA_CG3_STA		0x0c8		/* dump only: CCIF2 gates */
#define INFRA_CG1_CCIF_AP	BIT(23)		/* clk-mt8183.c GATE_INFRA1 23 */
#define INFRA_CG1_CCIF_MD	BIT(26)		/* clk-mt8183.c GATE_INFRA1 26 */

#define INFRA_PROTECTEN		0x220		/* PG:203, CREG:36 */
#define INFRA_PROTECTSTA0	0x224		/* PG:204 */
#define INFRA_PROTECTEN_STA1	0x228		/* PG:205, CREG:37 */
#define INFRA_PROTECTEN_1	0x250		/* PG:206, CREG:30 */
#define INFRA_PROTECTSTA0_1	0x254		/* PG:207 */
#define INFRA_PROTECTEN_STA1_1	0x258		/* PG:208, CREG:31 */
#define INFRA_PROTECTEN_SET	0x2a0		/* PG:210, CREG:38 */
#define INFRA_PROTECTEN_CLR	0x2a4		/* PG:211, CREG:39 */
#define INFRA_PROTECTEN_1_SET	0x2a8		/* PG:212, CREG:32 */
#define INFRA_PROTECTEN_1_CLR	0x2ac		/* PG:213, CREG:33 */

/* bit 7 is also INFRA_PERI2MD_PROT_BIT (CREG:40): AP -> MD path */
#define MD1_PROT_STEP1_0	BIT(7)		/* PG:266 */
#define MD1_PROT_STEP2_0	(BIT(3) | BIT(4)) /* PG:268-269 */
/* bit 6 of PROTECTEN_1 is also INFRA_MD2PERI_PROT_BIT (CREG:34): MD -> AP path */
#define MD1_PROT_STEP2_1	BIT(6)		/* PG:272 */

#define INFRA_AP2MD_DUMMY	0x370		/* CREG:28 */
#define INFRA_AP2MD_DUMMY_BIT	BIT(0)		/* CREG:29 */
#define INFRA_CLDMA_CTRL	0xc00		/* CREG:25 */
#define INFRA_CLDMA_IP_BUSY	BIT(1)		/* CREG:26 */
#define INFRA_MD_SRCCLKENA	0xf0c		/* CREG:42 */
#define INFRA_MD_SRCCLKENA_MASK	0xff		/* PLAT:970 */
#define INFRA_MD_SRCCLKENA_ON	0x21		/* PLAT:971 */

/* TOPCKGEN (0x10000000) and APMIXEDSYS (0x1000c000) */
#define TOPCKGEN_CLK_MODE	0x000		/* PLAT:943 */
#define TOPCKGEN_MD_CLK_BITS	(BIT(8) | BIT(9))	/* PLAT:944, PLAT:1042 */
#define APMIXED_AP_PLL_CON0	0x000		/* PLATH:146 */
#define AP_PLL_CON0_LPF		BIT(1)		/* PLAT:835 (value 0x2) */

/* AP_CCIF0 / MD_CCIF0 (HIFP:28-34) */
#define CCIF_CON		0x00
#define CCIF_BUSY		0x04
#define CCIF_START		0x08
#define CCIF_TCHNUM		0x0c
#define CCIF_RCHNUM		0x10
#define CCIF_ACK		0x14
#define CCIF_CHDATA		0x100
#define CCIF_SRAM_SIZE		512		/* MREG:32, CPLAT:128 */

/* struct ccif_sram_layout (HIFH:46-51), offsets from CCIF_CHDATA */
#define SRAM_DL_HEADER		0x000		/* struct ccci_header, 16 bytes */
#define SRAM_MD_RT		0x010		/* struct md_query_ap_feature, 224 bytes */
#define SRAM_MD_RT_WORDS	56		/* (4 + 64 + 4 + 152) / 4, MODH:209-218 */
#define SRAM_UP_HEADER		0x0f0
#define SRAM_AP_RT		0x100
/* boot trace magic in the last 12 bytes of AP CCIF SRAM (CPLAT:167-172) */
#define SRAM_MAGIC_OFF		(CCIF_SRAM_SIZE - 3 * 4)
#define CCIF_BOOT_TRACE_MAGIC	0x7274626e	/* CPLAT:170 */

/* CCIF channels for generation 6293 (HIFP:43-84) */
#define CCIF_CH_SRAM		15		/* D2H_SRAM / H2D_SRAM, RINGQ_SRAM */
#define CCIF_CH_RINGQ_NUM	8		/* HIFH:27 QUEUE_NUM, RINGQ_BASE 0 */
#define CCIF_CH_EX_INIT		16		/* D2H_EXCEPTION_INIT */
#define CCIF_CH_EX_INIT_DONE	17
#define CCIF_CH_EX_CLEARQ_DONE	18
#define CCIF_CH_EX_ALLQ_RESET	19
#define CCIF_CH_PEER_WAKEUP	20		/* HIFP:84 */
#define CCIF_CH_SEQ_ERROR	21		/* HIFP:72 */
/* the two CCIF interrupt lines ack different channel ranges */
#define CCIF0_ACK_MASK		0x0000ffffU	/* HIFC:804 */
#define CCIF1_ACK_MASK		(0xffffU << 15)	/* SYS1:248, RINGQ_EXP_BASE 15 */

/* MD side (0x2000xxxx). Only touched while md_regs_ok, see md1_md_side_ok() */
#define MD_CFG_BOOT_SLAVE	0x024		/* MREG:26 MD_BOOT_VECTOR_EN 0x20000024 */
#define MD_RGU_WDT_MODE		0x100		/* MREG:36 MD_RGU_BASE 0x200f0100 + PLATH:31 */
#define MD_RGU_WDT_MODE_KEY	0x55000030	/* PLATH:35 */
#define MD_PLL_DONE_MAGIC	0x62930000	/* PLAT:882 */

/* CCCI protocol (COMH, CORE, MODH) */
#define MD_INIT_CHK_ID		0x5555ffff	/* COMH:279 */
#define MD_FEATURE_PATTERN	0x49434343	/* MODH:206 */
#define AP_FEATURE_PATTERN	0x43434349	/* MODH:207 */
#define MD_INIT_START_BOOT	0		/* FSM:668 */
#define CCCI_CONTROL_RX		0		/* CORE:204 */
#define CCCI_CONTROL_TX		1		/* CORE:205 */
#define CCCI_FS_RX		14		/* CORE:218 */
#define CCCI_RPC_RX		32		/* CORE:236 */
#define CCCI_HEADER_LEN		16
#define FEATURE_COUNT		64		/* MODH:205 */

/* Channels used from 1d on (CORE:204-267) */
#define CCCI_SYSTEM_RX		2		/* CORE:206 */
#define CCCI_SYSTEM_TX		3		/* CORE:207 */
#define CCCI_UART2_RX		10		/* CORE:214, ttyC0 "muxd" */
#define CCCI_PCM_RX		4		/* CORE:208, ccci_aud (PCFG:99-100) */
#define CCCI_PCM_TX		5		/* CORE:209 */
#define CCCI_UART2_TX		12		/* CORE:216 */
#define CCCI_FS_TX		15		/* CORE:219 */
#define CCCI_RPC_TX		33		/* CORE:237 */
#define CCCI_STATUS_RX		67		/* CORE:266 */
#define CCCI_MAGIC_NUM		0xffffffff	/* CORE:33 */
/* sequence counters kept for channels below this (vendor: CCCI_MAX_CH_NUM, HIFI:96) */
#define MD1_SEQ_CH		256

/* Ring queue of each port for MD_GENERATION 6293 (PCFG:33-48) */
#define MD1_Q_CTRL		0		/* PCFG:173-178 sys, ctrl, status txq/rxq 0 */
#define MD1_Q_RPC		1		/* PCFG:137-140 */
#define MD1_Q_FS		4		/* PCFG:46 DATA_FSD_Q, PCFG:105 */
#define MD1_Q_AT		5		/* PCFG:47 DATA_AT_CMD_Q, PCFG:103 */

/*
 * IMS ports of the stock table (PCFG:113-120, 141-144, 151-152; channel
 * numbers CORE:251-258, 300-301, 368-373): plain character ports, CCCI
 * header added and removed by the driver (no PORT_F_USER_HEADER). They
 * carry the messages between the modem's IMC and the vendor's IMS daemons.
 */
static const struct md1_xport_cfg {
	const char *name;
	u16 rx_ch, tx_ch;
	u8 q;
} md1_xport_cfg[] = {
	{ "ccci_imsv",    53,  52, 6 },	/* IMSV_DL, IMSV_UL */
	{ "ccci_imsc",    55,  54, 6 },	/* IMSC_DL, IMSC_UL */
	{ "ccci_imsa",    57,  56, 6 },	/* IMSA_DL, IMSA_UL */
	{ "ccci_imsdc",   59,  58, 6 },	/* IMSDC_DL, IMSDC_UL */
	{ "ccci_imsem",  102, 101, 6 },	/* IMSEM_DL, IMSEM_UL */
	{ "ccci_imsm",   169, 170, 1 },	/* IMSM_RX, IMSM_TX */
	{ "ccci_ss_xcap", 173, 174, 1 },	/* XCAP_RX, XCAP_TX */
};
#define MD1_XPORT_N		ARRAY_SIZE(md1_xport_cfg)

/* control and system messages, data[1] (COMH:270-330) */
#define MD_EX			0x4		/* COMH:274 */
#define CCCI_DRV_VER_ERROR	0x5		/* COMH:275 */
#define MD_EX_REC_OK		0x6		/* COMH:276 */
#define MD_EX_PASS		0x8		/* COMH:278 */
#define MD_GET_BATTERY_INFO	0x105		/* COMH:289 */
#define TEST_MSG_ID_MD2AP	0x114		/* COMH:305 */
#define TEST_MSG_ID_AP2MD	0x115		/* COMH:306 */
#define TEST_MSG_ID_L1CORE_MD2AP 0x116		/* COMH:307 */
#define TEST_MSG_ID_L1CORE_AP2MD 0x117		/* COMH:308 */
#define C2K_FLOW_CTRL_MSG	0x205		/* COMH:323 */
#define C2K_HB_MSG		0x207		/* COMH:324 */

/* char ports (PROX, PCHR) */
#define MD1_PORT_QLEN		32		/* PCHR:31 MAX_QUEUE_LENGTH, PCHR:77 */
#define MD1_FS_WRITE_MAX	(CCCI_MTU + CCCI_HEADER_LEN + 4)	/* PROX:218-224 = 3476 */
#define MD1_AT_WRITE_MAX	CCCI_MTU	/* PROX:228 = 3456 payload bytes */
#define MD1_AUD_WRITE_MAX	(CCCI_MTU + CCCI_HEADER_LEN)	/* PROX:218-224, no FS word = 3472 */
/* largest ring packet copied out for dispatch; bigger ones are logged and dropped */
#define MD1_RX_MAX		4096
#define MD1_RX_LOG		64		/* bytes shown per packet, as in 1c */

/* RPC (PRPCH) */
#define RPC_REQ_BUFFER_NUM	2		/* PRPCH:179 */
#define RPC_MAX_ARG_NUM		6		/* PRPCH:180 */
#define RPC_MAX_BUF_SIZE	2048		/* PRPCH:181 */
#define RPC_API_RESP_ID		0xffff0000	/* PRPCH:182 */
#define RPC_BACKLOG_MAX		16		/* PRPC:49 MAX_QUEUE_LENGTH of the kernel rpc port */
#define FS_NO_OP		(-1)		/* PRPCH:185 */
#define FS_PARAM_ERROR		(-2)		/* PRPCH:186 */
#define FS_FUNC_FAIL		(-5)		/* PRPCH:189 */
#define ERR_SIM_HOT_PLUG_QUERY_TYPE	(-12)	/* PRPCH:212-216 (enum from -13) */
#define ERR_SIM_HOT_PLUG_QUERY_STRING	(-11)

enum {	/* RPC_OP_ID, PRPCH:19-62 */
	IPC_RPC_CPSVC_SECURE_ALGO_OP = 0x2001,
	IPC_RPC_GET_SECRO_OP = 0x2002,
	IPC_RPC_GET_TDD_EINT_NUM_OP = 0x4001,
	IPC_RPC_GET_GPIO_NUM_OP = 0x4002,
	IPC_RPC_GET_ADC_NUM_OP = 0x4003,
	IPC_RPC_GET_EMI_CLK_TYPE_OP = 0x4004,
	IPC_RPC_GET_EINT_ATTR_OP = 0x4005,
	IPC_RPC_GET_GPIO_VAL_OP = 0x4006,
	IPC_RPC_GET_ADC_VAL_OP = 0x4007,
	IPC_RPC_GET_RF_CLK_BUF_OP = 0x4008,
	IPC_RPC_GET_GPIO_ADC_OP = 0x4009,
	IPC_RPC_USIM2NFC_OP = 0x400a,
	IPC_RPC_DSP_EMI_MPU_SETTING = 0x400b,
	IPC_RPC_CCCI_LHIF_MAPPING = 0x400d,
	IPC_RPC_DTSI_QUERY_OP = 0x400e,
	IPC_RPC_QUERY_AP_SYS_PROPERTY = 0x400f,
	IPC_RPC_TRNG = 0x4012,
	IPC_RPC_IT_OP = 0x4321,
};

enum {	/* sim_hot_plug_eint_queryType, PRPCH:200-210 */
	SIM_HOT_PLUG_EINT_NUMBER,
	SIM_HOT_PLUG_EINT_DEBOUNCETIME,
	SIM_HOT_PLUG_EINT_POLARITY,
	SIM_HOT_PLUG_EINT_SENSITIVITY,
	SIM_HOT_PLUG_EINT_SOCKETTYPE,
	SIM_HOT_PLUG_EINT_DEDICATEDEN,
	SIM_HOT_PLUG_EINT_SRCPIN,
	SIM_HOT_PLUG_EINT_MAX,
};

/* sizes of the packed GPIO/ADC structs, PRPCH:107-154 (GPIO_MAX_COUNT 3, no TC1) */
#define GPIO_MAX_COUNT		3		/* PRPCH:110 */
#define GPIO_MAX_COUNT_V2	10		/* PRPCH:112 */
#define GPIO_PIN_NAME_STR_MAX_LEN 34		/* PRPCH:113 */
#define ADC_CH_NAME_STR_MAX_LEN	33		/* PRPCH:114 */
#define RPC_REQ_GPIO_PIN	BIT(0)		/* PRPCH:117-120 */
#define RPC_REQ_GPIO_VALUE	BIT(1)
#define RPC_REQ_ADC_PIN		BIT(4)
#define RPC_REQ_ADC_VALUE	BIT(5)
#define GPIO_ADC_IN_V1_LEN	157		/* 1+1+3*34+3*4+33+4+4, PRPCH:122-130 */
#define GPIO_ADC_OUT_V1_LEN	32		/* 3*4+3*4+4+4, PRPCH:132-137 */
#define GPIO_ADC_IN_V2_LEN	425		/* 2+2+10*34+10*4+33+4+4, PRPCH:139-147 */
#define GPIO_ADC_OUT_V2_LEN	88		/* 10*4+10*4+4+4, PRPCH:149-154 */
#define DTSI_IN_LEN		66		/* u8 req, u8 index, char strName[64], PRPCH:164-168 */
#define DTSI_OUT_LEN		68		/* u32 retValue, char retString[64], PRPCH:170-173 */

enum {	/* CCCI_RUNTIME_FEATURE_SUPPORT_TYPE, MODH:131-138 */
	F_NOT_EXIST = 0,
	F_NOT_SUPPORT = 1,
	F_MUST = 2,
	F_OPTIONAL = 3,
	F_BACKWARD = 4,
};

enum {	/* MD_CCCI_RUNTIME_FEATURE_ID, MODH:141-172 */
	BOOT_INFO = 0,
	EXCEPTION_SHARE_MEMORY = 1,
	CCIF_SHARE_MEMORY = 2,
	SMART_LOGGING_SHARE_MEMORY = 3,
	MD1MD3_SHARE_MEMORY = 4,
	MISC_INFO_HIF_DMA_REMAP = 5,
	MISC_INFO_RTC_32K_LESS = 6,
	MISC_INFO_RANDOM_SEED_NUM = 7,
	MISC_INFO_GPS_COCLOCK = 8,
	MISC_INFO_SBP_ID = 9,
	MISC_INFO_CCCI = 10,
	MISC_INFO_CLIB_TIME = 11,
	MISC_INFO_C2K = 12,
	MD_IMAGE_START_MEMORY = 13,
	CCISM_SHARE_MEMORY = 14,
	CCB_SHARE_MEMORY = 15,
	DHL_RAW_SHARE_MEMORY = 16,
	DT_NETD_SHARE_MEMORY = 17,
	DT_USB_SHARE_MEMORY = 18,
	EE_AFTER_EPOF = 19,
	AP_CCMNI_MTU = 20,
	MISC_INFO_CUSTOMER_VAL = 21,
	CCCI_FAST_HEADER = 22,
	MISC_INFO_C2K_MEID = 24,
	LWA_SHARE_MEMORY = 25,
	AUDIO_RAW_SHARE_MEMORY = 26,
	MULTI_MD_MPU = 27,
	CCISM_SHARE_MEMORY_EXP = 28,
	MD_PHY_CAPTURE = 29,
	MD_CONSYS_SHARE_MEMORY = 30,
	MD_MTEE_SMEM_ENABLE = 32,
};

#define INTERNAL_MODEM		1		/* MODH:268 */
#define MULTI_MD_MPU_SUPPORT	2		/* MODH:269 */
#define AP_RT_V2_WORDS		55		/* sizeof(ap_query_md_feature)/4, MODH:220-235 */
#define AP_RT_V2_1_WORDS	39		/* sizeof(ap_query_md_feature_v2_1)/4, MODH:237-251 */

/* non-cacheable share memory layout for 6293 (MODEM:50-69) */
#define SMEM_MDCCCI_DBG		0
#define SMEM_MDSS_DBG		(2 * SZ_1K)
#define SMEM_MDSS_DBG_SIZE	(10 * SZ_1K)
#define SMEM_RUNTIME_DATA	(58 * SZ_1K)
#define SMEM_RUNTIME_DATA_SIZE	(4 * SZ_1K)
#define SMEM_RUNTIME_AP_SIZE	0x800		/* CFG:39 */
#define SMEM_RUNTIME_MD_SIZE	0x800		/* CFG:40 */
#define SMEM_DBM_SIZE		160		/* CFG:42 */
#define SMEM_DBM_GUARD_SIZE	8		/* CFG:43 */
#define SMEM_DBM_S		(SMEM_DBM_SIZE + SMEM_DBM_GUARD_SIZE * 2) /* MODEM:48 */
#define SMEM_DBM		(64 * SZ_1K - SMEM_DBM_S)
#define SMEM_DBM_GUARD		0x44444444	/* SYS1:621-631 */
#define SMEM_NETD		(100 * SZ_1K)
#define SMEM_USB		(104 * SZ_1K)
#define SMEM_AUDIO		(108 * SZ_1K)
#define SMEM_AUDIO_SIZE		(52 * SZ_1K)
#define SMEM_CCISM_MCU		(160 * SZ_1K)
#define SMEM_CCISM_MCU_SIZE	((704 + 1) * SZ_1K)
#define SMEM_CCISM_MCU_EXP	(865 * SZ_1K)
#define SMEM_CCISM_MCU_EXP_SIZE	((120 + 1) * SZ_1K)
#define SMEM_SIB		SZ_1M		/* LWA, MD_CONSYS, PHY_CAP base, size 0 */
#define SMEM_EE_TOTAL_SIZE	(64 * SZ_1K)	/* CFG:38 */
#define SMEM_NEEDED		(SMEM_CCISM_MCU_EXP + SMEM_CCISM_MCU_EXP_SIZE)
#define MD_VIEW_BASE		0x40000000	/* MODEM:324-326 */
#define MD_VIEW_CACHE_OFFSET	(224 * SZ_1M)	/* MODEM:341-345, gen 6293 */

/* AP_CCMNI_MTU: NET_RX_BUF - sizeof(ccci_header) = SKB_4K - 16 (MODEM:1125) */
#define CCCI_MTU		(3584 - 128)	/* CFG:24 */
#define NET_RX_BUF		(CCCI_MTU + 128)	/* ccci_bm.h:28,31 */

/* CCIF ring buffers (RBUF:24-31, HIFC:126-140) */
#define RBF_HEADER		0xee0000ee
#define RBF_FOOTER		0xff0000ff
#define PKG_HEADER		0xaabbaabb
#define PKG_FOOTER		0xccddeeff
#define RBF_CTL_LEN		40		/* 8 + sizeof(struct ccci_ringbuf) 24 + 8 */
#define PKG_HDR_LEN		8
#define PKG_FTR_LEN		8

static const u32 ring_rx_size[CCIF_CH_RINGQ_NUM] = {	/* HIFC:126-128 */
	80 * SZ_1K, 80 * SZ_1K, 40 * SZ_1K, 80 * SZ_1K, 20 * SZ_1K, 20 * SZ_1K, 64 * SZ_1K, 0,
};
static const u32 ring_tx_size[CCIF_CH_RINGQ_NUM] = {	/* HIFC:130-132 */
	128 * SZ_1K, 40 * SZ_1K, 8 * SZ_1K, 40 * SZ_1K, 20 * SZ_1K, 20 * SZ_1K, 64 * SZ_1K, 0,
};
static const u32 ring_exp_size[CCIF_CH_RINGQ_NUM] = {	/* HIFC:133-139, rx == tx */
	12 * SZ_1K, 32 * SZ_1K, 8 * SZ_1K, 0, 0, 0, 8 * SZ_1K, 0,
};

/* LK tag block (UTIL:63-97, UTIL:847-892) */
#define LK_INFO_MAX_SIZE	0x10000		/* UTIL:63 */
#define LK_INFO_V2_LEN		44		/* packed size of struct _ccci_lk_info_v2 */
#define LK_TAG_NAME_LEN		64		/* UTIL:65 */
#define LK_TAG_V2_LEN		(LK_TAG_NAME_LEN + 12)
#define LK_TAG_MAX		128
#define LK_TAGS_FW		"cosmo-md1-lk-tags.bin"	/* stage-0 dump, NOTES.md */

/* AUXADC (T2): ADC_CHANNEL_MAX, ADCH:47 */
#define ADC_CHANNEL_MAX		16
#define ADC_RAW_MAX		0x0fff		/* ADC:347, 12-bit code */

/* CLDMA registers (CREG). "AO" = cldma-ao 0x10014000, "PD" = cldma-pdn 0x1021b000 */
#define CL_AO_UL_START_ADDR_BK(q)	(0x004 + 4 * (q))	/* CREG:45-48, 139 */
#define CL_AO_UL_START_ADDR_BK_4MSB	0x014			/* CREG:49 */
#define CL_AO_SO_CFG			0x400			/* CREG:57 */
#define CL_AO_SO_START_ADDR(q)		(0x404 + 4 * (q))	/* CREG:58, 137 */
#define CL_AO_SO_CURRENT_ADDR		0x408			/* CREG:59 */
#define CL_AO_SO_START_ADDR_4MSB	0x40c			/* CREG:60 */
#define CL_AO_SO_STATUS			0x414			/* CREG:62 */
#define CL_AO_DL_MTU_SIZE		0x418			/* CREG:63 */
#define CL_AO_L2RIMR0			0x800			/* CREG:65 */
#define CL_AO_L2RIMCR0			0x804			/* CREG:66 */
#define CL_AO_L2RIMSR0			0x808			/* CREG:67 */
#define CL_PD_UL_START_ADDR(q)		(0x000 + 4 * (q))	/* CREG:69-72, 135 */
#define CL_PD_UL_START_ADDR_4MSB	0x010			/* CREG:73 */
#define CL_PD_UL_STATUS			0x028			/* CREG:79 */
#define CL_PD_UL_START_CMD		0x030			/* CREG:80 */
#define CL_PD_UL_RESUME_CMD		0x034			/* CREG:81 */
#define CL_PD_UL_STOP_CMD		0x038			/* CREG:82 */
#define CL_PD_UL_ERROR			0x03c			/* CREG:83 */
#define CL_PD_SO_ERROR			0x400			/* CREG:95 */
#define CL_PD_SO_START_CMD		0x404			/* CREG:96 */
#define CL_PD_SO_RESUME_CMD		0x408			/* CREG:97 */
#define CL_PD_SO_STOP_CMD		0x40c			/* CREG:98 */
#define CL_PD_L2TISAR0			0x800			/* CREG:104 */
#define CL_PD_L2TIMR0			0x804			/* CREG:105 */
#define CL_PD_L2TIMCR0			0x808			/* CREG:106 */
#define CL_PD_L2TIMSR0			0x80c			/* CREG:107 */
#define CL_PD_L3TISAR0			0x810			/* CREG:108 */
#define CL_PD_L3TISAR1			0x814			/* CREG:109 */
#define CL_PD_L3TIMCR0			0x820			/* CREG:112 */
#define CL_PD_L3TIMCR1			0x824			/* CREG:113 */
#define CL_PD_L3TIMSR0			0x828			/* CREG:114 */
#define CL_PD_L3TIMSR1			0x82c			/* CREG:115 */
#define CL_PD_L2RISAR0			0x830			/* CREG:116, scattered on 6293 */
#define CL_PD_L3RISAR0			0x838			/* CREG:118 */
#define CL_PD_L3RISAR1			0x83c			/* CREG:119 */
#define CL_PD_L3RIMCR0			0x848			/* CREG:122 */
#define CL_PD_L3RIMCR1			0x84c			/* CREG:123 */
#define CL_PD_L3RIMSR0			0x850			/* CREG:124 */
#define CL_PD_L3RIMSR1			0x854			/* CREG:125 */
#define CL_PD_IP_BUSY			0x860			/* CREG:127 */
#define CL_PD_DMA_ERR			0x870			/* CREG:130 */

#define CL_TX_INT_DONE		0x0000000fU	/* CREG:157 */
#define CL_TX_INT_QE		0x000000f0U	/* CREG:155 */
#define CL_TX_QE_OFFSET		4		/* CREG:156 */
#define CL_TX_INT_ERROR		0x00000f00U	/* CREG:154 */
#define CL_RX_INT_DONE		0x1U		/* CREG:161 (gathered format) */
#define CL_RX_INT_QE		0x2U		/* CREG:159 */
#define CL_RX_QE_OFFSET		1		/* CREG:160 */
#define CL_RX_INT_ERROR		0x4U		/* CREG:158 */
#define CL_BM_ALL_QUEUE		0xfU		/* CREG:163 */
#define CL_BM_INT_ALL		0xffffffffU	/* CREG:152 */

/* MD_GENERATION 6293 configuration (CLDH, CLD) */
#define CL_TXQ_NUM		4		/* CLDH:33 CLDMA_TXQ_NUM */
#define CL_TX_RING_LEN		256		/* CLD:71 net_tx_queue_buffer_number */
#define CL_RX_RING_LEN		512		/* CLD:70 net_rx_queue_buffer_number (RX queue 0 only, CLDH:34) */
#define CL_RX_BUF		NET_RX_BUF	/* CLD:68 net_rx_queue_buffer_size = 3584 */
#define CL_DL_MTU		NET_RX_BUF	/* CLDH:53 CLDMA_AP_MTU_SIZE, CLD:1718 */
#define CL_DMA_BITS		36		/* SYS1:1178-1179 cldma_dmamask, CREG:165-175 */
#define CL_DESC_LEN		16		/* CLD:2519-2520 dma_pool of sizeof(struct cldma_tgpd) */
#define GPD_HWO			BIT(0)		/* CLD:511, 625 */
#define GPD_BDP			BIT(1)		/* CLD:1170 */
#define GPD_IOC			BIT(7)		/* CLD:1126, 1170 */
#define BD_EOL			BIT(0)		/* CLD:1193, 2121 */
#define LHIF_HDR_LEN		4		/* COMH:85-92 struct lhif_header */

/* ccmni0 (PNET, PCFG, CCMNI, CORE) */
#define CCMNI_MTU		1500		/* CCMH:47 */
#define CCMNI_TX_QUEUE		1000		/* CCMH:48 */
#define CCMNI_TXQ_NORMAL	0		/* CCMH:200 */
#define CCMNI_TXQ_FAST		1		/* CCMH:201 */
#define CCMNI_NUM_TXQ		2		/* CCMNI:916 alloc_etherdev_mqs(.., 2, 1) */
#define CCCI_CCMNI1_RX		20		/* CORE:224 */
#define CCCI_CCMNI1_TX		22		/* CORE:226 */
#define CCCI_CCMNI1_DL_ACK	64		/* CORE:263 */

/*
 * TX and DL-ACK channels of modem ccmni index 0-6 (ccci_get_ccmni_channel,
 * PNET:42-100; numbers CORE:224-290). The modem opens a PDN on a new index
 * after a reconnect (+EIF ifid 100, 201, 302, 504: last digit) and says so
 * with RPC LHIF mapping; ccmni0 then serves that index (md1_net_remap).
 */
#define MD1_CCMNI_MAX		21
static const struct {
	u16 tx, dl_ack;
} md1_ccmni_ch[MD1_CCMNI_MAX] = {
	{ 22, 64 },	/* CCMNI1_TX, CCMNI1_DL_ACK */
	{ 26, 65 },	/* CCMNI2_TX, CCMNI2_DL_ACK */
	{ 30, 30 },	/* CCMNI3_TX, dl_ack = tx (PNET:68) */
	{ 71, 71 },	/* CCMNI4_TX */
	{ 76, 76 },	/* CCMNI5_TX */
	{ 81, 81 },	/* CCMNI6_TX */
	{ 86, 86 },	/* CCMNI7_TX */
	/* The modem moves the PDN to a higher index at every reconnect (seen
	 * up to 15 after a day of CSFB calls on KT, 2026-12-02), so the whole
	 * stock table is needed (PNET ccci_get_ccmni_channel, port_cfg.c). */
	{ 91, 93 },	/* CCMNI8_TX, CCMNI8_DLACK_RX */
	{ 0, 0 },	/* index 8: the ccmni-lan replica, never used */
	{ 105, 105 },	/* CCMNI10_TX, dl_ack = tx */
	{ 110, 110 }, { 115, 115 }, { 120, 120 }, { 125, 125 }, { 130, 130 },
	{ 135, 135 }, { 140, 140 }, { 145, 145 }, { 150, 150 }, { 155, 155 },
	{ 160, 160 },	/* CCMNI21_TX: index 20 */
};
#define CCMNI0_TXQ		0		/* PCFG:37 DATA_TX_Q, PCFG:54 */
#define CCMNI0_ACK_TXQ		1		/* PCFG:39 DATA_TX_ACK_Q, PCFG:54 (0xF0 | 1) */
#define LHIF_HWQ_AP_UL_Q0	2		/* PRPCH:93 */
#define LHIF_HWQ_AP_UL_Q1	3		/* PRPCH:94 */
#define MD1_IMS_TXQ		3		/* PRPC:525-530: an IMS mapping sends on cldma3 */
#define MD1_IMS_NONE		0xff

/* ------------------------------------------------------------------ */

static unsigned int hs1_timeout_ms = 30000;	/* FSM BOOT_TIMEOUT 30 s */
module_param(hs1_timeout_ms, uint, 0644);
MODULE_PARM_DESC(hs1_timeout_ms, "How long stage 1b waits for HS1 (ms)");

static int crystal_32k = -1;
module_param(crystal_32k, int, 0644);
MODULE_PARM_DESC(crystal_32k,
		 "Board has a 32 kHz crystal: 1 yes, 0 no, -1 unknown (stage 1c refuses)");

static bool md1_trace_on = true;
module_param_named(trace, md1_trace_on, bool, 0644);
MODULE_PARM_DESC(trace, "Log every register write");

#define md1_trace(md, fmt, ...)						\
	do {								\
		if (md1_trace_on)					\
			dev_info((md)->dev, fmt, ##__VA_ARGS__);	\
	} while (0)

static bool allow_fs;
module_param(allow_fs, bool, 0644);
MODULE_PARM_DESC(allow_fs, "Stage \"fs\" may register /dev/ccci_fs (0600)");

static bool allow_at;
module_param(allow_at, bool, 0644);
MODULE_PARM_DESC(allow_at, "Stage \"at\" may register /dev/cosmo_md1_at (0600)");
static bool at_wwan;
module_param(at_wwan, bool, 0644);
MODULE_PARM_DESC(at_wwan, "Stage \"at\" makes a WWAN AT port (/dev/wwan0at0, for ModemManager) instead of /dev/cosmo_md1_at");

static bool allow_ims;
module_param(allow_ims, bool, 0644);
MODULE_PARM_DESC(allow_ims, "Create the IMS ports (ccci_imsv/imsc/imsa/imsdc/imsem/imsm, ccci_ss_xcap) at 1c and let stage \"ims\" register their devices (0600)");

static bool allow_aud;
module_param(allow_aud, bool, 0644);
MODULE_PARM_DESC(allow_aud, "Create the ccci_aud port at 1c (ch 4 queued from then on) and let stage \"aud\" register /dev/ccci_aud (0600)");

static bool log_traffic = true;
module_param(log_traffic, bool, 0644);
MODULE_PARM_DESC(log_traffic, "Log every FS and AT packet (RPC, control and system are always logged)");

static unsigned int rpc_tx_timeout_ms = 1000;
module_param(rpc_tx_timeout_ms, uint, 0644);
MODULE_PARM_DESC(rpc_tx_timeout_ms, "How long a kernel-originated packet waits for ring space (ms)");

static bool cldma_early;
module_param(cldma_early, bool, 0644);
MODULE_PARM_DESC(cldma_early, "Stage 1b resets and starts CLDMA at the vendor position (SYS1:407-412); default 0 = stage \"net\" does it");

static bool allow_net;
module_param(allow_net, bool, 0644);
MODULE_PARM_DESC(allow_net, "Stage \"net\" may start CLDMA and register ccmni0");

static unsigned int cldma_dma_bits = CL_DMA_BITS;
module_param(cldma_dma_bits, uint, 0444);
MODULE_PARM_DESC(cldma_dma_bits, "CLDMA DMA mask width, 32..36 (vendor 36, SYS1:1179; 32 makes the DMA API bounce or allocate below 4 GB)");

static unsigned int net_log_pkts = 16;
module_param(net_log_pkts, uint, 0644);
static bool ims_net;
module_param(ims_net, bool, 0444);
MODULE_PARM_DESC(ims_net, "Stage \"net\" also registers ims0, the net device of a PDN the modem maps to the IMS queue");
MODULE_PARM_DESC(net_log_pkts, "Log the first N CLDMA packets in each direction after CLDMA start");

/* one raw 12-bit AUXADC code per channel, -1 = not provided (REVIEW3.md section 5) */
static int adc_raw[ADC_CHANNEL_MAX] = { [0 ... ADC_CHANNEL_MAX - 1] = -1 };
static unsigned int adc_raw_n;
module_param_array(adc_raw, int, &adc_raw_n, 0644);
MODULE_PARM_DESC(adc_raw, "Raw AUXADC code (0..4095) per channel 0..15 for RPC 0x4007/0x4009, -1 = not provided");

enum md1_stage {
	MD1_IDLE,
	MD1_1A_DONE,
	MD1_1B_DONE,
	MD1_1C_DONE,
	MD1_1D_DONE,
	MD1_FS_DONE,
	MD1_AT_DONE,
};

static const char *const md1_stage_name[] = {
	[MD1_IDLE] = "idle",
	[MD1_1A_DONE] = "1a done",
	[MD1_1B_DONE] = "1b done",
	[MD1_1C_DONE] = "1c done",
	[MD1_1D_DONE] = "1d done",
	[MD1_FS_DONE] = "fs done",
	[MD1_AT_DONE] = "at done",
};

enum { IRQ_CCIF0, IRQ_CCIF1, IRQ_WDT, IRQ_NUM };

struct md1_ring {
	u32 off;	/* from the start of AP-MD1 share memory */
	u32 rx_len;
	u32 tx_len;
	bool stuck;
	/* TX side (1d on); reset by md1_ext_prepare, not by md1_create_rings */
	u32 tx_wr;	/* the tx write pointer this driver last published */
	bool tx_stuck;
};

struct md1_cport;
struct md1_cldma;

struct cosmo_md1 {
	struct device *dev;
	struct regmap *spm, *infra, *topck, *apmixed;
	void __iomem *ap_ccif, *md_ccif, *boot_stats;
	void __iomem *md_cfg, *md_rgu, *md_pll, *md_clksw;
	struct clk_bulk_data *clks;
	int num_clks;
	struct reset_control *rst_ccif, *rst_cldma_ao, *rst_cldma_pd;
	struct regulator *vmodem;
	int irq[IRQ_NUM];
	unsigned long irq_enabled;	/* bit per IRQ_* */
	unsigned int irq_idle[IRQ_NUM];	/* storm guard */
	struct dentry *dbg;

	struct mutex lock;		/* serialises stages */
	struct mutex rx_lock;		/* HS1 and ring state, rx work */
	spinlock_t irq_lock;
	u32 pending_ch;
	struct work_struct rx_work;
	struct completion hs1_done;

	enum md1_stage stage;
	/* what this driver has changed, so "off" undoes exactly that */
	bool clks_on, vmodem_on, topck_touched, srcclk_touched, mtcmos_touched;
	bool md_regs_ok;		/* MTCMOS on, AP->MD protect released */
	bool released;			/* boot slave written */
	bool wdt_fired;

	/* LK info */
	u32 lk_raw[16];
	int lk_raw_words;
	u64 lk_base;
	u32 lk_size, lk_err, lk_version, lk_tag_num;
	u8 *tags;			/* private copy, never written back */
	bool tags_ok;
	bool have_smem_layout;
	u64 smem_base;
	u32 smem_md1_off, smem_md1_size, smem_md1md3_size, smem_total;
	u64 ccb_addr;
	u32 ccb_size, phy_cap, c2k_lte_mode, mtee;

	/* AP-MD1 share memory (no-map reserved memory, mapped write-combine) */
	phys_addr_t smem_phys;
	u32 smem_size;
	u32 smem_md_view;
	void *smem;

	/* HS1 */
	bool hs1_ok;
	u32 hs1_hdr[4];
	u32 hs1_rt[SRAM_MD_RT_WORDS];
	u32 hs1_boot_stats[2];
	bool multi_md_mpu;

	/* 1c */
	bool rings_ready;
	struct md1_ring rings[CCIF_CH_RINGQ_NUM];
	u32 ccism_size;
	unsigned int rx_count;
	bool hs2_seen;

	/* ring TX, ports, RPC (REVIEW2.md). Lock order: lock, rx_lock, tx_lock. */
	struct mutex tx_lock;		/* ring TX side, doorbell, tx_seq */
	bool tx_ok;			/* set at the end of 1c, cleared first in off */
	bool md_ee;			/* exception message or channel seen */
	bool rpc_on;			/* 1d done: answer RPC and system messages */
	ktime_t t_1c;
	u16 tx_seq[MD1_SEQ_CH];		/* HIFI:93-108, seq_nums[OUT] */
	s16 rx_seq[MD1_SEQ_CH];		/* HIFI:110-133, seq_nums[IN], log only */
	unsigned long tx_count;
	struct md1_cport *fs_port, *at_port;	/* under rx_lock; changed with lock held */
	struct md1_cport *aud_port;	/* same rules; NULL unless allow_aud at 1c */
	struct md1_cport *xport[7];	/* IMS ports (md1_xport_cfg); NULL unless allow_ims at 1c */
	struct list_head rpc_backlog;	/* requests seen before 1d */
	unsigned int rpc_backlog_n, rpc_count, rpc_answered;
	u8 rx_pkt[MD1_RX_MAX];		/* rx work only */
	u8 rpc_tx[CCCI_HEADER_LEN + RPC_MAX_BUF_SIZE];	/* rx work only */
	u32 rpc_tmp[128];		/* PRPC:1056 tmp_data[128] */

	/* LK tag block source (REVIEW3.md section 1, T1) */
	u8 *lk_live;			/* probe-time copy of the live block, never written back */
	const char *lk_src;
	struct debugfs_blob_wrapper lk_blob;

	/*
	 * CLDMA and ccmni0 (REVIEW3.md). Lock order: lock, then a TX ring
	 * lock, then cl_lock. cl_lock (vendor cldma_timeout_lock) guards
	 * every CLDMA register access after start and the active masks.
	 */
	void __iomem *cl_ao, *cl_pd;
	int cl_irq;
	atomic_t cl_irq_on;
	bool cl_hw_ok;			/* registers, IRQ and DMA mask available */
	spinlock_t cl_lock;
	struct md1_cldma *cl;		/* rings; NULL when not allocated */
	struct net_device __rcu *ndev;	/* ccmni0, registered by stage "net" */
	bool net_tx_ok;			/* ccmni0 may hand packets to CLDMA */
	u8 ccmni0_txq, ccmni0_ackq;	/* PCFG:54, changed by RPC 0x400d (PRPC:509-534) */
	u8 net_if;			/* modem ccmni index served by ccmni0, see md1_net_remap */
	struct net_device __rcu *ims_ndev;	/* ims0, only with ims_net=1 */
	u8 ims_if;			/* modem ccmni index served by ims0, MD1_IMS_NONE = none yet */
};

/* ------------------------------------------------------------------ */
/* Logged register helpers                                             */
/* ------------------------------------------------------------------ */

static int md1_rmw(struct cosmo_md1 *md, struct regmap *map, const char *blk,
		   u32 reg, u32 clr, u32 set, const char *src)
{
	u32 before = 0, after = 0;
	int ret;

	regmap_read(map, reg, &before);
	/* regmap_write_bits always writes, like the vendor read-modify-write */
	ret = regmap_write_bits(map, reg, clr | set, set);
	regmap_read(map, reg, &after);
	md1_trace(md, "W %s+0x%03x 0x%08x -> 0x%08x (clr 0x%x set 0x%x) [%s]\n",
		  blk, reg, before, after, clr, set, src);
	if (ret)
		dev_err(md->dev, "%s+0x%03x write failed (%d) [%s]\n", blk, reg, ret, src);
	return ret;
}

static int md1_wr(struct cosmo_md1 *md, struct regmap *map, const char *blk,
		  u32 reg, u32 val, const char *src)
{
	int ret = regmap_write(map, reg, val);

	md1_trace(md, "W %s+0x%03x = 0x%08x [%s]\n", blk, reg, val, src);
	if (ret)
		dev_err(md->dev, "%s+0x%03x write failed (%d) [%s]\n", blk, reg, ret, src);
	return ret;
}

static int md1_poll(struct cosmo_md1 *md, struct regmap *map, const char *blk,
		    u32 reg, u32 mask, u32 want, u32 timeout_us, const char *src)
{
	u32 v = 0;
	int ret;

	ret = regmap_read_poll_timeout(map, reg, v, (v & mask) == want, 10, timeout_us);
	if (ret)
		dev_err(md->dev, "poll %s+0x%03x & 0x%x == 0x%x failed (%d), last 0x%08x [%s]\n",
			blk, reg, mask, want, ret, v, src);
	else
		md1_trace(md, "P %s+0x%03x = 0x%08x ok [%s]\n", blk, reg, v, src);
	return ret;
}

static u32 md1_rd(struct regmap *map, u32 reg)
{
	u32 v = 0xdeadbeef;

	regmap_read(map, reg, &v);
	return v;
}

static bool md1_hw_powered(struct cosmo_md1 *md)
{
	return (md1_rd(md->spm, SPM_PWR_STATUS) & MD1_PWR_STA_MASK) ||
	       (md1_rd(md->spm, SPM_PWR_STATUS_2ND) & MD1_PWR_STA_MASK);
}

static void md1_log_state(struct cosmo_md1 *md, const char *when)
{
	dev_info(md->dev,
		 "%s: MD1_PWR_CON 0x%08x PWR_STATUS 0x%08x/0x%08x SRAM_ISO 0x%x EXTRA 0x%x | PROT_EN 0x%08x STA1 0x%08x PROT_EN_1 0x%08x STA1_1 0x%08x | 0x370 0x%08x 0xf0c 0x%08x\n",
		 when,
		 md1_rd(md->spm, SPM_MD1_PWR_CON),
		 md1_rd(md->spm, SPM_PWR_STATUS), md1_rd(md->spm, SPM_PWR_STATUS_2ND),
		 md1_rd(md->spm, SPM_MD_SRAM_ISO_CON), md1_rd(md->spm, SPM_MD_EXTRA_PWR_CON),
		 md1_rd(md->infra, INFRA_PROTECTEN), md1_rd(md->infra, INFRA_PROTECTEN_STA1),
		 md1_rd(md->infra, INFRA_PROTECTEN_1), md1_rd(md->infra, INFRA_PROTECTEN_STA1_1),
		 md1_rd(md->infra, INFRA_AP2MD_DUMMY), md1_rd(md->infra, INFRA_MD_SRCCLKENA));
}

/*
 * Guard for every 0x2000xxxx access: the software state must say MD1 is
 * powered with the AP->MD bus protect released (set after MTCMOS on, cleared
 * before post_access), and the hardware must agree right now.
 */
static int md1_md_side_ok(struct cosmo_md1 *md, const char *what)
{
	u32 sta, sta2, prot, prot_sta;

	if (!md->md_regs_ok) {
		dev_err(md->dev, "refusing MD-side access (%s): stage state forbids it\n", what);
		return -EPERM;
	}
	sta = md1_rd(md->spm, SPM_PWR_STATUS);
	sta2 = md1_rd(md->spm, SPM_PWR_STATUS_2ND);
	prot = md1_rd(md->infra, INFRA_PROTECTEN);
	prot_sta = md1_rd(md->infra, INFRA_PROTECTEN_STA1);
	if (!(sta & MD1_PWR_STA_MASK) || !(sta2 & MD1_PWR_STA_MASK) ||
	    (prot & MD1_PROT_STEP1_0) || (prot_sta & MD1_PROT_STEP1_0)) {
		dev_err(md->dev,
			"refusing MD-side access (%s): PWR_STATUS 0x%08x/0x%08x PROT_EN 0x%08x STA1 0x%08x\n",
			what, sta, sta2, prot, prot_sta);
		md->md_regs_ok = false;
		return -EIO;
	}
	return 0;
}

static int md1_md_rd(struct cosmo_md1 *md, void __iomem *base, const char *blk,
		     u32 off, u32 *val)
{
	int ret = md1_md_side_ok(md, blk);

	if (ret)
		return ret;
	*val = readl(base + off);
	return 0;
}

static int md1_md_wr(struct cosmo_md1 *md, void __iomem *base, const char *blk,
		     u32 off, u32 val, const char *src)
{
	int ret = md1_md_side_ok(md, blk);

	if (ret)
		return ret;
	writel(val, base + off);
	md1_trace(md, "W %s+0x%03x = 0x%08x [%s]\n", blk, off, val, src);
	return 0;
}

static int md1_md_rmw(struct cosmo_md1 *md, void __iomem *base, const char *blk,
		      u32 off, u32 clr, u32 set, const char *src)
{
	u32 before, after;
	int ret = md1_md_side_ok(md, blk);

	if (ret)
		return ret;
	before = readl(base + off);
	after = (before & ~clr) | set;
	writel(after, base + off);
	md1_trace(md, "W %s+0x%03x 0x%08x -> 0x%08x [%s]\n", blk, off, before, after, src);
	return 0;
}

/* ------------------------------------------------------------------ */
/* Vendor sequences                                                     */
/* ------------------------------------------------------------------ */

static u32 md1_md_view(struct cosmo_md1 *md, u32 off)
{
	return md->smem_md_view + off;
}

/* ccci_reset_ccif_hw(), CPLAT:130-173. Needs the CCIF clocks on. */
static int md1_ccif_hw_reset(struct cosmo_md1 *md)
{
	int ret, i;

	/* CPLAT:150-153: INFRA 0x150 bit 8 (reset id 104) */
	ret = reset_control_assert(md->rst_ccif);
	md1_trace(md, "W INFRA+0x150 = BIT(8) via reset ctrl [CPLAT:150-153]\n");
	if (ret)
		return ret;
	/* CPLAT:155-158: INFRA 0x154 bit 8 */
	ret = reset_control_deassert(md->rst_ccif);
	md1_trace(md, "W INFRA+0x154 = BIT(8) via reset ctrl [CPLAT:155-158]\n");
	if (ret)
		return ret;

	/* CPLAT:161-165: clear both SRAMs, 32-bit writes only */
	for (i = 0; i < CCIF_SRAM_SIZE; i += 4) {
		writel(0, md->ap_ccif + CCIF_CHDATA + i);
		writel(0, md->md_ccif + CCIF_CHDATA + i);
	}
	md1_trace(md, "W AP_CCIF/MD_CCIF SRAM 0x100..0x2ff = 0 [CPLAT:162-165]\n");

	/* CPLAT:169-172: magic, MDSS_DBG MD view address, MDSS_DBG size */
	writel(CCIF_BOOT_TRACE_MAGIC, md->ap_ccif + CCIF_CHDATA + SRAM_MAGIC_OFF);
	writel(md1_md_view(md, SMEM_MDSS_DBG), md->ap_ccif + CCIF_CHDATA + SRAM_MAGIC_OFF + 4);
	writel(SMEM_MDSS_DBG_SIZE, md->ap_ccif + CCIF_CHDATA + SRAM_MAGIC_OFF + 8);
	md1_trace(md, "W AP_CCIF+0x2f4..0x2fc = 0x%08x 0x%08x 0x%08x [CPLAT:170-172]\n",
		  CCIF_BOOT_TRACE_MAGIC, md1_md_view(md, SMEM_MDSS_DBG), SMEM_MDSS_DBG_SIZE);
	return 0;
}

/* md_cldma_hw_reset(), PLAT:74-110 */
static int md1_cldma_hw_reset(struct cosmo_md1 *md)
{
	int ret;

	ret = reset_control_assert(md->rst_cldma_ao);	/* PLAT:80-83, 0x140 bit 6 */
	md1_trace(md, "W INFRA+0x140 = BIT(6) via reset ctrl [PLAT:80-83]\n");
	if (!ret)
		ret = reset_control_deassert(md->rst_cldma_ao);	/* PLAT:86-89, 0x144 */
	md1_trace(md, "W INFRA+0x144 = BIT(6) via reset ctrl [PLAT:86-89]\n");
	if (!ret)
		ret = reset_control_assert(md->rst_cldma_pd);	/* PLAT:93-96, 0x150 bit 2 */
	md1_trace(md, "W INFRA+0x150 = BIT(2) via reset ctrl [PLAT:93-96]\n");
	if (!ret)
		ret = reset_control_deassert(md->rst_cldma_pd);	/* PLAT:99-102, 0x154 */
	md1_trace(md, "W INFRA+0x154 = BIT(2) via reset ctrl [PLAT:99-102]\n");
	if (ret)
		return ret;
	/* PLAT:106-108: CLDMA wakeup source mask */
	return md1_rmw(md, md->infra, "INFRA", INFRA_CLDMA_CTRL, 0, INFRA_CLDMA_IP_BUSY,
		       "PLAT:106-108");
}

/* spm_mtcmos_ctrl_md1(STA_POWER_ON), PG:761-804 */
static int md1_mtcmos_on(struct cosmo_md1 *md)
{
	int ret;

	md->mtcmos_touched = true;
	ret = md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, PWR_RST_B, 0, "PG:764");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, 0, PWR_ON, "PG:766");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, 0, PWR_ON_2ND, "PG:768");
	if (ret)
		return ret;
	/* PG:771-775: vendor polls forever */
	ret = md1_poll(md, md->spm, "SPM", SPM_PWR_STATUS, MD1_PWR_STA_MASK,
		       MD1_PWR_STA_MASK, 10000, "PG:771");
	ret = ret ?: md1_poll(md, md->spm, "SPM", SPM_PWR_STATUS_2ND, MD1_PWR_STA_MASK,
			      MD1_PWR_STA_MASK, 10000, "PG:772");
	if (ret)
		return ret;
	ret = md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, MD1_SRAM_PDN, 0, "PG:778");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD_SRAM_ISO_CON, 0, MD_SRAM_ISO_BIT, "PG:780");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, PWR_ISO, 0, "PG:782");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, PWR_CLK_DIS, 0, "PG:784");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, 0, PWR_RST_B, "PG:786");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD_EXTRA_PWR_CON, MD_EXTRA_PWR_BIT, 0,
			     "PG:788");
	/* release order: step2_0, step2_1, step1_0 (PG:790, 795, 800) */
	ret = ret ?: md1_wr(md, md->infra, "INFRA", INFRA_PROTECTEN_CLR, MD1_PROT_STEP2_0,
			    "PG:790");
	ret = ret ?: md1_wr(md, md->infra, "INFRA", INFRA_PROTECTEN_1_CLR, MD1_PROT_STEP2_1,
			    "PG:795");
	ret = ret ?: md1_wr(md, md->infra, "INFRA", INFRA_PROTECTEN_CLR, MD1_PROT_STEP1_0,
			    "PG:800");
	if (ret)
		return ret;
	/*
	 * PG:792/797/802: vendor ignores the release acks. This read-only poll
	 * is an addition: MD registers are read next, so wait until the AP->MD
	 * path really reports released.
	 */
	return md1_poll(md, md->infra, "INFRA", INFRA_PROTECTEN_STA1, MD1_PROT_STEP1_0, 0,
			1000, "added check, AP->MD released");
}

/* spm_mtcmos_ctrl_md1(STA_POWER_DOWN), PG:713-760 */
static int md1_mtcmos_off(struct cosmo_md1 *md)
{
	int ret;

	md->md_regs_ok = false;
	ret = md1_wr(md, md->infra, "INFRA", INFRA_PROTECTEN_SET, MD1_PROT_STEP1_0, "PG:716");
	ret = ret ?: md1_poll(md, md->infra, "INFRA", INFRA_PROTECTEN_STA1, MD1_PROT_STEP1_0,
			      MD1_PROT_STEP1_0, 10000, "PG:718-720");
	ret = ret ?: md1_wr(md, md->infra, "INFRA", INFRA_PROTECTEN_SET, MD1_PROT_STEP2_0,
			    "PG:723");
	ret = ret ?: md1_poll(md, md->infra, "INFRA", INFRA_PROTECTEN_STA1, MD1_PROT_STEP2_0,
			      MD1_PROT_STEP2_0, 10000, "PG:725-727");
	ret = ret ?: md1_wr(md, md->infra, "INFRA", INFRA_PROTECTEN_1_SET, MD1_PROT_STEP2_1,
			    "PG:730");
	ret = ret ?: md1_poll(md, md->infra, "INFRA", INFRA_PROTECTEN_STA1_1, MD1_PROT_STEP2_1,
			      MD1_PROT_STEP2_1, 10000, "PG:732-734");
	if (ret) {
		/* cutting power with the bus not protected can hang the bus */
		dev_err(md->dev, "bus protect did not ack: MD1 power left ON, stopping power-down\n");
		return ret;
	}
	ret = md1_rmw(md, md->spm, "SPM", SPM_MD_EXTRA_PWR_CON, 0, MD_EXTRA_PWR_BIT, "PG:737");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, 0, PWR_CLK_DIS, "PG:739");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, 0, PWR_ISO, "PG:741");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD_SRAM_ISO_CON, MD_SRAM_ISO_BIT, 0, "PG:743");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, 0, MD1_SRAM_PDN, "PG:745");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, PWR_ON, 0, "PG:749");
	ret = ret ?: md1_rmw(md, md->spm, "SPM", SPM_MD1_PWR_CON, PWR_ON_2ND, 0, "PG:751");
	if (ret)
		return ret;
	/* PG:754-758 */
	ret = md1_poll(md, md->spm, "SPM", SPM_PWR_STATUS, MD1_PWR_STA_MASK, 0, 10000,
		       "PG:754");
	ret = ret ?: md1_poll(md, md->spm, "SPM", SPM_PWR_STATUS_2ND, MD1_PWR_STA_MASK, 0,
			      10000, "PG:755");
	if (ret)
		dev_err(md->dev, "MD1 power status did not drop; state unknown\n");
	return ret;
}

/* md1_pre_access_md_reg(), PLAT:778-792 */
static int md1_pre_access(struct cosmo_md1 *md)
{
	int ret;

	ret = md1_rmw(md, md->infra, "INFRA", INFRA_AP2MD_DUMMY, INFRA_AP2MD_DUMMY_BIT, 0,
		      "PLAT:781");
	ret = ret ?: md1_wr(md, md->infra, "INFRA", INFRA_PROTECTEN_1_SET, MD1_PROT_STEP2_1,
			    "PLAT:785");
	/* PLAT:786-788: vendor polls forever */
	return ret ?: md1_poll(md, md->infra, "INFRA", INFRA_PROTECTEN_STA1_1, MD1_PROT_STEP2_1,
			       MD1_PROT_STEP2_1, 10000, "PLAT:786-788");
}

/* md1_post_access_md_reg(), PLAT:794-817 */
static int md1_post_access(struct cosmo_md1 *md)
{
	int ret;

	md->md_regs_ok = false;		/* no MD-side access from here on */
	ret = md1_wr(md, md->infra, "INFRA", INFRA_PROTECTEN_SET, MD1_PROT_STEP1_0, "PLAT:797");
	ret = ret ?: md1_poll(md, md->infra, "INFRA", INFRA_PROTECTEN_STA1, MD1_PROT_STEP1_0,
			      MD1_PROT_STEP1_0, 10000, "PLAT:798-800");
	ret = ret ?: md1_wr(md, md->infra, "INFRA", INFRA_PROTECTEN_1_CLR, MD1_PROT_STEP2_1,
			    "PLAT:806");
	ret = ret ?: md1_poll(md, md->infra, "INFRA", INFRA_PROTECTEN_STA1_1, MD1_PROT_STEP2_1,
			      0, 10000, "PLAT:807-808");
	return ret ?: md1_rmw(md, md->infra, "INFRA", INFRA_AP2MD_DUMMY, 0,
			      INFRA_AP2MD_DUMMY_BIT, "PLAT:814");
}

/* md1_pll_init(), PLAT:819-884. MT6771 values only. */
static int md1_pll_init(struct cosmo_md1 *md)
{
	void __iomem *pll = md->md_pll, *sw = md->md_clksw;
	u32 v = 0;
	int ret, cnt;

	/* PLAT:827-833: wait for a non-zero PLL version, 20 ms steps (vendor: forever) */
	for (cnt = 0; cnt < 50; cnt++) {
		ret = md1_md_rd(md, pll, "MDPLL", 0x0, &v);
		if (ret)
			return ret;
		if (v)
			break;
		msleep(20);
	}
	dev_info(md->dev, "MD PLL version 0x%08x after %d polls [PLAT:828]\n", v, cnt + 1);
	if (!v)
		return -ETIMEDOUT;

	/* PLAT:835-836: 26 MHz square1 low-pass filter */
	ret = md1_rmw(md, md->apmixed, "APMIXED", APMIXED_AP_PLL_CON0, 0, AP_PLL_CON0_LPF,
		      "PLAT:835");
	if (ret)
		return ret;
	udelay(100);

	ret = md1_md_wr(md, pll, "MDPLL", 0x004, 0x02020e93, "PLAT:839");
	ret = ret ?: md1_md_wr(md, pll, "MDPLL", 0x060, 0x801713b1, "PLAT:842");
	ret = ret ?: md1_md_wr(md, pll, "MDPLL", 0x058, 0x80171400, "PLAT:843");
	ret = ret ?: md1_md_wr(md, pll, "MDPLL", 0x050, 0x80229e00, "PLAT:844");
	ret = ret ?: md1_md_wr(md, pll, "MDPLL", 0x048, 0x80204e00, "PLAT:845");
	ret = ret ?: md1_md_wr(md, pll, "MDPLL", 0x040, 0x80213c00, "PLAT:846");
	if (ret)
		return ret;

	/* PLAT:848-849: wait for bit 14 of P+0xc00 to clear (vendor: busy loop, forever) */
	for (cnt = 0; cnt < 1000; cnt++) {
		ret = md1_md_rd(md, pll, "MDPLL", 0xc00, &v);
		if (ret)
			return ret;
		if (!(v & BIT(14)))
			break;
		udelay(10);
	}
	if (v & BIT(14)) {
		dev_err(md->dev, "MDPLL+0xc00 bit 14 stuck (0x%08x) [PLAT:848]\n", v);
		return -ETIMEDOUT;
	}

	ret = md1_md_rmw(md, pll, "MDPLL", 0x064, 0x80, 0, "PLAT:851");
	ret = ret ?: md1_md_wr(md, pll, "MDPLL", 0x104, 0x04c43100, "PLAT:853");
	ret = ret ?: md1_md_wr(md, pll, "MDPLL", 0x010, 0x00100010, "PLAT:854");
	if (ret)
		return ret;

	/* PLAT:855-863: same loop shape as vendor, capped at 50 rounds (1 s) */
	cnt = 0;
	do {
		ret = md1_md_rd(md, pll, "MDPLL", 0x010, &v);
		if (ret)
			return ret;
		cnt++;
		if ((cnt % 5) == 0) {
			ret = md1_md_wr(md, pll, "MDPLL", 0x010, 0x00100010, "PLAT:860 rewrite");
			if (ret)
				return ret;
		}
		msleep(20);
	} while (v != 0x00100010 && cnt < 50);
	dev_info(md->dev, "MDPLL+0x10 = 0x%08x after %d rounds [PLAT:864]\n", v, cnt);
	if (v != 0x00100010)
		return -ETIMEDOUT;

	/* PLAT:866-870: wait for CLKSW+0x84 bit 15 (vendor: forever, 20 ms steps) */
	for (cnt = 0; cnt < 50; cnt++) {
		ret = md1_md_rd(md, sw, "MDCLKSW", 0x084, &v);
		if (ret)
			return ret;
		if (v & BIT(15))
			break;
		msleep(20);
	}
	if (!(v & BIT(15))) {
		dev_err(md->dev, "MDCLKSW+0x84 bit 15 not set (0x%08x) [PLAT:866]\n", v);
		return -ETIMEDOUT;
	}

	ret = md1_md_rmw(md, sw, "MDCLKSW", 0x024, 0, 0x3, "PLAT:872");
	ret = ret ?: md1_md_rmw(md, sw, "MDCLKSW", 0x024, 0, 0x058103fc, "PLAT:873");
	ret = ret ?: md1_md_rmw(md, sw, "MDCLKSW", 0x028, 0, 0x10, "PLAT:874");
	ret = ret ?: md1_md_wr(md, sw, "MDCLKSW", 0x020, 0x1, "PLAT:876");
	ret = ret ?: md1_md_wr(md, pll, "MDPLL", 0x314, 0xffff, "PLAT:878");
	ret = ret ?: md1_md_wr(md, pll, "MDPLL", 0x318, 0xffff, "PLAT:879");
	ret = ret ?: md1_md_wr(md, pll, "MDPLL", 0xf00, MD_PLL_DONE_MAGIC, "PLAT:882");
	return ret;
}

/* ------------------------------------------------------------------ */
/* IRQ                                                                 */
/* ------------------------------------------------------------------ */

static void md1_irqs_on(struct cosmo_md1 *md)
{
	int i;

	for (i = 0; i < IRQ_NUM; i++) {
		md->irq_idle[i] = 0;
		if (!test_and_set_bit(i, &md->irq_enabled))
			enable_irq(md->irq[i]);
	}
}

static void md1_irqs_off(struct cosmo_md1 *md)
{
	int i;

	for (i = 0; i < IRQ_NUM; i++)
		if (test_and_clear_bit(i, &md->irq_enabled))
			disable_irq(md->irq[i]);
}

static void md1_irq_off_nosync(struct cosmo_md1 *md, int i)
{
	if (test_and_clear_bit(i, &md->irq_enabled))
		disable_irq_nosync(md->irq[i]);
}

/* md_ccif_isr() (HIFC:792-814) for ccif0, md_cd_ccif_isr() (SYS1:239-276) for ccif1 */
static irqreturn_t md1_ccif_isr(int irq, void *data)
{
	struct cosmo_md1 *md = data;
	int idx = (irq == md->irq[IRQ_CCIF0]) ? IRQ_CCIF0 : IRQ_CCIF1;
	u32 mask = idx == IRQ_CCIF0 ? CCIF0_ACK_MASK : CCIF1_ACK_MASK;
	u32 ch, ack;

	/* "must ack first, otherwise IRQ will rush in" (HIFC:797, SYS1:244) */
	ch = readl(md->ap_ccif + CCIF_RCHNUM);
	ack = ch & mask;
	if (ack)
		writel(ack, md->ap_ccif + CCIF_ACK);	/* HIFC:804, SYS1:248 */

	if (!ack) {
		/* level-low line with nothing we may ack: stop a storm */
		if (++md->irq_idle[idx] > 1000) {
			md1_irq_off_nosync(md, idx);
			dev_err(md->dev, "ccif%d: interrupt storm, RCHNUM 0x%08x; line disabled\n",
				idx, ch);
		}
		return IRQ_NONE;
	}
	md->irq_idle[idx] = 0;

	spin_lock(&md->irq_lock);
	md->pending_ch |= ack;
	spin_unlock(&md->irq_lock);
	schedule_work(&md->rx_work);
	return IRQ_HANDLED;
}

/* md_cd_wdt_isr(), SYS1:98-125: log only, no MD register access here */
static irqreturn_t md1_wdt_isr(int irq, void *data)
{
	struct cosmo_md1 *md = data;

	md->wdt_fired = true;
	md1_irq_off_nosync(md, IRQ_CCIF0);	/* SYS1:104 */
	md1_irq_off_nosync(md, IRQ_CCIF1);
	md1_irq_off_nosync(md, IRQ_WDT);	/* SYS1:105 */
	dev_err(md->dev, "MD WDT interrupt: modem died. Run \"off\".\n");
	return IRQ_HANDLED;
}

/* ------------------------------------------------------------------ */
/* HS1 and ring rx (work context)                                      */
/* ------------------------------------------------------------------ */

static void md1_read_boot_stats(struct cosmo_md1 *md, u32 *out)
{
	/* PLAT:316-322: two dummy reads, keep the third. AP-side block. */
	if (!md1_hw_powered(md)) {
		out[0] = out[1] = 0;
		return;
	}
	readl(md->boot_stats);
	readl(md->boot_stats);
	out[0] = readl(md->boot_stats);
	readl(md->boot_stats + 4);
	readl(md->boot_stats + 4);
	out[1] = readl(md->boot_stats + 4);
}

/* md_ccif_sram_rx_work() (HIFC:230-295) + FSM HS1 checks (FSM:667-670, MODEM:888-889) */
static void md1_handle_hs1(struct cosmo_md1 *md)
{
	u32 hdr[4], rt[SRAM_MD_RT_WORDS], stats[2];
	int i;

	for (i = 0; i < 4; i++)
		hdr[i] = readl(md->ap_ccif + CCIF_CHDATA + SRAM_DL_HEADER + 4 * i);
	for (i = 0; i < SRAM_MD_RT_WORDS; i++)
		rt[i] = readl(md->ap_ccif + CCIF_CHDATA + SRAM_MD_RT + 4 * i);
	md1_read_boot_stats(md, stats);

	dev_info(md->dev,
		 "SRAM message: data 0x%08x 0x%08x ch/seq 0x%08x reserved 0x%08x, head 0x%08x tail 0x%08x, boot stats 0x%08x 0x%08x\n",
		 hdr[0], hdr[1], hdr[2], hdr[3], rt[0], rt[17], stats[0], stats[1]);
	print_hex_dump(KERN_INFO, "cosmo-md1 HS1 feature_set: ", DUMP_PREFIX_OFFSET, 16, 1,
		       &rt[1], FEATURE_COUNT, false);

	if (md->hs1_ok) {
		dev_warn(md->dev, "second SRAM message after HS1; kept the first\n");
		return;
	}
	if (hdr[1] != MD_INIT_START_BOOT || hdr[3] != MD_INIT_CHK_ID ||
	    rt[0] != MD_FEATURE_PATTERN || rt[17] != MD_FEATURE_PATTERN) {
		dev_err(md->dev, "not a valid HS1 (want data[1] 0, reserved 0x%08x, patterns 0x%08x)\n",
			MD_INIT_CHK_ID, MD_FEATURE_PATTERN);
		return;
	}
	memcpy(md->hs1_hdr, hdr, sizeof(hdr));
	memcpy(md->hs1_rt, rt, sizeof(rt));
	memcpy(md->hs1_boot_stats, stats, sizeof(stats));
	md->hs1_ok = true;
	complete(&md->hs1_done);
	dev_info(md->dev, "HS1 received and recorded. Not answered (that is stage 1c).\n");
}

static bool md1_ring_copy(void *dst, const u8 *buf, u32 pos, u32 n, u32 len)
{
	u32 first;

	if (pos >= len || n > len)
		return false;
	first = min(n, len - pos);
	memcpy(dst, buf + pos, first);
	memcpy((u8 *)dst + first, buf, n - first);
	return true;
}

static const char *md1_ch_note(struct cosmo_md1 *md, u16 ch, u32 data1, u32 reserved)
{
	int i;

	if (ch == CCCI_CONTROL_RX) {
		if (data1 == MD_INIT_START_BOOT && reserved != MD_INIT_CHK_ID)
			return "control: HS2 (MD ready)";
		if (data1 == 4 || data1 == 6 || data1 == 8)
			return "control: MD exception message";
		return "control";
	}
	if (ch == CCCI_FS_RX)
		return "FS request: queued for /dev/ccci_fs (answered only by userspace)";
	if (ch == CCCI_RPC_RX)
		return md->rpc_on ? "RPC request" : "RPC request: kept until stage 1d";
	if (ch == CCCI_UART2_RX)
		return "AT: queued for /dev/cosmo_md1_at";
	if (ch == CCCI_PCM_RX && md->aud_port)
		return "speech: queued for /dev/ccci_aud";
	if (ch == CCCI_SYSTEM_RX)
		return "system message";
	if (ch == CCCI_STATUS_RX)
		return "status message";
	for (i = 0; i < MD1_XPORT_N; i++)
		if (md->xport[i] && md1_xport_cfg[i].rx_ch == ch)
			return "IMS: queued for its port";
	return "no port in this draft: dropped";
}

static bool md1_port_full(struct cosmo_md1 *md, u16 ch);
static void md1_dispatch(struct cosmo_md1 *md, int q, const u8 *pkt, u32 len);
static void md1_kick_queue(struct cosmo_md1 *md, int q);

/* ccci_md_check_rx_seq_num() HIFI:110-133. The vendor force-asserts the MD on
 * a mismatch; this draft only logs it. */
static void md1_rx_seq_check(struct cosmo_md1 *md, u32 w2, u32 d0, u32 d1)
{
	u16 ch = w2 & 0xffff, seq = (w2 >> 16) & 0x7fff;
	bool assert_bit = w2 >> 31;

	if (ch >= MD1_SEQ_CH)
		return;
	if (assert_bit && md->rx_seq[ch] != 0 &&
	    ((seq - md->rx_seq[ch]) & 0x7fff) != 1)
		dev_err(md->dev, "ch %u seq number out of order: last %d, now %u (data 0x%08x 0x%08x); vendor would force-assert the MD [HIFI:120-128]\n",
			ch, md->rx_seq[ch], seq, d0, d1);
	else
		md->rx_seq[ch] = seq;
}

static bool md1_quiet_ch(u16 ch)
{
	return !log_traffic && (ch == CCCI_FS_RX || ch == CCCI_FS_TX ||
				ch == CCCI_UART2_RX || ch == CCCI_UART2_TX ||
				ch == CCCI_PCM_RX || ch == CCCI_PCM_TX);
}

/*
 * Read side of ccci_ringbuf_readable/read/move_rpointer (RBUF:254-348).
 * Every value read from share memory is checked against what this driver
 * created. Since REVIEW2: the whole packet (up to MD1_RX_MAX) is copied out
 * and handed to md1_dispatch(); a packet whose port queue is full stays in
 * the ring, as the vendor does on -CCCI_ERR_PORT_RX_FULL (HIFC:525-535).
 */
static void md1_ring_rx(struct cosmo_md1 *md, int q)
{
	struct md1_ring *r = &md->rings[q];
	u8 *base = (u8 *)md->smem + r->off;
	u32 *ctl = (u32 *)(base + 8);	/* rx read, write, length; tx read, write, length */
	u8 *rxbuf = base + RBF_CTL_LEN - 8;	/* after header 8 + ctl 24 */
	u32 len = r->rx_len, read, write, mlen, size, total, hdr[2], ftr[2];
	u8 *pkt = md->rx_pkt;
	int n;

	if (!len || r->stuck)
		return;

	for (n = 0; n < 64; n++) {
		read = READ_ONCE(ctl[0]);
		write = READ_ONCE(ctl[1]);
		mlen = READ_ONCE(ctl[2]);
		if (mlen != len || read >= len || write >= len || (read & 7)) {
			dev_err(md->dev, "q%d: ring control corrupt (read %u write %u length %u, want length %u); queue stopped\n",
				q, read, write, mlen, len);
			r->stuck = true;
			return;
		}
		size = (write >= read) ? write - read : write + len - read;	/* RBUF:271-273 */
		if (size < PKG_HDR_LEN + PKG_FTR_LEN + CCCI_HEADER_LEN)	/* RBUF:277 */
			return;
		dma_rmb();
		md1_ring_copy(hdr, rxbuf, read, sizeof(hdr), len);
		if (hdr[0] != PKG_HEADER) {				/* RBUF:281 */
			dev_err(md->dev, "q%d: bad packet header 0x%08x at %u; queue stopped\n",
				q, hdr[0], read);
			r->stuck = true;
			return;
		}
		/* RBUF:289-296, with an explicit lower bound and overflow check */
		if (hdr[1] < CCCI_HEADER_LEN || hdr[1] > len - PKG_HDR_LEN - PKG_FTR_LEN) {
			dev_err(md->dev, "q%d: bad packet length %u; queue stopped\n", q, hdr[1]);
			r->stuck = true;
			return;
		}
		total = ALIGN(PKG_HDR_LEN + hdr[1] + PKG_FTR_LEN, 8);
		if (total > size)
			return;	/* not complete yet (RBUF:294-296) */
		md1_ring_copy(ftr, rxbuf, (read + total - PKG_FTR_LEN) % len, sizeof(ftr), len);
		if (ftr[0] != PKG_FOOTER || ftr[1] != PKG_FOOTER) {	/* RBUF:303 */
			dev_err(md->dev, "q%d: bad footer 0x%08x 0x%08x; queue stopped\n",
				q, ftr[0], ftr[1]);
			r->stuck = true;
			return;
		}
		/* added: peek at the CCCI header; a full port queue leaves the packet */
		md1_ring_copy(pkt, rxbuf, (read + PKG_HDR_LEN) % len, CCCI_HEADER_LEN, len);
		if (md1_port_full(md, get_unaligned_le16(pkt + 8)))
			return;
		md1_ring_copy(pkt, rxbuf, (read + PKG_HDR_LEN) % len,
			      min_t(u32, hdr[1], MD1_RX_MAX), len);
		{
			u32 d0 = get_unaligned_le32(pkt), d1 = get_unaligned_le32(pkt + 4);
			u16 ch = get_unaligned_le16(pkt + 8);
			u32 w2 = get_unaligned_le32(pkt + 8);
			u32 rsv = get_unaligned_le32(pkt + 12);

			md->rx_count++;
			if (!md1_quiet_ch(ch)) {
				dev_info(md->dev, "q%d rx #%u: ch %u seq %u assert %u len %u data 0x%08x 0x%08x reserved 0x%08x: %s\n",
					 q, md->rx_count - 1, ch, (w2 >> 16) & 0x7fff, w2 >> 31,
					 hdr[1], d0, d1, rsv, md1_ch_note(md, ch, d1, rsv));
				if (hdr[1] > CCCI_HEADER_LEN)
					print_hex_dump(KERN_INFO, "cosmo-md1 payload: ",
						       DUMP_PREFIX_OFFSET, 16, 1,
						       pkt + CCCI_HEADER_LEN,
						       min_t(u32, hdr[1], MD1_RX_LOG) -
						       CCCI_HEADER_LEN, true);
			}
			if (ch == CCCI_CONTROL_RX && d1 == MD_INIT_START_BOOT &&
			    rsv != MD_INIT_CHK_ID)
				md->hs2_seen = true;
			md1_rx_seq_check(md, w2, d0, d1);
			if (hdr[1] > MD1_RX_MAX)
				dev_err(md->dev, "q%d: packet of %u bytes on ch %u is larger than %u: dropped\n",
					q, hdr[1], ch, MD1_RX_MAX);
			else
				md1_dispatch(md, q, pkt, hdr[1]);
		}
		/* RBUF:339-347 */
		read = ALIGN(read + hdr[1] + PKG_HDR_LEN + PKG_FTR_LEN, 8);
		if (read >= len)
			read -= len;
		mb();
		WRITE_ONCE(ctl[0], read);
	}
	/* added: 64 packets in one go, look again (vendor requeues, HIFC:546-551, 563-565) */
	md1_kick_queue(md, q);
}

static void md1_rx_work(struct work_struct *work)
{
	struct cosmo_md1 *md = container_of(work, struct cosmo_md1, rx_work);
	unsigned long flags;
	u32 ch;
	int q;

	spin_lock_irqsave(&md->irq_lock, flags);
	ch = md->pending_ch;
	md->pending_ch = 0;
	spin_unlock_irqrestore(&md->irq_lock, flags);

	mutex_lock(&md->rx_lock);
	if (ch & BIT(CCIF_CH_SRAM))
		md1_handle_hs1(md);
	for (q = 0; q < CCIF_CH_RINGQ_NUM; q++) {
		if (!(ch & BIT(q)))
			continue;
		if (md->rings_ready)
			md1_ring_rx(md, q);
		else
			dev_warn(md->dev, "ring channel %d before runtime data: ignored\n", q);
	}
	if (ch & (BIT(CCIF_CH_EX_INIT) | BIT(CCIF_CH_EX_INIT_DONE) |
		  BIT(CCIF_CH_EX_CLEARQ_DONE) | BIT(CCIF_CH_EX_ALLQ_RESET))) {
		/* TODO (out of scope): EE handshake and dump, HIFC:737-740, ccci_fsm_ee.c */
		md->md_ee = true;	/* md1_tx refuses from now on */
		dev_err(md->dev, "MD exception handshake channels 0x%08x: not handled in this draft; nothing more is sent; run \"off\"\n",
			ch);
	}
	if (ch & BIT(CCIF_CH_SEQ_ERROR))
		dev_err(md->dev, "MD reports AP sequence error (ch %d)\n", CCIF_CH_SEQ_ERROR);
	if (ch & ~(GENMASK(CCIF_CH_RINGQ_NUM - 1, 0) | BIT(CCIF_CH_SRAM) |
		   GENMASK(CCIF_CH_SEQ_ERROR, CCIF_CH_EX_INIT)))
		dev_info(md->dev, "other CCIF channels 0x%08x\n", ch);
	mutex_unlock(&md->rx_lock);
}

/* ------------------------------------------------------------------ */
/* Ring TX (AP to MD), REVIEW2.md section 1                            */
/* ------------------------------------------------------------------ */

/* CCIF_RBF_WRITE (RBUF:81-93) with memcpy; pos < len and n <= len */
static void md1_ring_put(u8 *buf, u32 pos, const void *src, u32 n, u32 len)
{
	u32 first = min(n, len - pos);

	memcpy(buf + pos, src, first);
	memcpy(buf, (const u8 *)src + first, n - first);
}

/*
 * md_ccif_op_send_skb (HIFC:841-921) for one packet that already carries its
 * 16-byte CCCI header: writeable check (RBUF:173-206), sequence number
 * (HIFI:93-108), ccci_ringbuf_write (RBUF:208-252), md_ccif_send
 * (HIFC:592-607). Called with tx_lock held. -EAGAIN means "no room now".
 */
static int md1_ring_tx_locked(struct cosmo_md1 *md, int q, u8 *pkt, u32 len)
{
	static const u8 zero[8];
	struct md1_ring *r;
	u32 *ctl, read, write, length, ws, room, aligned, w2, ch, seq, assert_bit, busy;
	u32 head[2] = { PKG_HEADER, len }, foot[2] = { PKG_FOOTER, PKG_FOOTER };
	u8 *base, *txbuf;

	if (q < 0 || q >= CCIF_CH_RINGQ_NUM || len < CCCI_HEADER_LEN)	/* HIFC:866-869 */
		return -EINVAL;
	r = &md->rings[q];
	if (!md->rings_ready || !r->tx_len || r->tx_stuck)
		return -EIO;
	base = (u8 *)md->smem + r->off;
	ctl = (u32 *)(base + 8);		/* RBUFH:26-33: rx r,w,len; tx r,w,len */
	txbuf = base + RBF_CTL_LEN - 8 + r->rx_len;	/* RBUF:225 buffer + rx length */
	read = READ_ONCE(ctl[3]);		/* RBUF:181-183 */
	dma_mb();	/* added (review): order the read of the MD-owned pointer against our writes */
	write = READ_ONCE(ctl[4]);
	length = READ_ONCE(ctl[5]);
	/* added: the MD owns only the tx read pointer */
	/*
	 * Seen on the device (2026-11-30, md1-fs.txt): the MD's read pointer
	 * can be caught mid-update at a 4-byte step (11900 between 11896 and
	 * the next packet). The vendor writer does not check its alignment
	 * (RBUF:181-205). Round it down to the packet grid: that only makes
	 * the free space look smaller, never larger.
	 */
	read &= ~7U;
	if (length != r->tx_len || read >= length || write != r->tx_wr) {
		dev_err(md->dev, "q%d tx: ring control corrupt (read %u write %u length %u, want write %u length %u); TX on this queue stopped\n",
			q, read, write, length, r->tx_wr, r->tx_len);
		r->tx_stuck = true;
		return -EIO;
	}
	if (len > length)			/* RBUF:184-187 */
		return -EINVAL;
	ws = ALIGN(len + PKG_HDR_LEN + PKG_FTR_LEN, 8);	/* RBUF:188-190 */
	if (read == write)			/* RBUF:191-198 */
		room = length - 1;
	else if (read < write)
		room = length - write - 1 + read;
	else
		room = read - write - 1;
	if (ws >= room)				/* RBUF:205 "write_size < size", RBUF:220-221 */
		return -EAGAIN;

	/* ccci_md_inc_tx_seq_num, HIFI:93-108, only once the packet will be written (HIFC:875-880) */
	w2 = get_unaligned_le32(pkt + 8);
	ch = w2 & 0xffff;
	if (ch < MD1_SEQ_CH) {
		seq = md->tx_seq[ch] & 0x7fff;
		md->tx_seq[ch] = (seq + 1) & 0x7fff;
		assert_bit = 1;
		/* HIFI:105-107: RPC/FS assert bit only while waiting for HS2 */
		if ((ch == CCCI_RPC_TX || ch == CCCI_FS_TX) && READ_ONCE(md->hs2_seen))
			assert_bit = 0;
		w2 = ch | (seq << 16) | (assert_bit << 31);
		put_unaligned_le32(w2, pkt + 8);
	}

	md1_ring_put(txbuf, write, head, PKG_HDR_LEN, length);	/* RBUF:226-231 */
	write += PKG_HDR_LEN;
	if (write >= length)
		write -= length;
	md1_ring_put(txbuf, write, pkt, len, length);		/* RBUF:232 */
	aligned = ALIGN(len, 8);				/* RBUF:234 */
	if (aligned > len)	/* added: vendor leaves the pad bytes as they were */
		md1_ring_put(txbuf, (write + len) % length, zero, aligned - len, length);
	write += aligned;					/* RBUF:235-237 */
	if (write >= length)
		write -= length;
	md1_ring_put(txbuf, write, foot, PKG_FTR_LEN, length);	/* RBUF:238-239 */
	write += PKG_FTR_LEN;					/* RBUF:240-242 */
	if (write >= length)
		write -= length;
	mb();							/* RBUF:247-248 */
	WRITE_ONCE(ctl[4], write);				/* RBUF:249 */
	r->tx_wr = write;
	md->tx_count++;

	if (!md1_quiet_ch(ch))
		dev_info(md->dev, "q%d tx #%lu: ch %u seq %u assert %u len %u data 0x%08x 0x%08x reserved 0x%08x (tx read %u write %u)\n",
			 q, md->tx_count - 1, ch, (w2 >> 16) & 0x7fff, w2 >> 31, len,
			 get_unaligned_le32(pkt), get_unaligned_le32(pkt + 4),
			 get_unaligned_le32(pkt + 12), read, write);

	/* md_ccif_send(hif, H2D_RINGQ0 + q), HIFC:592-607, HIFP:57 */
	busy = readl(md->ap_ccif + CCIF_BUSY);
	if (busy & BIT(q)) {
		dev_info(md->dev, "q%d tx: CCIF channel %d busy (0x%08x), doorbell skipped as vendor [HIFC:598-599]\n",
			 q, q, busy);
	} else {
		writel(BIT(q), md->ap_ccif + CCIF_BUSY);	/* HIFC:601 */
		writel(q, md->ap_ccif + CCIF_TCHNUM);		/* HIFC:602 */
	}
	return 0;
}

/*
 * Send one packet. Kernel callers (c == NULL) wait at most rpc_tx_timeout_ms
 * for room; userspace writers wait until room, a signal, or teardown (the
 * vendor retries forever, HIFC:941-952). Never sleeps with tx_lock held.
 */
static int md1_tx(struct cosmo_md1 *md, int q, u8 *pkt, u32 len, bool block,
		  struct md1_cport *c);

/* md_ccif_op_write_room (HIFC:832-839) = ccci_ringbuf_writeable(rb, 0): > 0 when
 * the free space is more than the 16 bytes of CCIF header and footer */
static int md1_tx_room(struct cosmo_md1 *md, int q)
{
	struct md1_ring *r = &md->rings[q];
	u32 *ctl, read, write, length, room;
	int ret = 0;

	mutex_lock(&md->tx_lock);
	if (md->tx_ok && !md->md_ee && !md->wdt_fired && md->rings_ready && r->tx_len &&
	    !r->tx_stuck) {
		ctl = (u32 *)((u8 *)md->smem + r->off + 8);
		read = READ_ONCE(ctl[3]);
		write = r->tx_wr;
		length = r->tx_len;
		if (read < length) {
			room = read == write ? length - 1 :
			       read < write ? length - write - 1 + read : read - write - 1;
			ret = room > PKG_HDR_LEN + PKG_FTR_LEN;	/* RBUF:188-205 with 0 */
		}
	}
	mutex_unlock(&md->tx_lock);
	return ret;
}

/* ------------------------------------------------------------------ */
/* Character ports (/dev/ccci_fs, /dev/cosmo_md1_at), REVIEW2.md 3     */
/* ------------------------------------------------------------------ */

struct md1_pkt {
	struct list_head node;
	u32 len;		/* bytes in data[] */
	u32 off;		/* bytes already read (partial read, PROX:174-176, 186) */
	u8 data[];
};

struct md1_cport {
	struct kref ref;
	struct rw_semaphore life;	/* read: using md; write: teardown */
	struct cosmo_md1 *md;		/* NULL once dead */
	spinlock_t lock;		/* q, qlen, rx_full, opened, dying */
	struct list_head q;
	unsigned int qlen;
	bool rx_full;			/* a packet was left in the ring (PROX:544) */
	bool opened;
	bool dying;			/* set first in teardown; readers and writers bail out */
	bool dead;			/* set under life (write) */
	bool registered;
	wait_queue_head_t rq;
	struct mutex read_mutex;
	struct miscdevice misc;
	struct wwan_port *wport;	/* at_wwan=1: the AT port lives in the WWAN core instead */
	bool wwan_started;		/* under lock */
	u16 rx_ch, tx_ch;
	u8 q_no;			/* txq == rxq for both ports (PCFG:103-106) */
	bool user_header;		/* PORT_F_USER_HEADER (PCFG:106) */
	unsigned long rx_pkts, tx_pkts, rx_drop;
};

static void md1_cport_release(struct kref *ref)
{
	struct md1_cport *c = container_of(ref, struct md1_cport, ref);
	struct md1_pkt *p, *t;

	list_for_each_entry_safe(p, t, &c->q, node)
		kfree(p);
	kfree(c);
}

static void md1_kick_queue(struct cosmo_md1 *md, int q)
{
	unsigned long flags;

	spin_lock_irqsave(&md->irq_lock, flags);
	md->pending_ch |= BIT(q);
	spin_unlock_irqrestore(&md->irq_lock, flags);
	schedule_work(&md->rx_work);
}

/* port_ask_more_req_to_md (PROX:605-613): look at the ring again */
static void md1_cport_ask_more(struct md1_cport *c)
{
	down_read(&c->life);
	if (!c->dead)
		md1_kick_queue(c->md, c->q_no);
	up_read(&c->life);
}

static struct md1_cport *md1_cport_of(struct cosmo_md1 *md, u16 ch)
{
	int i;

	if (ch == CCCI_FS_RX)
		return md->fs_port;
	if (ch == CCCI_UART2_RX)
		return md->at_port;
	if (ch == CCCI_PCM_RX)
		return md->aud_port;
	for (i = 0; i < MD1_XPORT_N; i++)
		if (md->xport[i] && md1_xport_cfg[i].rx_ch == ch)
			return md->xport[i];
	return NULL;
}

/* rx work, rx_lock held: would port_recv_skb return PORT_RX_FULL (PROX:527, 544-550)? */
static bool md1_port_full(struct cosmo_md1 *md, u16 ch)
{
	struct md1_cport *c = md1_cport_of(md, ch);
	bool full = false;

	/*
	 * Deviation (ccci_aud): a port on q0 shares the ring with control, system
	 * and status messages; leaving a packet there would stall them behind it.
	 * md1_cport_push drops the new packet on a full queue instead.
	 */
	if (!c || c->q_no == MD1_Q_CTRL)
		return false;
	spin_lock(&c->lock);
	if (!c->dying && c->qlen >= MD1_PORT_QLEN) {
		full = true;
		if (!c->rx_full)
			dev_info(md->dev, "ch %u: port queue full (%u), packet left in ring q%u [PROX:544-550]\n",
				 ch, c->qlen, c->q_no);
		c->rx_full = true;
	}
	spin_unlock(&c->lock);
	return full;
}

/* port_char_recv_skb + port_recv_skb + port_adjust_skb (PCHR:163-181, PROX:520-557, 494-514) */
static void md1_cport_push(struct cosmo_md1 *md, struct md1_cport *c, const u8 *pkt, u32 len)
{
	const u8 *src = pkt;
	u32 n = len;
	struct md1_pkt *p;

	if (!c) {
		dev_err(md->dev, "ch %u: no port object: dropped\n", get_unaligned_le16(pkt + 8));
		return;
	}
	if (c->user_header) {
		/* PROX:499-507: header only for a magic message */
		if (get_unaligned_le32(pkt) == CCCI_MAGIC_NUM && len > CCCI_HEADER_LEN)
			n = CCCI_HEADER_LEN;
	} else {
		/* PROX:508-511: strip the CCCI header */
		src = pkt + CCCI_HEADER_LEN;
		n = len - CCCI_HEADER_LEN;
		if (!n) {
			/* added: an empty read() would look like end of file */
			dev_info(md->dev, "ch %u: empty packet not queued\n", c->rx_ch);
			return;
		}
	}
	if (c->wport) {
		/* WWAN port: the core queues for the reader; nothing is kept while closed */
		struct sk_buff *skb = alloc_skb(n, GFP_KERNEL);

		if (!skb) {
			c->rx_drop++;
			return;
		}
		skb_put_data(skb, src, n);
		spin_lock(&c->lock);
		if (c->dying || !c->wwan_started) {
			c->rx_drop++;
			spin_unlock(&c->lock);
			kfree_skb(skb);
			return;
		}
		c->rx_pkts++;
		wwan_port_rx(c->wport, skb);	/* queue + wake only: fine under the lock */
		spin_unlock(&c->lock);
		return;
	}
	p = kmalloc(struct_size(p, data, n), GFP_KERNEL);	/* n <= MD1_RX_MAX */
	if (!p) {
		c->rx_drop++;
		dev_err(md->dev, "ch %u: out of memory, packet dropped\n", c->rx_ch);
		return;
	}
	p->len = n;
	p->off = 0;
	memcpy(p->data, src, n);
	spin_lock(&c->lock);
	if (c->dying) {
		spin_unlock(&c->lock);
		kfree(p);
		return;
	}
	if (c->qlen >= MD1_PORT_QLEN) {
		/* only a q0 port gets here (md1_port_full skips it); see there */
		c->rx_drop++;
		spin_unlock(&c->lock);
		kfree(p);
		dev_warn_ratelimited(md->dev, "ch %u: port queue full (%u), packet dropped (q%u is shared)\n",
				     c->rx_ch, MD1_PORT_QLEN, c->q_no);
		return;
	}
	list_add_tail(&p->node, &c->q);		/* qlen < MD1_PORT_QLEN: md1_port_full ran */
	c->qlen++;
	c->rx_pkts++;
	spin_unlock(&c->lock);
	wake_up_all(&c->rq);
}

static int md1_cport_open(struct inode *inode, struct file *file)
{
	/* misc_open set private_data to the miscdevice and holds misc_mtx */
	struct md1_cport *c = container_of(file->private_data, struct md1_cport, misc);
	int ret = 0;

	spin_lock(&c->lock);
	if (c->dying)
		ret = -ENODEV;
	else if (c->opened)
		ret = -EBUSY;			/* PROX:77-78 */
	else
		c->opened = true;
	spin_unlock(&c->lock);
	if (ret)
		return ret;
	kref_get(&c->ref);
	file->private_data = c;
	return stream_open(inode, file);
}

/* port_dev_close (PROX:89-116): drop what is queued, then ask for more */
static int md1_cport_release_file(struct inode *inode, struct file *file)
{
	struct md1_cport *c = file->private_data;
	struct md1_pkt *p, *t;
	LIST_HEAD(drop);
	bool full;

	spin_lock(&c->lock);
	list_splice_init(&c->q, &drop);
	c->rx_drop += c->qlen;
	c->qlen = 0;
	full = c->rx_full;
	c->rx_full = false;
	c->opened = false;
	spin_unlock(&c->lock);
	list_for_each_entry_safe(p, t, &drop, node)
		kfree(p);
	if (full)
		md1_cport_ask_more(c);
	kref_put(&c->ref, md1_cport_release);
	return 0;
}

/* port_dev_read (PROX:118-193): one packet per read, rest kept on a short read */
static ssize_t md1_cport_read(struct file *file, char __user *buf, size_t count, loff_t *ppos)
{
	struct md1_cport *c = file->private_data;
	struct md1_pkt *p;
	bool kick = false;
	size_t n;
	int ret;

	if (mutex_lock_interruptible(&c->read_mutex))
		return -EINTR;
	for (;;) {
		spin_lock(&c->lock);
		if (c->dying) {
			spin_unlock(&c->lock);
			ret = -EIO;
			goto out;
		}
		if (!list_empty(&c->q))
			break;
		spin_unlock(&c->lock);
		if (file->f_flags & O_NONBLOCK) {
			ret = -EAGAIN;			/* PROX:139-140 */
			goto out;
		}
		if (wait_event_interruptible(c->rq, !list_empty_careful(&c->q) ||
					     READ_ONCE(c->dying))) {
			ret = -EINTR;			/* PROX:134-136 */
			goto out;
		}
	}
	p = list_first_entry(&c->q, struct md1_pkt, node);
	list_del(&p->node);
	c->qlen--;
	spin_unlock(&c->lock);

	n = min_t(size_t, count, p->len - p->off);	/* PROX:156-176 */
	if (copy_to_user(buf, p->data + p->off, n)) {
		ret = -EFAULT;
		n = 0;		/* added: the packet is put back unchanged */
	} else {
		ret = n;
		p->off += n;
	}

	spin_lock(&c->lock);
	if (p->off < p->len && !c->dying) {
		list_add(&p->node, &c->q);		/* rest stays first (PROX:186) */
		c->qlen++;
		p = NULL;
	} else if (c->qlen == 0 && c->rx_full) {	/* PROX:167-168 */
		c->rx_full = false;
		kick = true;
	}
	spin_unlock(&c->lock);
	kfree(p);
	if (kick)
		md1_cport_ask_more(c);
out:
	mutex_unlock(&c->read_mutex);
	return ret;
}

static ssize_t md1_cport_write(struct file *file, const char __user *ubuf, size_t count,
			       loff_t *ppos)
{
	struct md1_cport *c = file->private_data;
	bool block = !(file->f_flags & O_NONBLOCK);
	size_t actual;
	u32 pkt_len;
	u8 *pkt;
	int ret;

	if (!count)				/* PROX:206-207 */
		return -EINVAL;
	if (c->user_header) {
		/* PROX:218-226, header supplied by userspace */
		if (count > (c->tx_ch == CCCI_FS_TX ? MD1_FS_WRITE_MAX : MD1_AUD_WRITE_MAX))
			return -ENOMEM;
		if (count < CCCI_HEADER_LEN)	/* added: vendor reads past the buffer */
			return -EINVAL;
		actual = count;
		pkt_len = count;
	} else {
		actual = min_t(size_t, count, MD1_AT_WRITE_MAX);	/* PROX:227-229 */
		pkt_len = actual + CCCI_HEADER_LEN;
	}
	pkt = kmalloc(pkt_len, GFP_KERNEL);	/* bounded by MD1_FS_WRITE_MAX */
	if (!pkt)
		return -ENOMEM;
	if (c->user_header) {
		if (copy_from_user(pkt, ubuf, actual)) {
			ret = -EFAULT;
			goto out;
		}
		/* PROX:248-259 */
		if (actual == CCCI_HEADER_LEN)
			put_unaligned_le32(CCCI_MAGIC_NUM, pkt);
		else
			put_unaligned_le32(actual, pkt + 4);
		put_unaligned_le16(c->tx_ch, pkt + 8);	/* channel only; seq/assert set by TX */
	} else {
		if (copy_from_user(pkt + CCCI_HEADER_LEN, ubuf, actual)) {
			ret = -EFAULT;
			goto out;
		}
		/* PROX:235-240 */
		put_unaligned_le32(0, pkt);
		put_unaligned_le32(actual + CCCI_HEADER_LEN, pkt + 4);
		put_unaligned_le32(c->tx_ch, pkt + 8);
		put_unaligned_le32(0, pkt + 12);
	}

	down_read(&c->life);
	if (c->dead) {
		ret = -EIO;
	} else if (c->tx_ch != CCCI_FS_TX && !READ_ONCE(c->md->hs2_seen)) {
		ret = -ENODEV;			/* PROX:210-216: only FS and RPC before HS2 */
	} else {
		/* non-blocking and full: -EAGAIN, as PROX:284-285 turns -EBUSY into */
		ret = md1_tx(c->md, c->q_no, pkt, pkt_len, block, c);
	}
	up_read(&c->life);
	if (!ret) {
		c->tx_pkts++;
		ret = actual;			/* PROX:288 */
	}
out:
	kfree(pkt);
	return ret;
}

/* port_char_dev_poll (PCHR:33-56) */
static __poll_t md1_cport_poll(struct file *file, struct poll_table_struct *wait)
{
	struct md1_cport *c = file->private_data;
	__poll_t mask = 0;
	bool dying;

	poll_wait(file, &c->rq, wait);
	spin_lock(&c->lock);
	dying = c->dying;
	if (dying)
		mask |= EPOLLERR | EPOLLHUP;
	else if (!list_empty(&c->q))
		mask |= EPOLLIN | EPOLLRDNORM;
	spin_unlock(&c->lock);
	if (dying)
		return mask;
	down_read(&c->life);
	if (!c->dead && (c->tx_ch == CCCI_FS_TX || READ_ONCE(c->md->hs2_seen)) &&
	    md1_tx_room(c->md, c->q_no) > 0)
		mask |= EPOLLOUT | EPOLLWRNORM;
	up_read(&c->life);
	return mask;
}

/* WWAN AT port (at_wwan=1): same packets as /dev/cosmo_md1_at, through the WWAN core */
static int md1_wwan_start(struct wwan_port *port)
{
	struct md1_cport *c = wwan_port_get_drvdata(port);
	int ret = 0;

	spin_lock(&c->lock);
	if (c->dying)
		ret = -ENODEV;
	else if (c->opened)
		ret = -EBUSY;
	else
		c->opened = c->wwan_started = true;
	spin_unlock(&c->lock);
	return ret;
}

static void md1_wwan_stop(struct wwan_port *port)
{
	struct md1_cport *c = wwan_port_get_drvdata(port);

	spin_lock(&c->lock);
	c->opened = c->wwan_started = false;
	spin_unlock(&c->lock);
}

/* called by the WWAN core in process context with its ops mutex held; may sleep */
static int md1_wwan_tx(struct wwan_port *port, struct sk_buff *skb)
{
	struct md1_cport *c = wwan_port_get_drvdata(port);
	u32 n = skb->len;
	u8 *pkt;
	int ret;

	if (!n || n > MD1_AT_WRITE_MAX || skb_is_nonlinear(skb))
		return -EMSGSIZE;
	pkt = kmalloc(n + CCCI_HEADER_LEN, GFP_KERNEL);
	if (!pkt)
		return -ENOMEM;
	put_unaligned_le32(0, pkt);
	put_unaligned_le32(n + CCCI_HEADER_LEN, pkt + 4);
	put_unaligned_le32(c->tx_ch, pkt + 8);
	put_unaligned_le32(0, pkt + 12);
	memcpy(pkt + CCCI_HEADER_LEN, skb->data, n);
	down_read(&c->life);
	if (c->dead)
		ret = -EIO;
	else if (!READ_ONCE(c->md->hs2_seen))
		ret = -ENODEV;
	else
		ret = md1_tx(c->md, c->q_no, pkt, n + CCCI_HEADER_LEN, true, c);
	up_read(&c->life);
	kfree(pkt);
	if (ret)
		return ret;		/* the core frees the skb */
	c->tx_pkts++;
	consume_skb(skb);
	return 0;
}

static const struct wwan_port_ops md1_wwan_ops = {
	.start = md1_wwan_start,
	.stop = md1_wwan_stop,
	.tx = md1_wwan_tx,
};

static const struct file_operations md1_cport_fops = {
	.owner = THIS_MODULE,
	.open = md1_cport_open,
	.release = md1_cport_release_file,
	.read = md1_cport_read,
	.write = md1_cport_write,
	.poll = md1_cport_poll,
	.llseek = noop_llseek,
};

static struct md1_cport *md1_cport_new(struct cosmo_md1 *md, const char *name, u16 rx_ch,
				       u16 tx_ch, u8 q_no, bool user_header)
{
	struct md1_cport *c = kzalloc(sizeof(*c), GFP_KERNEL);

	if (!c)
		return NULL;
	kref_init(&c->ref);
	init_rwsem(&c->life);
	c->md = md;
	spin_lock_init(&c->lock);
	INIT_LIST_HEAD(&c->q);
	init_waitqueue_head(&c->rq);
	mutex_init(&c->read_mutex);
	c->misc.minor = MISC_DYNAMIC_MINOR;
	c->misc.name = name;
	c->misc.fops = &md1_cport_fops;
	c->misc.mode = 0600;
	c->rx_ch = rx_ch;
	c->tx_ch = tx_ch;
	c->q_no = q_no;
	c->user_header = user_header;
	return c;
}

/* teardown, md->lock held: wake everyone with an error, unregister, forget md */
static void md1_cport_kill(struct cosmo_md1 *md, struct md1_cport *c)
{
	if (!c)
		return;
	spin_lock(&c->lock);
	c->dying = true;
	spin_unlock(&c->lock);
	wake_up_all(&c->rq);
	if (c->wport) {
		/* dying is set: push no longer uses the port, a blocked tx leaves md1_tx */
		wwan_remove_port(c->wport);
		spin_lock(&c->lock);
		c->wport = NULL;
		spin_unlock(&c->lock);
		c->registered = false;
		dev_info(md->dev, "WWAN AT port removed\n");
	}
	if (c->registered) {
		misc_deregister(&c->misc);	/* no new open after this (misc_mtx) */
		c->registered = false;
		dev_info(md->dev, "/dev/%s removed\n", c->misc.name);
	}
	down_write(&c->life);			/* writers leave md1_tx on dying/tx_ok */
	c->dead = true;
	c->md = NULL;
	up_write(&c->life);
}

static int md1_tx(struct cosmo_md1 *md, int q, u8 *pkt, u32 len, bool block,
		  struct md1_cport *c)
{
	unsigned long end = jiffies + msecs_to_jiffies(rpc_tx_timeout_ms);
	int ret;

	for (;;) {
		mutex_lock(&md->tx_lock);
		if (!md->tx_ok || md->md_ee || md->wdt_fired)
			ret = -EIO;
		else
			ret = md1_ring_tx_locked(md, q, pkt, len);
		mutex_unlock(&md->tx_lock);
		if (ret != -EAGAIN || !block)
			return ret;
		if (c && READ_ONCE(c->dying))
			return -EIO;
		if (!c && time_after(jiffies, end))
			return -ETIMEDOUT;
		if (msleep_interruptible(2))
			return -EINTR;
	}
}

/* ------------------------------------------------------------------ */
/* RPC (PRPC), REVIEW2.md section 2                                    */
/* ------------------------------------------------------------------ */

struct md1_rpc_arg {
	u32 len;
	const u8 *buf;
};

static void md1_net_remap(struct cosmo_md1 *md, u32 net_if, u32 lhif_q);

struct md1_rpc_reply {
	u32 n;
	u32 len[RPC_MAX_ARG_NUM];
	const void *buf[RPC_MAX_ARG_NUM];
};

static void md1_rpc_put(struct md1_rpc_reply *o, const void *buf, u32 len)
{
	if (o->n < RPC_MAX_ARG_NUM) {
		o->len[o->n] = len;
		o->buf[o->n++] = buf;
	}
}

/* *(unsigned int *)pkt[i].buf, bounded to the bytes the MD sent */
static u32 md1_rpc_u32(const struct md1_rpc_arg *a)
{
	u8 b[4] = { 0 };

	if (a->buf)
		memcpy(b, a->buf, min_t(u32, a->len, 4));
	return get_unaligned_le32(b);
}

/* copy of a fixed-size input struct; missing bytes read as zero (added bound) */
static void md1_rpc_struct(const struct md1_rpc_arg *a, void *dst, u32 size)
{
	memset(dst, 0, size);
	if (a->buf)
		memcpy(dst, a->buf, min(a->len, size));
}

static void md1_printable(char *dst, size_t dsz, const u8 *src, u32 n)
{
	size_t i, m = min_t(size_t, n, dsz - 1);

	for (i = 0; i < m; i++)
		dst[i] = (src[i] >= 0x20 && src[i] < 0x7f) ? src[i] : '.';
	dst[m] = '\0';
}

/*
 * Board data for GPIO and EINT queries. The vendor reads these from its DT
 * (base DTB + the unit's dtbo); this kernel's DT does not carry them, so they
 * are copied here, cell for cell, from the unit's dtbo partition.
 */

/* node "mediatek,gpio_usage_mapping" (DTS:478-480, filled by DTBO fragment@48):
 * name = <&pio N 0>; vendor md view id = cell 1 (PRPC:132), AP id = pio base 0 + N */
static const struct {
	const char *name;
	u32 md_view;
} md1_gpio_usage[] = {
	{ "GPIO_SIM2_SIO", 0x23 },	/* DTBO:1891 */
	{ "GPIO_SIM2_SRST", 0x24 },	/* DTBO:1892 */
	{ "GPIO_SIM2_SCLK", 0x25 },	/* DTBO:1893 */
	{ "GPIO_SIM1_SCLK", 0x26 },	/* DTBO:1894 */
	{ "GPIO_SIM1_SRST", 0x27 },	/* DTBO:1895 */
	{ "GPIO_SIM1_SIO", 0x28 },	/* DTBO:1896 */
	{ "GPIO_SIM1_HOT_PLUG", 0x2f },	/* DTBO:1897 */
};

/* gpio_mapping_table, PRPC:51-62 */
static const char *const md1_gpio_conv[][2] = {
	{ "GPIO_FDD_Band_Support_Detection_1", "GPIO_FDD_BAND_SUPPORT_DETECT_1ST_PIN" },
	{ "GPIO_FDD_Band_Support_Detection_2", "GPIO_FDD_BAND_SUPPORT_DETECT_2ND_PIN" },
	{ "GPIO_FDD_Band_Support_Detection_3", "GPIO_FDD_BAND_SUPPORT_DETECT_3RD_PIN" },
	{ "GPIO_FDD_Band_Support_Detection_4", "GPIO_FDD_BAND_SUPPORT_DETECT_4TH_PIN" },
	{ "GPIO_FDD_Band_Support_Detection_5", "GPIO_FDD_BAND_SUPPORT_DETECT_5TH_PIN" },
	{ "GPIO_FDD_Band_Support_Detection_6", "GPIO_FDD_BAND_SUPPORT_DETECT_6TH_PIN" },
	{ "GPIO_FDD_Band_Support_Detection_7", "GPIO_FDD_BAND_SUPPORT_DETECT_7TH_PIN" },
	{ "GPIO_FDD_Band_Support_Detection_8", "GPIO_FDD_BAND_SUPPORT_DETECT_8TH_PIN" },
	{ "GPIO_FDD_Band_Support_Detection_9", "GPIO_FDD_BAND_SUPPORT_DETECT_9TH_PIN" },
	{ "GPIO_FDD_Band_Support_Detection_A", "GPIO_FDD_BAND_SUPPORT_DETECT_ATH_PIN" },
};

/* get_gpio_id_from_dt (PRPC:121-141) on the table above; s has n bytes, no NUL needed */
static int md1_gpio_from_dt(const char *s, size_t n, int *md_view)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(md1_gpio_usage); i++) {
		if (strlen(md1_gpio_usage[i].name) == n &&
		    !memcmp(s, md1_gpio_usage[i].name, n)) {
			*md_view = md1_gpio_usage[i].md_view;
			return md1_gpio_usage[i].md_view;
		}
	}
	return -1;	/* of_get_named_gpio / of_property_read_u32_index fail, PRPC:134-137 */
}

/* get_md_gpio_info (PRPC:143-178) */
static int md1_gpio_info(const u8 *name, u32 len, int *md_view)
{
	int i;

	if (len >= 4096)			/* PRPC:149-152 */
		return -1;
	for (i = 0; i < ARRAY_SIZE(md1_gpio_conv); i++) {	/* PRPC:109-119, 159-163 */
		if (!strncmp((const char *)name, md1_gpio_conv[i][0], len))
			return md1_gpio_from_dt(md1_gpio_conv[i][1],
						strlen(md1_gpio_conv[i][1]), md_view);
	}
	/* PRPC:164-177: the name as a C string (up to len bytes or the first NUL) */
	return md1_gpio_from_dt((const char *)name, strnlen((const char *)name, len), md_view);
}

/* raw DT cells of the SIM hot-plug EINT nodes */
struct md1_dt_prop {
	const char *name;
	u32 cells[2];
};

static const struct md1_dt_prop md1_sim1_eint_props[] = {	/* DTBO:2075-2087 fragment@66 */
	{ "interrupts", { 0x00, 0x08 } },	/* DTBO:2080 */
	{ "debounce", { 0x00, 0x186a0 } },	/* DTBO:2081 */
	{ "dedicated", { 0x00, 0x00 } },	/* DTBO:2082 */
	{ "src_pin", { 0x00, 0x01 } },		/* DTBO:2083 */
	{ "sockettype", { 0x00, 0x00 } },	/* DTBO:2084 */
};

static const struct {
	const char *name;		/* md_eint_node, PRPC:220-238 */
	bool exists;			/* of_find_node_by_name (case-insensitive) finds it */
	const struct md1_dt_prop *props;
	int nprops;
} md1_eint_nodes[] = {
	{ "MD1_SIM1_HOT_PLUG_EINT", true, md1_sim1_eint_props, ARRAY_SIZE(md1_sim1_eint_props) },
	/* DTS:4310-4311 empty node, no dtbo fragment: every value ERR_SIM_HOT_PLUG_QUERY_TYPE */
	{ "MD1_SIM2_HOT_PLUG_EINT", true, NULL, 0 },
	{ "MD1_SIM3_HOT_PLUG_EINT", false, NULL, 0 },
	{ "MD1_SIM4_HOT_PLUG_EINT", false, NULL, 0 },
};

static const struct {
	const char *prop;
	u32 index;
} md1_eint_struct[SIM_HOT_PLUG_EINT_MAX] = {	/* md_eint_struct, PRPC:208-218 */
	[SIM_HOT_PLUG_EINT_NUMBER] = { "interrupts", 0 },
	[SIM_HOT_PLUG_EINT_DEBOUNCETIME] = { "debounce", 1 },
	[SIM_HOT_PLUG_EINT_POLARITY] = { "interrupts", 1 },
	[SIM_HOT_PLUG_EINT_SENSITIVITY] = { "interrupts", 1 },
	[SIM_HOT_PLUG_EINT_SOCKETTYPE] = { "sockettype", 1 },
	[SIM_HOT_PLUG_EINT_DEDICATEDEN] = { "dedicated", 1 },
	[SIM_HOT_PLUG_EINT_SRCPIN] = { "src_pin", 1 },
};

/* get_eint_attr_val (PRPC:246-289) for one node */
static void md1_eint_attr_val(int node, int val[SIM_HOT_PLUG_EINT_MAX])
{
	int type, i;

	for (type = 0; type < SIM_HOT_PLUG_EINT_MAX; type++) {
		bool found = false;
		u32 value = 0;

		for (i = 0; i < md1_eint_nodes[node].nprops; i++) {
			if (!strcmp(md1_eint_nodes[node].props[i].name, md1_eint_struct[type].prop)) {
				value = md1_eint_nodes[node].props[i].cells[md1_eint_struct[type].index];
				found = true;
			}
		}
		if (!found) {			/* PRPC:255-260 */
			val[type] = ERR_SIM_HOT_PLUG_QUERY_TYPE;
			continue;
		}
		if (type == SIM_HOT_PLUG_EINT_POLARITY) {	/* PRPC:262-281 */
			switch (value) {
			case IRQ_TYPE_EDGE_RISING:
			case IRQ_TYPE_EDGE_FALLING:
			case IRQ_TYPE_LEVEL_HIGH:
			case IRQ_TYPE_LEVEL_LOW:
				val[SIM_HOT_PLUG_EINT_POLARITY] = (value & 0x5) ? 1 : 0;
				val[SIM_HOT_PLUG_EINT_SENSITIVITY] = (value & 0x3) ? 1 : 0;
				break;
			default:
				val[SIM_HOT_PLUG_EINT_POLARITY] = -1;
				val[SIM_HOT_PLUG_EINT_SENSITIVITY] = -1;
				break;
			}
			type++;
		} else if (type == SIM_HOT_PLUG_EINT_DEBOUNCETIME) {
			val[type] = (int)value / 1000;	/* PRPC:282-284, us to ms */
		} else {
			val[type] = value;
		}
	}
}

/* get_eint_attr_DTSVal (PRPC:316-342) */
static int md1_eint_attr(const u8 *name, u32 name_len, u32 type, int *result)
{
	int i, v[SIM_HOT_PLUG_EINT_MAX];

	if (type >= SIM_HOT_PLUG_EINT_MAX)	/* PRPC:324-325 */
		return ERR_SIM_HOT_PLUG_QUERY_TYPE;
	for (i = 0; i < ARRAY_SIZE(md1_eint_nodes); i++) {
		if (!md1_eint_nodes[i].exists)
			continue;
		/* strncmp reads at most name_len bytes of name, all inside the packet */
		if (strncmp((const char *)name, md1_eint_nodes[i].name, name_len))
			continue;
		md1_eint_attr_val(i, v);
		*result = v[type];
		if (v[type] >= 0)
			return 0;
	}
	return ERR_SIM_HOT_PLUG_QUERY_STRING;	/* PRPC:341 */
}

/*
 * AUXADC channel table, g_adc_info[] as mt_auxadc_probe fills it (ADC:1761-1852):
 * one entry per "mediatek,adc_channel" property present, in that order, the
 * rest of the ADC_CHANNEL_MAX entries zero (empty name, channel 0). The unit's
 * overlay (DTBO:1542-1548) has temperature0 = 0, temperature1 = 1 and
 * adc_fdd_rf_params_dynamic_custom_ch = 2; the base DTS has no such node.
 */
static const struct {
	const char *name;
	u32 num;
} md1_adc_info[ADC_CHANNEL_MAX] = {
	{ "ADC_RFTMP", 0 },				/* ADC:1763-1768, DTBO:1544 */
	{ "ADC_APTMP", 1 },				/* ADC:1770-1775, DTBO:1545 */
	{ "ADC_FDD_Rf_Params_Dynamic_Custom", 2 },	/* ADC:1777-1786, DTBO:1546 */
	[3 ... ADC_CHANNEL_MAX - 1] = { "", 0 },	/* static zeroed entries */
};

/* IMM_get_adc_channel_num (ADC:517-535): first entry whose name matches in
 * strncmp(name, entry, len); name has len readable bytes */
static int md1_adc_channel_num(const u8 *name, u32 len)
{
	int i;

	for (i = 0; i < ADC_CHANNEL_MAX; i++)
		if (!strncmp((const char *)name, md1_adc_info[i].name, len))
			return md1_adc_info[i].num;
	return -1;			/* ADC:533-534 */
}

/*
 * get_md_adc_val (PRPC:73-91) = IMM_GetOneChannelValue's *rawdata: the raw
 * 12-bit AUXADC code of one sample (ADC:347-350), not millivolts. Here it
 * comes from module parameter adc_raw[], filled by userspace before 1c.
 */
static int md1_adc_val(struct cosmo_md1 *md, u32 num)
{
	int v;

	if (num >= ADC_CHANNEL_MAX) {
		/* vendor would index channel[16] out of range (ADC:272, 347) */
		dev_err(md->dev, "RPC ADC: modem asked for AUXADC channel %u (>= %d): answering -1\n",
			num, ADC_CHANNEL_MAX);
		return -1;
	}
	v = READ_ONCE(adc_raw[num]);
	if (v < 0 || v > ADC_RAW_MAX) {
		dev_err(md->dev, "RPC ADC: AUXADC channel %u raw value NOT PROVIDED (adc_raw[%u] = %d): answering -1 as the vendor does without AUXADC (PRPC:84-90). Fill adc_raw before 1c (REVIEW3.md section 5)\n",
			num, num, v);
		return -1;
	}
	dev_info(md->dev, "RPC ADC: AUXADC channel %u raw %d (from adc_raw)\n", num, v);
	return v;
}

/* PRPC:425-428, 437-441: adcChMeasSum += get_md_adc_val() adcChMeasCount times,
 * in u32. Every sample here is the same value, so the sum is count * value
 * modulo 2^32, without looping over a count the modem chose. */
static u32 md1_adc_sum(struct cosmo_md1 *md, u32 num, u32 count)
{
	u32 v = (u32)md1_adc_val(md, num);

	return v * count;
}

/* ccci_rpc_get_gpio_adc / _v2 (PRPC:384-507). GPIO levels are not available
 * here (PRPC:64-71 without a GPIO driver); ADC as md1_adc_channel_num/md1_adc_val. */
static void md1_rpc_gpio_adc(struct cosmo_md1 *md, const u8 *in, bool v2, u32 *out)
{
	u32 cnt = v2 ? GPIO_MAX_COUNT_V2 : GPIO_MAX_COUNT;
	u32 req = v2 ? get_unaligned_le16(in) : in[0];
	u32 valid = v2 ? get_unaligned_le16(in + 2) : in[1];
	const u8 *names = in + (v2 ? 4 : 2);
	const u8 *pin_num = names + cnt * GPIO_PIN_NAME_STR_MAX_LEN;
	const u8 *adc = pin_num + cnt * 4;	/* adcChName[33], adcChNum, adcChMeasCount */
	u32 adc_in_num = get_unaligned_le32(adc + ADC_CH_NAME_STR_MAX_LEN);
	u32 meas = get_unaligned_le32(adc + ADC_CH_NAME_STR_MAX_LEN + 4);
	/* vendor strlen(adcChName); bounded to the 33-byte field */
	u32 adc_name_len = strnlen((const char *)adc, ADC_CH_NAME_STR_MAX_LEN);
	u32 *o_num = out, *o_val = out + cnt, *o_adc_num = out + 2 * cnt, *o_adc_sum = o_adc_num + 1;
	u32 i;
	int md_val, num;

	for (i = 0; i < cnt; i++) {
		const char *nm = (const char *)names + i * GPIO_PIN_NAME_STR_MAX_LEN;
		size_t nl = strnlen(nm, GPIO_PIN_NAME_STR_MAX_LEN);	/* vendor: strlen */

		if (!(valid & BIT(i)))
			continue;
		if ((req & (RPC_REQ_GPIO_PIN | RPC_REQ_GPIO_VALUE)) ==
		    (RPC_REQ_GPIO_PIN | RPC_REQ_GPIO_VALUE)) {
			md_val = -1;
			if (md1_gpio_info((const u8 *)nm, nl, &md_val) >= 0) {
				o_num[i] = md_val;
				o_val[i] = (u32)-1;	/* get_md_gpio_val, PRPC:64-71 */
			}
		} else {
			md_val = -1;
			if ((req & RPC_REQ_GPIO_PIN) && md1_gpio_info((const u8 *)nm, nl, &md_val) >= 0)
				o_num[i] = md_val;
			if (req & RPC_REQ_GPIO_VALUE)
				o_val[i] = (u32)-1;
		}
	}
	/* ADC part, PRPC:420-443 (v1) == PRPC:483-506 (v2) */
	if ((req & (RPC_REQ_ADC_PIN | RPC_REQ_ADC_VALUE)) == (RPC_REQ_ADC_PIN | RPC_REQ_ADC_VALUE)) {
		num = md1_adc_channel_num(adc, adc_name_len);
		if (num >= 0) {
			*o_adc_num = num;
			*o_adc_sum = md1_adc_sum(md, num, meas);
		}
	} else {
		if (req & RPC_REQ_ADC_PIN) {
			num = md1_adc_channel_num(adc, adc_name_len);
			if (num >= 0)
				*o_adc_num = num;
		}
		if (req & RPC_REQ_ADC_VALUE)
			*o_adc_sum = md1_adc_sum(md, adc_in_num, meas);
	}
	{
		char s[ADC_CH_NAME_STR_MAX_LEN + 1];

		md1_printable(s, sizeof(s), adc, adc_name_len);
		dev_info(md->dev, "RPC GPIO_ADC ADC part: req 0x%x name \"%s\" in num %u count %u -> num 0x%08x sum 0x%08x\n",
			 req, s, adc_in_num, meas, *o_adc_num, *o_adc_sum);
	}
}

static const char *md1_rpc_name(u32 op)
{
	switch (op) {
	case IPC_RPC_CPSVC_SECURE_ALGO_OP: return "CPSVC_SECURE_ALGO";
	case IPC_RPC_GET_SECRO_OP: return "GET_SECRO";
	case IPC_RPC_GET_TDD_EINT_NUM_OP: return "GET_TDD_EINT_NUM";
	case IPC_RPC_GET_GPIO_NUM_OP: return "GET_GPIO_NUM";
	case IPC_RPC_GET_ADC_NUM_OP: return "GET_ADC_NUM";
	case IPC_RPC_GET_EMI_CLK_TYPE_OP: return "GET_EMI_CLK_TYPE";
	case IPC_RPC_GET_EINT_ATTR_OP: return "GET_EINT_ATTR";
	case IPC_RPC_GET_GPIO_VAL_OP: return "GET_GPIO_VAL";
	case IPC_RPC_GET_ADC_VAL_OP: return "GET_ADC_VAL";
	case IPC_RPC_GET_RF_CLK_BUF_OP: return "GET_RF_CLK_BUF";
	case IPC_RPC_GET_GPIO_ADC_OP: return "GET_GPIO_ADC";
	case IPC_RPC_USIM2NFC_OP: return "USIM2NFC";
	case IPC_RPC_DSP_EMI_MPU_SETTING: return "DSP_EMI_MPU_SETTING";
	case IPC_RPC_CCCI_LHIF_MAPPING: return "CCCI_LHIF_MAPPING";
	case IPC_RPC_DTSI_QUERY_OP: return "DTSI_QUERY";
	case IPC_RPC_QUERY_AP_SYS_PROPERTY: return "QUERY_AP_SYS_PROPERTY";
	case IPC_RPC_TRNG: return "TRNG";
	case IPC_RPC_IT_OP: return "IT";
	default: return "unknown";
	}
}

/*
 * ccci_rpc_work_helper (PRPC:536-1046) for this platform: FEATURE_RF_CLK_BUF,
 * FEATURE_INFORM_NFC_VSIM_CHANGE and CONFIG_MTK_TC1_FEATURE are not defined
 * for MT6771 (mt6771/ccci_config.h, k71v1_64_bsp_defconfig), so 0x4008 and
 * 0x400a take the default branch.
 */
static void md1_rpc_helper(struct cosmo_md1 *md, u32 op, u32 pkt_num,
			   const struct md1_rpc_arg *in, struct md1_rpc_reply *out)
{
	u32 *tmp = md->rpc_tmp;
	int md_val = -1, get_num, ret, val;
	char s[72];

	memset(tmp, 0, sizeof(md->rpc_tmp));
	switch (op) {
	case IPC_RPC_GET_TDD_EINT_NUM_OP:
	case IPC_RPC_GET_GPIO_NUM_OP:
	case IPC_RPC_GET_ADC_NUM_OP:			/* PRPC:551-620 */
		if (pkt_num < 2 || pkt_num > RPC_MAX_ARG_NUM || in[0].len < 1) {
			tmp[0] = FS_PARAM_ERROR;	/* PRPC:559-572, err1 613-619 */
			md1_rpc_put(out, &tmp[0], 4);
			md1_rpc_put(out, &tmp[0], 4);
			break;
		}
		if (op == IPC_RPC_GET_GPIO_NUM_OP) {
			get_num = md1_gpio_info(in[0].buf, in[0].len, &md_val);
			get_num = get_num < 0 ? FS_FUNC_FAIL : md_val;	/* PRPC:586-591 */
		} else if (op == IPC_RPC_GET_ADC_NUM_OP) {
			/* get_md_adc_info (PRPC:98-106, 592-596) on the AUXADC table */
			get_num = md1_adc_channel_num(in[0].buf, in[0].len);
			/*
			 * review: without adc_raw the channel would be announced
			 * and then read as -1; answer as the tested version did
			 * (no AUXADC: -5) until userspace supplies values.
			 */
			if (get_num < 0 || !adc_raw_n)
				get_num = FS_FUNC_FAIL;
		} else {
			/* TDD: get_td_eint_info() is always -1 (PRPC:93-96, 582-585) */
			get_num = FS_FUNC_FAIL;
		}
		md1_printable(s, sizeof(s), in[0].buf, in[0].len);
		dev_info(md->dev, "RPC 0x%04x: name \"%s\" len %u, result %d\n", op, s, in[0].len, get_num);
		tmp[1] = get_num;			/* PRPC:602-608, tmp_data[1] twice */
		md1_rpc_put(out, &tmp[1], 4);
		md1_rpc_put(out, &tmp[1], 4);
		break;

	case IPC_RPC_GET_EMI_CLK_TYPE_OP:		/* PRPC:622-664 */
		/* pkt_num != 0: PARAM_ERROR; else get_dram_type_clk() is -1 (PRPC:203-206) */
		tmp[0] = pkt_num ? FS_PARAM_ERROR : FS_FUNC_FAIL;
		md1_rpc_put(out, &tmp[0], 4);
		md1_rpc_put(out, &tmp[0], 4);
		md1_rpc_put(out, &tmp[0], 4);
		break;

	case IPC_RPC_GET_EINT_ATTR_OP:			/* PRPC:666-729 */
		if (pkt_num < 3 || pkt_num > RPC_MAX_ARG_NUM || in[0].len < 1) {
			tmp[0] = FS_PARAM_ERROR;
			md1_rpc_put(out, &tmp[0], 4);
			md1_rpc_put(out, &tmp[0], 4);
			break;
		}
		val = 0;
		ret = md1_eint_attr(in[0].buf, in[0].len, md1_rpc_u32(&in[2]), &val);
		md1_printable(s, sizeof(s), in[0].buf, in[0].len);
		dev_info(md->dev, "RPC EINT attr \"%s\" len %u (param 1 = %u) type %u: ret %d value %d\n",
			 s, in[0].len, md1_rpc_u32(&in[1]), md1_rpc_u32(&in[2]), ret, val);
		tmp[0] = ret;
		if (!ret) {
			tmp[1] = val;			/* PRPC:702-708: ret, then the 4-byte value */
			md1_rpc_put(out, &tmp[0], 4);
			md1_rpc_put(out, &tmp[1], 4);
		} else {
			md1_rpc_put(out, &tmp[0], 4);	/* err3 PRPC:722-728 */
			md1_rpc_put(out, &tmp[0], 4);
		}
		break;

	case IPC_RPC_GET_GPIO_VAL_OP:
	case IPC_RPC_GET_ADC_VAL_OP:			/* PRPC:805-833 */
		if (pkt_num != 1) {
			tmp[0] = FS_PARAM_ERROR;
		} else if (op == IPC_RPC_GET_ADC_VAL_OP) {
			/* PRPC:818-823: get_md_adc_val(num), raw AUXADC code */
			tmp[0] = (u32)md1_adc_val(md, md1_rpc_u32(&in[0]));
		} else {
			/* get_md_gpio_val without a GPIO driver: -1 (PRPC:64-71) */
			tmp[0] = (u32)-1;
			dev_info(md->dev, "RPC 0x%04x: num %u -> -1 (no GPIO level in this draft)\n",
				 op, md1_rpc_u32(&in[0]));
		}
		md1_rpc_put(out, &tmp[0], 4);
		md1_rpc_put(out, &tmp[0], 4);
		break;

	case IPC_RPC_GET_GPIO_ADC_OP:			/* PRPC:835-892 */
		if (pkt_num != 1 || (in[0].len != GPIO_ADC_IN_V1_LEN &&
				     in[0].len != GPIO_ADC_IN_V2_LEN)) {
			tmp[0] = FS_PARAM_ERROR;	/* PRPC:843-853, 882-890 */
			md1_rpc_put(out, &tmp[0], 4);
			md1_rpc_put(out, &tmp[0], 4);
			break;
		}
		{
			bool v2 = in[0].len == GPIO_ADC_IN_V2_LEN;
			u32 olen = v2 ? GPIO_ADC_OUT_V2_LEN : GPIO_ADC_OUT_V1_LEN;

			tmp[0] = 0;
			memset(&tmp[1], 0x0f, olen);	/* PRPC:864, 878 "0xF for failure" */
			md1_rpc_gpio_adc(md, in[0].buf, v2, &tmp[1]);
			dev_info(md->dev, "RPC GPIO_ADC %s: req 0x%x valid 0x%x\n", v2 ? "v2" : "v1",
				 v2 ? get_unaligned_le16(in[0].buf) : in[0].buf[0],
				 v2 ? get_unaligned_le16(in[0].buf + 2) : in[0].buf[1]);
			md1_rpc_put(out, &tmp[0], 4);
			md1_rpc_put(out, &tmp[1], olen);
		}
		break;

	case IPC_RPC_CCCI_LHIF_MAPPING:			/* PRPC:925-954 */
		if (pkt_num != 1) {
			tmp[0] = FS_PARAM_ERROR;
		} else {
			u32 m[2];

			md1_rpc_struct(&in[0], m, sizeof(m));
			/* ccci_rpc_remap_queue PRPC:509-534; the answer is 0/0 in every case (PRPC:945-951) */
			dev_info(md->dev, "RPC LHIF mapping: net_if %u lhif_q %u\n", m[0], m[1]);
			md1_net_remap(md, m[0], m[1]);
			tmp[0] = 0;
		}
		md1_rpc_put(out, &tmp[0], 4);
		md1_rpc_put(out, &tmp[0], 4);
		break;

	case IPC_RPC_DTSI_QUERY_OP:			/* PRPC:955-983 */
		if (pkt_num != 1) {
			tmp[0] = FS_PARAM_ERROR;
			md1_rpc_put(out, &tmp[0], 4);
			md1_rpc_put(out, &tmp[0], 4);
			break;
		}
		{
			u8 dtsi[DTSI_IN_LEN];

			md1_rpc_struct(&in[0], dtsi, sizeof(dtsi));
			md1_printable(s, sizeof(s), dtsi + 2, 64);
			tmp[0] = 0;
			/* PRPC:980: output 0xF..., then get_md_dtsi_val finds no
			 * "mediatek,md_attr_node" (absent in DTS and DTBO) and returns (PRPC:356-360) */
			memset(&tmp[1], 0x0f, DTSI_OUT_LEN);
			dev_info(md->dev, "RPC DTSI query req %u index %u \"%s\": node mediatek,md_attr_node absent, retValue 0x0f0f0f0f\n",
				 dtsi[0], dtsi[1], s);
			md1_rpc_put(out, &tmp[0], 4);
			md1_rpc_put(out, &tmp[1], DTSI_OUT_LEN);
		}
		break;

	case IPC_RPC_TRNG:				/* PRPC:984-1009 */
		if (pkt_num != 1) {
			tmp[0] = FS_PARAM_ERROR;
			md1_rpc_put(out, &tmp[0], 4);
			md1_rpc_put(out, &tmp[0], 4);
			break;
		}
		/* vendor: mt_secure_call_ret1(MTK_SIP_KERNEL_GET_RND, TRNG_MAGIC) (PRPC:999-1000);
		 * here the kernel RNG, no SMC */
		tmp[0] = 0;
		tmp[1] = get_random_u32();
		md1_rpc_put(out, &tmp[0], 4);
		md1_rpc_put(out, &tmp[1], 4);
		break;

	case IPC_RPC_IT_OP:				/* PRPC:1010-1033 */
		tmp[0] = 1;
		tmp[1] = 0xa5a5;
		md1_rpc_put(out, &tmp[0], 4);
		md1_rpc_put(out, &tmp[1], 4);
		break;

	default:					/* PRPC:1035-1041 */
		tmp[0] = FS_NO_OP;
		md1_rpc_put(out, &tmp[0], sizeof(int));
		break;
	}
}

static void md1_rpc_log_args(struct cosmo_md1 *md, const char *dir, unsigned int no,
			     u32 n, const u32 *lens, const void *const *bufs)
{
	char s[72];
	u32 i;

	for (i = 0; i < n; i++) {
		const u8 *b = bufs[i];

		if (lens[i] == 4) {
			dev_info(md->dev, "RPC #%u %s[%u] len 4: 0x%08x (%d)\n", no, dir, i,
				 get_unaligned_le32(b), (int)get_unaligned_le32(b));
		} else {
			md1_printable(s, sizeof(s), b, lens[i]);
			dev_info(md->dev, "RPC #%u %s[%u] len %u: %*ph \"%s\"\n", no, dir, i, lens[i],
				 (int)min_t(u32, lens[i], 32), b, s);
		}
	}
}

/* rpc_msg_handler (PRPC:1048-1147), rx_lock held */
static void md1_rpc_handle(struct cosmo_md1 *md, const u8 *pkt, u32 len)
{
	struct md1_rpc_arg in[RPC_MAX_ARG_NUM] = {};
	struct md1_rpc_reply out = {};
	u32 lens[RPC_MAX_ARG_NUM] = {};
	const void *bufs[RPC_MAX_ARG_NUM] = {};
	u32 rsv, op, para_num, data_len, off, al, i;
	unsigned int no = md->rpc_count++;
	u8 *tx = md->rpc_tx, *p;
	int ret;

	if (len > RPC_MAX_BUF_SIZE) {			/* PRPC:1063-1066 */
		dev_err(md->dev, "RPC #%u: invalid RPC buffer size 0x%x/0x%x: dropped\n",
			no, len, RPC_MAX_BUF_SIZE);
		return;
	}
	if (len < CCCI_HEADER_LEN + 8) {		/* added */
		dev_err(md->dev, "RPC #%u: %u bytes, no op/para_num: dropped\n", no, len);
		return;
	}
	rsv = get_unaligned_le32(pkt + 12);
	op = get_unaligned_le32(pkt + 16);
	para_num = get_unaligned_le32(pkt + 20);
	if (rsv > RPC_REQ_BUFFER_NUM || para_num > RPC_MAX_ARG_NUM) {	/* PRPC:1067-1072 */
		dev_err(md->dev, "RPC #%u: invalid RPC index %u/%u: dropped\n", no, rsv, para_num);
		return;
	}
	off = CCCI_HEADER_LEN + 8;			/* PRPC:1074-1092 */
	data_len = 8;
	for (i = 0; i < para_num; i++) {
		if (off + 4 > len) {			/* added */
			dev_err(md->dev, "RPC #%u: parameter %u outside the packet: dropped\n", no, i);
			return;
		}
		in[i].len = get_unaligned_le32(pkt + off);
		if (in[i].len >= len) {			/* PRPC:1078-1081 */
			dev_err(md->dev, "RPC #%u: invalid packet length in parse %u: dropped\n",
				no, in[i].len);
			return;
		}
		if (data_len + 4 + in[i].len > RPC_MAX_BUF_SIZE) {	/* PRPC:1082-1086 */
			dev_err(md->dev, "RPC #%u: buffer overflow in parse: dropped\n", no);
			return;
		}
		if (in[i].len > len - off - 4) {	/* added: data must be inside the packet */
			dev_err(md->dev, "RPC #%u: parameter %u data outside the packet: dropped\n",
				no, i);
			return;
		}
		in[i].buf = pkt + off + 4;
		al = ALIGN(in[i].len, 4);
		off += 4 + al;
		data_len += 4 + al;
		lens[i] = in[i].len;
		bufs[i] = in[i].buf;
	}
	dev_info(md->dev, "RPC #%u request: op 0x%04x (%s), buffer index %u, %u parameters\n",
		 no, op, md1_rpc_name(op), rsv, para_num);
	md1_rpc_log_args(md, "in", no, para_num, lens, bufs);

	if (md->md_ee || md->wdt_fired) {
		dev_err(md->dev, "RPC #%u: modem exception or WDT seen, not answered\n", no);
		return;
	}
	if (op == IPC_RPC_QUERY_AP_SYS_PROPERTY) {
		/* PRPC:1227-1248: matched to the userspace ccci_rpc port, not the kernel one */
		dev_warn(md->dev, "RPC #%u: op 0x400f goes to userspace ccci_rpc in the vendor stack; no such daemon here: NOT answered\n",
			 no);
		return;
	}

	md1_rpc_helper(md, op, para_num, in, &out);

	/* write back, PRPC:1100-1136 */
	put_unaligned_le32(op | RPC_API_RESP_ID, tx + CCCI_HEADER_LEN);
	put_unaligned_le32(out.n, tx + CCCI_HEADER_LEN + 4);
	data_len = 8;
	p = tx + CCCI_HEADER_LEN + 8;
	for (i = 0; i < out.n; i++) {
		if (data_len + 4 + ALIGN(out.len[i], 4) > RPC_MAX_BUF_SIZE) {	/* PRPC:1105-1109, checked on the padded length */
			dev_err(md->dev, "RPC #%u: overflow in write: not answered\n", no);
			return;
		}
		put_unaligned_le32(out.len[i], p);
		p += 4;
		al = ALIGN(out.len[i], 4);
		memcpy(p, out.buf[i], out.len[i]);
		memset(p + out.len[i], 0, al - out.len[i]);	/* added: pad bytes zero */
		p += al;
		data_len += 4 + al;
	}
	data_len += CCCI_HEADER_LEN;			/* PRPC:1126 */
	put_unaligned_le32(get_unaligned_le32(pkt), tx);	/* data[0] as received */
	put_unaligned_le32(data_len, tx + 4);		/* PRPC:1133 */
	put_unaligned_le32(CCCI_RPC_TX, tx + 8);	/* PRPC:1132; seq/assert by md1_tx */
	put_unaligned_le32(rsv, tx + 12);		/* reserved (buffer index) unchanged */

	dev_info(md->dev, "RPC #%u answer: op 0x%08x, %u parameters, %u bytes\n",
		 no, op | RPC_API_RESP_ID, out.n, data_len);
	md1_rpc_log_args(md, "out", no, out.n, out.len, out.buf);
	ret = md1_tx(md, MD1_Q_RPC, tx, data_len, true, NULL);	/* PRPC:1138 blocking */
	if (ret)
		dev_err(md->dev, "RPC #%u: answer not sent (%d)\n", no, ret);
	else
		md->rpc_answered++;
}

/* before 1d: keep the request (bounded) so 1d can answer it */
static void md1_rpc_keep(struct cosmo_md1 *md, const u8 *pkt, u32 len)
{
	struct md1_pkt *p;

	if (len > RPC_MAX_BUF_SIZE || md->rpc_backlog_n >= RPC_BACKLOG_MAX) {
		dev_err(md->dev, "RPC request of %u bytes not kept (backlog %u): it will not be answered\n",
			len, md->rpc_backlog_n);
		return;
	}
	p = kmalloc(struct_size(p, data, len), GFP_KERNEL);
	if (!p)
		return;
	p->len = len;
	p->off = 0;
	memcpy(p->data, pkt, len);
	list_add_tail(&p->node, &md->rpc_backlog);
	md->rpc_backlog_n++;
}

/* ------------------------------------------------------------------ */
/* Control, system and status channels                                 */
/* ------------------------------------------------------------------ */

/* proxy_send_msg_to_md (PROX:824-875): header-only message, txq 0 (PCFG:173-176) */
static int md1_send_msg(struct cosmo_md1 *md, u16 ch, u32 msg, u32 resv)
{
	u8 h[CCCI_HEADER_LEN];

	if (ch == CCCI_SYSTEM_TX && !md->hs2_seen)	/* PROX:844-845 */
		return -EAGAIN;
	put_unaligned_le32(CCCI_MAGIC_NUM, h);
	put_unaligned_le32(msg, h + 4);
	put_unaligned_le32(ch, h + 8);
	put_unaligned_le32(resv, h + 12);
	return md1_tx(md, MD1_Q_CTRL, h, sizeof(h), true, NULL);
}

/* ccci_fsm_recv_control_packet (FSM:655-708) */
static void md1_ctrl_msg(struct cosmo_md1 *md, const u8 *pkt)
{
	u32 d1 = get_unaligned_le32(pkt + 4), rsv = get_unaligned_le32(pkt + 12);

	switch (d1) {
	case MD_INIT_START_BOOT:			/* FSM:668-673 */
		if (rsv == MD_INIT_CHK_ID)
			dev_warn(md->dev, "control: HS1 on a ring queue after HS1: ignored\n");
		else
			dev_info(md->dev, "control: HS2, MD READY, %lld ms after 1c [FSM:268-274]\n",
				 ktime_ms_delta(ktime_get(), md->t_1c));
		break;
	case MD_EX:
	case MD_EX_REC_OK:
	case MD_EX_PASS:
	case CCCI_DRV_VER_ERROR:			/* FSM:674-679 */
		/* TODO (out of scope): fsm_ee_message_handler, ccci_fsm_ee.c */
		md->md_ee = true;
		dev_err(md->dev, "control: MD exception message 0x%x (reserved 0x%08x): nothing more is sent; run \"off\"\n",
			d1, rsv);
		break;
	case C2K_HB_MSG:
	case C2K_FLOW_CTRL_MSG:				/* FSM:681-684, 697-699 */
		dev_info(md->dev, "control: message 0x%x reserved 0x%x logged only\n", d1, rsv);
		break;
	default:					/* FSM:700-702 */
		dev_err(md->dev, "control: unknown control message 0x%x\n", d1);
		break;
	}
}

/* sys_msg_handler (PSYS:128-175) */
static void md1_sys_msg(struct cosmo_md1 *md, const u8 *pkt)
{
	u32 d1 = get_unaligned_le32(pkt + 4), rsv = get_unaligned_le32(pkt + 12);
	int ret;

	switch (d1) {
	case TEST_MSG_ID_MD2AP:
	case TEST_MSG_ID_L1CORE_MD2AP:			/* PSYS:140-145, 38-50 */
		if (!md->rpc_on) {
			dev_info(md->dev, "system: echo test 0x%x before 1d: not answered\n", d1);
			break;
		}
		ret = md1_send_msg(md, CCCI_SYSTEM_TX, d1 == TEST_MSG_ID_MD2AP ?
				   TEST_MSG_ID_AP2MD : TEST_MSG_ID_L1CORE_AP2MD, rsv);
		dev_info(md->dev, "system: echo test 0x%x data 0x%08x answered (%d)\n", d1, rsv, ret);
		break;
	case MD_GET_BATTERY_INFO:			/* PSYS:170-172, 118-126 */
		/* TODO: battery voltage source; vendor always answers */
		dev_warn(md->dev, "system: MD_GET_BATTERY_INFO: no battery voltage in this draft, NOT answered\n");
		break;
	default:
		/* PSYS:136-169: abandoned, or a callback another vendor driver registered */
		dev_info(md->dev, "system: message 0x%x reserved 0x%08x: logged only (vendor: callback or nothing)\n",
			 d1, rsv);
		break;
	}
}

/* proxy_dispatch_recv_skb (PROX:881-990) by channel; rx_lock held */
static void md1_dispatch(struct cosmo_md1 *md, int q, const u8 *pkt, u32 len)
{
	u16 ch = get_unaligned_le16(pkt + 8);

	switch (ch) {
	case CCCI_CONTROL_RX:
		md1_ctrl_msg(md, pkt);
		break;
	case CCCI_SYSTEM_RX:
		md1_sys_msg(md, pkt);
		break;
	case CCCI_STATUS_RX:
		/* ccci_fsm_recv_status_packet (fsm/ccci_fsm_poller.c:124-139): AP polls only
		 * with an MD logger running; nothing to answer */
		break;
	case CCCI_RPC_RX:
		if (md->rpc_on)
			md1_rpc_handle(md, pkt, len);
		else
			md1_rpc_keep(md, pkt, len);
		break;
	case CCCI_FS_RX:
	case CCCI_UART2_RX:
		md1_cport_push(md, md1_cport_of(md, ch), pkt, len);
		break;
	case CCCI_PCM_RX:
		/* port_char.c:167-171: kept even while closed; no port: logged as dropped */
		if (md->aud_port)
			md1_cport_push(md, md->aud_port, pkt, len);
		break;
	default:
		/* IMS ports: kept while closed like ccci_aud; no port: logged as dropped */
		if (md1_cport_of(md, ch))
			md1_cport_push(md, md1_cport_of(md, ch), pkt, len);
		break;
	}
}

/* ------------------------------------------------------------------ */
/* CLDMA, the network HIF (MD_GENERATION 6293), REVIEW3.md            */
/* ------------------------------------------------------------------ */

/*
 * Descriptors, CLDH:252-295. All fields are naturally aligned, so no
 * __packed is needed; the size is checked below. The msb byte holds bits
 * [35:32] of the data/BD pointer in [3:0] and of the next pointer in [7:4]
 * (CLD:143-251). Byte 1 was a checksum on older CLDMA and is a debug
 * marker on 6293 (CLDH:254, 269): 1 = queued, 2 = done.
 */
struct md1_tgpd {
	u8 flags;		/* HWO, BDP, IOC */
	u8 dbg;
	u8 msb;
	u8 netif;		/* ccmni index, CLD:2126 */
	__le32 next;
	__le32 data;		/* first TBD when BDP is set */
	__le16 len;
	__le16 psn;
};

struct md1_rgpd {
	u8 flags;
	u8 dbg;
	__le16 allow_len;
	__le32 next;
	__le32 data;
	__le16 len;		/* written by the hardware */
	u8 msb;
	u8 rsv;
};

struct md1_tbd {
	u8 flags;		/* EOL */
	u8 dbg;
	u8 msb;
	u8 rsv;
	__le32 next;
	__le32 data;
	__le16 len;
	__le16 rsv2;
};

static_assert(sizeof(struct md1_tgpd) == CL_DESC_LEN);
static_assert(sizeof(struct md1_rgpd) == CL_DESC_LEN);
static_assert(sizeof(struct md1_tbd) == CL_DESC_LEN);

struct md1_cl_req {		/* struct cldma_request, CLDH:67-77 */
	void *gpd;
	dma_addr_t gpd_addr;
	struct md1_tbd *bd;	/* TX only: one TBD per TGPD (linear skb) */
	dma_addr_t bd_addr;
	struct sk_buff *skb;
	dma_addr_t data;	/* data_buffer_ptr_saved */
	u32 data_len;
};

struct md1_cl_txq {		/* struct md_cd_queue, OUT, CLDH:140-199 */
	struct md1_cldma *cl;
	u8 index;
	spinlock_t ring_lock;	/* ring_lock: requests, budget, indices */
	struct md1_cl_req req[CL_TX_RING_LEN];
	void *mem;
	dma_addr_t mem_dma;
	unsigned int done, xmit;	/* tr_done, tx_xmit */
	int budget;
	struct delayed_work work;	/* cldma_tx_work */
	unsigned long sent, freed, busy;
};

struct md1_cl_rxq {
	struct md1_cl_req req[CL_RX_RING_LEN];
	void *mem;
	dma_addr_t mem_dma;
	unsigned int done;	/* tr_done == rx_refill, CLD:607-629 */
	struct delayed_work work;	/* rxq0 tasklet / cldma_rx_work */
};

enum { CL_ALL_CLEAR, CL_ONCE_MORE, CL_LOW_MEMORY };	/* CLDH:312-316 */

struct md1_cldma {		/* struct md_cd_ctrl, CLDH:203-250 */
	struct cosmo_md1 *md;
	struct md1_cl_txq txq[CL_TXQ_NUM];
	struct md1_cl_rxq rxq;
	struct workqueue_struct *wq;
	/* under md->cl_lock */
	u16 txq_active, rxq_active;
	bool txq_started;
	bool started;		/* cldma_start ran; hardware may own descriptors */
	bool running;		/* ISR and works may touch registers */
	unsigned int irq_idle;
	u16 tx_seq[MD1_SEQ_CH];	/* traffic_info.seq_nums[OUT] of the CLDMA HIF */
	unsigned int rx_logged, tx_logged;
	unsigned long irqs, rx_pkts, rx_bytes, rx_drop_len, rx_drop_netif, rx_drop_nodev,
		      rx_nomem, tx_err_irq, rx_err_irq;
};

static bool md1_cl_regs_ok(struct cosmo_md1 *md)
{
	/* the CLDMA blocks are AP-side; they need cldma-bclk (enabled with the other clocks in 1a) */
	return md->cl_hw_ok && md->clks_on;
}

/* traced write for the reset/start/stop sequences */
static void md1_cl_wr(struct cosmo_md1 *md, void __iomem *base, u32 off, u32 val, const char *src)
{
	writel(val, base + off);
	md1_trace(md, "W CLDMA_%s+0x%03x = 0x%08x [%s]\n", base == md->cl_ao ? "AO" : "PD", off,
		  val, src);
}

/* cldma_write32_ao_misc, CLD:124-141 (6293: L2RIMCR0/L2RIMSR0 behave as plain RW) */
static void md1_cl_ao_misc(struct cosmo_md1 *md, u32 reg, u32 val)
{
	u32 reg2 = reg == CL_AO_L2RIMSR0 ? CL_AO_L2RIMCR0 : CL_AO_L2RIMSR0;

	writel(readl(md->cl_ao + reg2) & ~val, md->cl_ao + reg2);
	writel(val, md->cl_ao + reg);
}

/* cldma_reg_bit_gather / _scatter, CLD:435-460: L2RISAR0 bits sit at 0, 8, 16, 24 */
static u32 md1_cl_gather(u32 s)
{
	u32 g = 0, i = 0;

	while (s) {
		g |= (s & 1) << i;
		s >>= 8;
		i++;
	}
	return g;
}

static u32 md1_cl_scatter(u32 g)
{
	u32 s = 0, i = 0;

	while (g && i < 4) {
		s |= (g & 1) << (8 * i);
		g >>= 1;
		i++;
	}
	return s;
}

/* cldma_reg_set_4msb_val, CREG:165-175 */
static void md1_cl_set_4msb(void __iomem *reg, int idx, dma_addr_t addr)
{
	u32 v = readl(reg);

	v &= ~(0xfU << (idx * 4));
	v |= (u32)((upper_32_bits(addr) & 0xf) << (idx * 4));
	writel(v, reg);
}

/* low 32 bits into the field, bits [35:32] into msb (low or high nibble), CLD:143-251 */
static void md1_desc_ptr(__le32 *field, u8 *msb, bool next, dma_addr_t a)
{
	u8 m = READ_ONCE(*msb), n = upper_32_bits(a) & 0xf;

	WRITE_ONCE(*field, cpu_to_le32(lower_32_bits(a)));
	m = next ? (m & 0x0f) | (n << 4) : (m & 0xf0) | n;
	WRITE_ONCE(*msb, m);
}

static void md1_cl_irq_enable(struct cosmo_md1 *md)	/* CLD:1277-1281 */
{
	if (atomic_cmpxchg(&md->cl_irq_on, 0, 1) == 0)
		enable_irq(md->cl_irq);
}

static void md1_cl_irq_disable(struct cosmo_md1 *md)	/* CLD:1283-1287 */
{
	if (atomic_cmpxchg(&md->cl_irq_on, 1, 0) == 1)
		disable_irq(md->cl_irq);
}

static void md1_cl_irq_disable_nosync(struct cosmo_md1 *md)	/* CLD:1289-1297 */
{
	if (atomic_cmpxchg(&md->cl_irq_on, 1, 0) == 1)
		disable_irq_nosync(md->cl_irq);
}

static void md1_cldma_free(struct cosmo_md1 *md, struct md1_cldma *cl)
{
	int q, i;

	for (q = 0; q < CL_TXQ_NUM; q++) {
		struct md1_cl_txq *t = &cl->txq[q];

		for (i = 0; i < CL_TX_RING_LEN; i++) {
			if (!t->req[i].skb)
				continue;
			dma_unmap_single(md->dev, t->req[i].data, t->req[i].data_len, DMA_TO_DEVICE);
			dev_kfree_skb_any(t->req[i].skb);
			t->req[i].skb = NULL;
		}
		if (t->mem)
			dma_free_coherent(md->dev, 2 * CL_TX_RING_LEN * CL_DESC_LEN, t->mem,
					  t->mem_dma);
	}
	for (i = 0; i < CL_RX_RING_LEN; i++) {
		if (!cl->rxq.req[i].skb)
			continue;
		dma_unmap_single(md->dev, cl->rxq.req[i].data, CL_RX_BUF, DMA_FROM_DEVICE);
		kfree_skb(cl->rxq.req[i].skb);
		cl->rxq.req[i].skb = NULL;
	}
	if (cl->rxq.mem)
		dma_free_coherent(md->dev, CL_RX_RING_LEN * CL_DESC_LEN, cl->rxq.mem,
				  cl->rxq.mem_dma);
	if (cl->wq)
		destroy_workqueue(cl->wq);
	kvfree(cl);
}

static void md1_cl_tx_work(struct work_struct *work);
static void md1_cl_rx_work(struct work_struct *work);

/*
 * md_cd_late_init (CLD:2510-2577) with cldma_tx_ring_init (RING_GPD_BD,
 * CLD:1164-1197) and cldma_rx_ring_init (CLD:1097-1137), plus the clear
 * of md_cd_start (SYS1:368-369, CLD:1793-1866): a fresh ring is already in
 * the cleared state. One TBD per TGPD: TX skbs are linearised (REVIEW3.md).
 * Nothing touches the hardware here.
 */
static int md1_cldma_alloc(struct cosmo_md1 *md)
{
	struct md1_cldma *cl;
	int q, i;

	if (!md->cl_hw_ok) {
		dev_err(md->dev, "CLDMA: registers, IRQ or DMA mask not available (see probe log)\n");
		return -ENODEV;
	}
	if (!md1_cl_regs_ok(md)) {
		dev_err(md->dev, "CLDMA: clocks are off (stage 1a not done); refusing\n");
		return -EIO;
	}
	if (md->cl)
		return 0;
	cl = kvzalloc(sizeof(*cl), GFP_KERNEL);
	if (!cl)
		return -ENOMEM;
	cl->md = md;
	cl->wq = alloc_ordered_workqueue("cosmo-md1-cldma", WQ_MEM_RECLAIM | WQ_HIGHPRI);
	if (!cl->wq)
		goto nomem;

	for (q = 0; q < CL_TXQ_NUM; q++) {
		struct md1_cl_txq *t = &cl->txq[q];

		t->cl = cl;
		t->index = q;
		spin_lock_init(&t->ring_lock);
		INIT_DELAYED_WORK(&t->work, md1_cl_tx_work);
		/* TGPDs first, then the TBDs, 16 bytes each, 16-byte aligned */
		t->mem = dma_alloc_coherent(md->dev, 2 * CL_TX_RING_LEN * CL_DESC_LEN, &t->mem_dma,
					    GFP_KERNEL);
		if (!t->mem)
			goto nomem;
		for (i = 0; i < CL_TX_RING_LEN; i++) {
			struct md1_cl_req *r = &t->req[i];
			struct md1_tgpd *g;

			r->gpd = (u8 *)t->mem + i * CL_DESC_LEN;
			r->gpd_addr = t->mem_dma + i * CL_DESC_LEN;
			r->bd = (void *)((u8 *)t->mem + (CL_TX_RING_LEN + i) * CL_DESC_LEN);
			r->bd_addr = t->mem_dma + (CL_TX_RING_LEN + i) * CL_DESC_LEN;
			g = r->gpd;
			g->flags = GPD_IOC | GPD_BDP;			/* CLD:1170 0x82 */
			md1_desc_ptr(&g->data, &g->msb, false, r->bd_addr);	/* CLD:1186 */
			md1_desc_ptr(&g->next, &g->msb, true,		/* CLD:1174, 1195 */
				     t->mem_dma + ((i + 1) % CL_TX_RING_LEN) * CL_DESC_LEN);
			r->bd->flags = BD_EOL;				/* CLD:1193 */
		}
		t->done = 0;
		t->xmit = 0;
		t->budget = CL_TX_RING_LEN;				/* CLD:1218 */
	}

	cl->rxq.mem = dma_alloc_coherent(md->dev, CL_RX_RING_LEN * CL_DESC_LEN, &cl->rxq.mem_dma,
					 GFP_KERNEL);
	if (!cl->rxq.mem)
		goto nomem;
	INIT_DELAYED_WORK(&cl->rxq.work, md1_cl_rx_work);
	for (i = 0; i < CL_RX_RING_LEN; i++) {
		struct md1_cl_req *r = &cl->rxq.req[i];
		struct md1_rgpd *g;
		struct sk_buff *skb;
		dma_addr_t a;

		r->gpd = (u8 *)cl->rxq.mem + i * CL_DESC_LEN;
		r->gpd_addr = cl->rxq.mem_dma + i * CL_DESC_LEN;
		skb = __netdev_alloc_skb(NULL, CL_RX_BUF, GFP_KERNEL);
		if (!skb)
			goto nomem;
		a = dma_map_single(md->dev, skb->data, CL_RX_BUF, DMA_FROM_DEVICE);
		if (dma_mapping_error(md->dev, a)) {
			kfree_skb(skb);
			goto nomem;
		}
		r->skb = skb;
		r->data = a;
		r->data_len = CL_RX_BUF;
		g = r->gpd;
		md1_desc_ptr(&g->data, &g->msb, false, a);		/* CLD:1124 */
		g->allow_len = cpu_to_le16(CL_RX_BUF);			/* CLD:1125 */
		md1_desc_ptr(&g->next, &g->msb, true,			/* CLD:1130, 1135 */
			     cl->rxq.mem_dma + ((i + 1) % CL_RX_RING_LEN) * CL_DESC_LEN);
		g->flags = GPD_IOC | GPD_HWO;				/* CLD:1126 0x81 */
	}
	cl->rxq.done = 0;
	wmb();	/* descriptors complete before any address reaches the hardware */
	md->cl = cl;
	dev_info(md->dev, "CLDMA: rings allocated: %d TX queues x %d TGPD+TBD, RX q0 %d RGPD x %d bytes; TX ring q0 at %pad, RX ring at %pad\n",
		 CL_TXQ_NUM, CL_TX_RING_LEN, CL_RX_RING_LEN, CL_RX_BUF, &cl->txq[0].mem_dma,
		 &cl->rxq.mem_dma);
	return 0;

nomem:
	dev_err(md->dev, "CLDMA: ring allocation failed\n");
	md1_cldma_free(md, cl);
	return -ENOMEM;
}

/* cldma_reset, 6293 branch, CLD:1688-1724 (no queue started, register writes only) */
static void md1_cldma_reset(struct cosmo_md1 *md)
{
	struct md1_cldma *cl = md->cl;
	unsigned long flags;
	u32 v;

	spin_lock_irqsave(&md->cl_lock, flags);
	memset(cl->tx_seq, 0, sizeof(cl->tx_seq));	/* CLD:1696 ccci_reset_seq_num */
	md1_cl_wr(md, md->cl_ao, CL_AO_DL_MTU_SIZE, CL_DL_MTU, "CLD:1718");
	v = readl(md->cl_ao + CL_AO_SO_CFG);
	md1_cl_wr(md, md->cl_ao, CL_AO_SO_CFG, v | 0x1, "CLD:1721-1722");
	/* added read-back (CLD:1781-1782 does the same check in the EE path) */
	dev_info(md->dev, "CLDMA reset: SO_CFG 0x%08x (was 0x%08x) DL_MTU %u\n",
		 readl(md->cl_ao + CL_AO_SO_CFG), v, readl(md->cl_ao + CL_AO_DL_MTU_SIZE));
	spin_unlock_irqrestore(&md->cl_lock, flags);
}

/* cldma_start, CLD:1726-1769 */
static void md1_cldma_start(struct cosmo_md1 *md)
{
	struct md1_cldma *cl = md->cl;
	unsigned long flags;
	int q;

	spin_lock_irqsave(&md->cl_lock, flags);
	cl->running = true;
	cl->started = true;
	cl->irq_idle = 0;
	cl->rx_logged = 0;
	cl->tx_logged = 0;
	spin_unlock_irqrestore(&md->cl_lock, flags);
	md1_cl_irq_enable(md);					/* CLD:1733 */

	spin_lock_irqsave(&md->cl_lock, flags);
	for (q = 0; q < CL_TXQ_NUM; q++) {			/* CLD:1736-1742 */
		dma_addr_t a = cl->txq[q].req[cl->txq[q].done].gpd_addr;

		md1_cl_wr(md, md->cl_pd, CL_PD_UL_START_ADDR(q), lower_32_bits(a), "CREG:189");
		md1_cl_set_4msb(md->cl_pd + CL_PD_UL_START_ADDR_4MSB, q, a);	/* CREG:190 */
		md1_cl_wr(md, md->cl_ao, CL_AO_UL_START_ADDR_BK(q), lower_32_bits(a), "CREG:195");
		md1_cl_set_4msb(md->cl_ao + CL_AO_UL_START_ADDR_BK_4MSB, q, a);	/* CREG:196 */
	}
	{							/* CLD:1743-1747 */
		dma_addr_t a = cl->rxq.req[cl->rxq.done].gpd_addr;

		md1_cl_wr(md, md->cl_ao, CL_AO_SO_START_ADDR(0), lower_32_bits(a), "CREG:201");
		md1_cl_set_4msb(md->cl_ao + CL_AO_SO_START_ADDR_4MSB, 0, a);	/* CREG:202 */
	}
	md1_trace(md, "CLDMA 4MSB: PD+0x010 0x%08x AO+0x014 0x%08x AO+0x40c 0x%08x\n",
		  readl(md->cl_pd + CL_PD_UL_START_ADDR_4MSB),
		  readl(md->cl_ao + CL_AO_UL_START_ADDR_BK_4MSB),
		  readl(md->cl_ao + CL_AO_SO_START_ADDR_4MSB));
	wmb();							/* CLD:1749 */
	cl->txq_started = false;				/* CLD:1751 */
	cl->txq_active |= CL_BM_ALL_QUEUE;			/* CLD:1752 */
	md1_cl_wr(md, md->cl_pd, CL_PD_SO_START_CMD, CL_BM_ALL_QUEUE, "CLD:1753");
	readl(md->cl_pd + CL_PD_SO_START_CMD);			/* CLD:1754 dummy read */
	cl->rxq_active |= CL_BM_ALL_QUEUE;			/* CLD:1755 */
	md1_cl_wr(md, md->cl_pd, CL_PD_L2TIMCR0,		/* CLD:1758-1759 */
		  CL_TX_INT_DONE | CL_TX_INT_QE | CL_TX_INT_ERROR, "CLD:1758");
	md1_cl_ao_misc(md, CL_AO_L2RIMCR0, CL_RX_INT_DONE | CL_RX_INT_QE | CL_RX_INT_ERROR);
	md1_trace(md, "W CLDMA_AO+0x804 = 0x7 via ao_misc (AO+0x808 &= ~0x7 first) [CLD:1761-1762, CLD:124-141]\n");
	md1_cl_wr(md, md->cl_pd, CL_PD_L3TIMCR0, CL_BM_INT_ALL, "CLD:1764");
	md1_cl_wr(md, md->cl_pd, CL_PD_L3TIMCR1, CL_BM_INT_ALL, "CLD:1765");
	md1_cl_wr(md, md->cl_pd, CL_PD_L3RIMCR0, CL_BM_INT_ALL, "CLD:1766");
	md1_cl_wr(md, md->cl_pd, CL_PD_L3RIMCR1, CL_BM_INT_ALL, "CLD:1767");
	dev_info(md->dev, "CLDMA started: SO_STATUS 0x%x UL_STATUS 0x%x L2TIMR0 0x%x L2RIMR0 0x%x SO_CFG 0x%x\n",
		 readl(md->cl_ao + CL_AO_SO_STATUS), readl(md->cl_pd + CL_PD_UL_STATUS),
		 readl(md->cl_pd + CL_PD_L2TIMR0), readl(md->cl_ao + CL_AO_L2RIMR0),
		 readl(md->cl_ao + CL_AO_SO_CFG));
	spin_unlock_irqrestore(&md->cl_lock, flags);
}

/*
 * cldma_stop, 6293 path, CLD:1454-1572: stop commands without polling
 * (CLD:1475-1477, 1506-1508), clear and mask every L2/L3 interrupt, then
 * disable the IRQ and flush the works. Idempotent.
 */
static void md1_cldma_stop(struct cosmo_md1 *md)
{
	struct md1_cldma *cl = md->cl;
	unsigned long flags;
	int q;

	if (!cl)
		return;
	spin_lock_irqsave(&md->cl_lock, flags);
	cl->running = false;
	if (cl->started && md1_cl_regs_ok(md)) {
		cl->txq_active &= ~CL_BM_ALL_QUEUE;					/* CLD:1471 */
		md1_cl_wr(md, md->cl_pd, CL_PD_UL_STOP_CMD, CL_BM_ALL_QUEUE, "CLD:1473");
		readl(md->cl_pd + CL_PD_UL_STOP_CMD);					/* CLD:1474 */
		cl->rxq_active &= ~CL_BM_ALL_QUEUE;					/* CLD:1502 */
		md1_cl_wr(md, md->cl_pd, CL_PD_SO_STOP_CMD, CL_BM_ALL_QUEUE, "CLD:1504");
		readl(md->cl_pd + CL_PD_SO_STOP_CMD);					/* CLD:1505 */
		md1_cl_wr(md, md->cl_pd, CL_PD_L2TISAR0, CL_BM_INT_ALL, "CLD:1534");
		md1_cl_wr(md, md->cl_pd, CL_PD_L2RISAR0, CL_BM_INT_ALL, "CLD:1535");
		md1_cl_wr(md, md->cl_pd, CL_PD_L3TISAR0, CL_BM_INT_ALL, "CLD:1540");
		md1_cl_wr(md, md->cl_pd, CL_PD_L3RISAR0, CL_BM_INT_ALL, "CLD:1541");
		md1_cl_wr(md, md->cl_pd, CL_PD_L3TISAR1, CL_BM_INT_ALL, "CLD:1542");
		md1_cl_wr(md, md->cl_pd, CL_PD_L3RISAR1, CL_BM_INT_ALL, "CLD:1543");
		md1_cl_wr(md, md->cl_pd, CL_PD_L2TIMSR0, CL_BM_INT_ALL, "CLD:1545");
		md1_cl_ao_misc(md, CL_AO_L2RIMSR0, CL_BM_INT_ALL);			/* CLD:1546 */
		md1_trace(md, "W CLDMA_AO+0x808 = 0xffffffff via ao_misc [CLD:1546]\n");
		md1_cl_wr(md, md->cl_pd, CL_PD_L3TIMSR0, CL_BM_INT_ALL, "CLD:1551");
		md1_cl_wr(md, md->cl_pd, CL_PD_L3RIMSR0, CL_BM_INT_ALL, "CLD:1552");
		md1_cl_wr(md, md->cl_pd, CL_PD_L3TIMSR1, CL_BM_INT_ALL, "CLD:1553");
		md1_cl_wr(md, md->cl_pd, CL_PD_L3RIMSR1, CL_BM_INT_ALL, "CLD:1554");
	} else {
		cl->txq_active = 0;
		cl->rxq_active = 0;
	}
	spin_unlock_irqrestore(&md->cl_lock, flags);
	md1_cl_irq_disable(md);					/* CLD:1562 */
	/* CLD:1563-1571 flush; cancel_*_sync also stops self-requeueing works */
	cancel_delayed_work_sync(&cl->rxq.work);
	for (q = 0; q < CL_TXQ_NUM; q++)
		cancel_delayed_work_sync(&cl->txq[q].work);
}

/*
 * md_cldma_clear, 6293 branch (CLD:1991-2066), called by "off" where the
 * vendor calls it (SYS1:549, after the MD is powered down) and on every
 * error path: wait up to 5 x 20 ms for RX idle and IP_BUSY clear, stop,
 * reset the block (md_cldma_hw_reset, CLD:2064 = PLAT:74-110), and only
 * then unmap and free every buffer and descriptor.
 */
static void md1_cldma_clear(struct cosmo_md1 *md)
{
	struct md1_cldma *cl = md->cl;
	u32 so = 0, busy = 0, ul;
	int retry = 5, ret;

	if (!cl)
		return;
	if (cl->started && !md1_cl_regs_ok(md)) {
		/* cannot stop or reset a block without its clock: keep the memory */
		md1_cldma_stop(md);	/* IRQ off and works cancelled; no register access */
		dev_err(md->dev, "CLDMA: started but clocks are off; rings LEFT ALLOCATED (leaked) so the hardware never writes freed memory\n");
		md->cl = NULL;
		return;
	}
	if (cl->started) {
		while (retry > 0) {					/* CLD:2001-2014 */
			so = readl(md->cl_ao + CL_AO_SO_STATUS);
			busy = readl(md->cl_pd + CL_PD_IP_BUSY);
			if (!(so & CL_BM_ALL_QUEUE) && !busy)
				break;
			msleep(20);					/* vendor mdelay(20) */
			retry--;
		}
		dev_info(md->dev, "CLDMA clear: RX status 0x%x IP_BUSY 0x%x after %d wait(s)%s [CLD:2001-2050]\n",
			 so, busy, 5 - retry,
			 retry ? "" : " (vendor: \"wait md tx done failed\")");
		md1_cldma_stop(md);					/* CLD:2052 */
		/* added read-only check: UL/SO status after the stop commands */
		ul = readl(md->cl_pd + CL_PD_UL_STATUS);
		so = readl(md->cl_ao + CL_AO_SO_STATUS);
		dev_info(md->dev, "CLDMA stopped: UL_STATUS 0x%x SO_STATUS 0x%x\n", ul, so);
		/* CLD:2055-2062 md_cd_clear_all_queue is replaced by freeing below */
		ret = md1_cldma_hw_reset(md);				/* CLD:2064 */
		ul = readl(md->cl_pd + CL_PD_UL_STATUS);
		so = readl(md->cl_ao + CL_AO_SO_STATUS);
		dev_info(md->dev, "CLDMA after hardware reset (%d): UL_STATUS 0x%x SO_STATUS 0x%x\n",
			 ret, ul, so);
		if (ret && ((ul & CL_BM_ALL_QUEUE) || (so & CL_BM_ALL_QUEUE))) {
			dev_err(md->dev, "CLDMA: reset failed and queues still report active; rings LEFT ALLOCATED (leaked)\n");
			md->cl = NULL;
			return;
		}
	} else {
		md1_cldma_stop(md);	/* only cancels works; no register was written */
	}
	dev_info(md->dev, "CLDMA: freeing rings (rx %lu packets / %lu bytes, irqs %lu, tx sent %lu/%lu/%lu/%lu)\n",
		 cl->rx_pkts, cl->rx_bytes, cl->irqs, cl->txq[0].sent, cl->txq[1].sent,
		 cl->txq[2].sent, cl->txq[3].sent);
	md->cl = NULL;
	md1_cldma_free(md, cl);
}

/* --- TX (AP to MD) --- */

static void md1_net_wake(struct cosmo_md1 *md, int hwq);

/* TGPD of a request; HWO and skb are read under ring_lock */
static struct md1_tgpd *md1_tgpd(struct md1_cl_req *r)
{
	return r->gpd;
}

/* "is there an HWO=1 TGPD with an skb just before tx_xmit", CLD:868-871, 1005-1008 */
static bool md1_cl_tx_pending(struct md1_cl_txq *t)
{
	struct md1_cl_req *r;
	unsigned long flags;
	bool p;

	spin_lock_irqsave(&t->ring_lock, flags);
	r = &t->req[(t->xmit + CL_TX_RING_LEN - 1) % CL_TX_RING_LEN];
	p = (READ_ONCE(md1_tgpd(r)->flags) & GPD_HWO) && r->skb;
	spin_unlock_irqrestore(&t->ring_lock, flags);
	return p;
}

/* resume a stopped TX queue, md->cl_lock held (CLD:812-817, 875-881, 2333-2338) */
static bool md1_cl_tx_resume_locked(struct cosmo_md1 *md, struct md1_cldma *cl, int q)
{
	if (!cl->running || !(cl->txq_active & BIT(q)))
		return false;
	if (readl(md->cl_pd + CL_PD_UL_STATUS) & BIT(q))
		return false;
	writel(CL_BM_ALL_QUEUE & BIT(q), md->cl_pd + CL_PD_UL_RESUME_CMD);
	return true;
}

/*
 * cldma_gpd_bd_tx_collect, CLD:789-897. Called from the TX work only.
 * Frees every TGPD the hardware has given back, wakes the netdev queue
 * once more than an eighth of the ring is free (CLD:841-844), resumes the
 * queue if a TGPD is still waiting.
 */
static int md1_cl_tx_collect(struct md1_cldma *cl, struct md1_cl_txq *t)
{
	struct cosmo_md1 *md = cl->md;
	bool resume_done = false;
	unsigned long flags;
	int count = 0;

	for (;;) {
		struct md1_cl_req *r;
		struct md1_tgpd *g;
		struct sk_buff *skb;
		dma_addr_t a;
		u32 len;
		u8 f;

		spin_lock_irqsave(&t->ring_lock, flags);
		r = &t->req[t->done];
		g = md1_tgpd(r);
		f = READ_ONCE(g->flags);
		if ((f & GPD_HWO) || !r->skb) {
			spin_unlock_irqrestore(&t->ring_lock, flags);
			spin_lock_irqsave(&md->cl_lock, flags);		/* CLD:810-819 */
			if (!resume_done && (f & GPD_HWO))
				md1_cl_tx_resume_locked(md, cl, t->index);
			spin_unlock_irqrestore(&md->cl_lock, flags);
			break;
		}
		dma_rmb();
		g->dbg = 2;					/* CLD:823 */
		t->budget++;					/* CLD:825 */
		r->bd->dbg = 2;					/* CLD:827-833 */
		skb = r->skb;
		a = r->data;
		len = r->data_len;
		r->skb = NULL;					/* CLD:838 */
		t->done = (t->done + 1) % CL_TX_RING_LEN;	/* CLD:840 */
		t->freed++;
		if (t->budget > CL_TX_RING_LEN / 8)		/* CLD:841-844 TX_IRQ */
			md1_net_wake(md, t->index);
		spin_unlock_irqrestore(&t->ring_lock, flags);
		dma_unmap_single(md->dev, a, len, DMA_TO_DEVICE);	/* CLD:831 */
		dev_consume_skb_any(skb);			/* CLD:862 */
		count++;

		if (md1_cl_tx_pending(t)) {			/* CLD:866-883 */
			spin_lock_irqsave(&md->cl_lock, flags);
			if (md1_cl_tx_resume_locked(md, cl, t->index))
				resume_done = true;
			spin_unlock_irqrestore(&md->cl_lock, flags);
		}
	}
	/* CLD:885-893: clear IP busy so the MD can sleep */
	spin_lock_irqsave(&md->cl_lock, flags);
	if (cl->running) {
		u32 busy = readl(md->cl_pd + CL_PD_IP_BUSY);

		if (busy)
			writel(busy, md->cl_pd + CL_PD_IP_BUSY);
	}
	spin_unlock_irqrestore(&md->cl_lock, flags);
	return count;
}

/* cldma_tx_queue_empty_handler, CLD:990-1030 (ISR or TX work) */
static void md1_cl_tx_empty(struct md1_cldma *cl, int q)
{
	struct cosmo_md1 *md = cl->md;
	bool pending = false, active;
	unsigned long flags;

	spin_lock_irqsave(&md->cl_lock, flags);
	if (!cl->running) {
		spin_unlock_irqrestore(&md->cl_lock, flags);
		return;
	}
	writel(BIT(q) << CL_TX_QE_OFFSET, md->cl_pd + CL_PD_L2TISAR0);	/* CLD:999-1000 */
	active = cl->txq_active & BIT(q);
	spin_unlock_irqrestore(&md->cl_lock, flags);
	if (!active)
		return;
	pending = md1_cl_tx_pending(&cl->txq[q]);		/* CLD:1003-1009 */
	spin_lock_irqsave(&md->cl_lock, flags);
	if (pending) {
		md1_cl_tx_resume_locked(md, cl, q);		/* CLD:1012-1017 */
	} else if (cl->running && !(readl(md->cl_pd + CL_PD_UL_STATUS) & BIT(q))) {
		u32 busy = readl(md->cl_pd + CL_PD_IP_BUSY);	/* CLD:1019-1025 */

		if (busy) {
			writel(busy, md->cl_pd + CL_PD_IP_BUSY);
			readl(md->cl_pd + CL_PD_IP_BUSY);
		}
	}
	spin_unlock_irqrestore(&md->cl_lock, flags);
}

/* cldma_tx_done, CLD:1032-1095 */
static void md1_cl_tx_work(struct work_struct *work)
{
	struct md1_cl_txq *t = container_of(to_delayed_work(work), struct md1_cl_txq, work);
	struct md1_cldma *cl = t->cl;
	struct cosmo_md1 *md = cl->md;
	unsigned long flags;
	u32 l2;

	if (!READ_ONCE(cl->running))
		return;
	md1_cl_tx_collect(cl, t);				/* CLD:1055 */

	spin_lock_irqsave(&md->cl_lock, flags);
	if (!cl->running) {
		spin_unlock_irqrestore(&md->cl_lock, flags);
		return;
	}
	l2 = readl(md->cl_pd + CL_PD_L2TISAR0);			/* CLD:1063 greedy mode */
	spin_unlock_irqrestore(&md->cl_lock, flags);
	if (l2 & CL_TX_INT_QE & (BIT(t->index) << CL_TX_QE_OFFSET))
		md1_cl_tx_empty(cl, t->index);			/* CLD:1064-1065 */

	spin_lock_irqsave(&md->cl_lock, flags);
	if (!cl->running) {
		spin_unlock_irqrestore(&md->cl_lock, flags);
		return;
	}
	if (l2 & CL_TX_INT_DONE & BIT(t->index)) {		/* CLD:1066-1072 */
		writel(BIT(t->index), md->cl_pd + CL_PD_L2TISAR0);
		/* net queue: msecs_to_jiffies(1000 / HZ) = one jiffy */
		queue_delayed_work(cl->wq, &t->work, msecs_to_jiffies(1000 / HZ));
	} else if (cl->txq_active & BIT(t->index)) {		/* CLD:1074-1083 */
		writel((CL_TX_INT_DONE & BIT(t->index)) |
		       (CL_TX_INT_QE & (BIT(t->index) << CL_TX_QE_OFFSET)),
		       md->cl_pd + CL_PD_L2TIMCR0);
	}
	spin_unlock_irqrestore(&md->cl_lock, flags);
}

/*
 * md_cd_send_skb (CLD:2189-2383) with cldma_gpd_bd_handle_tx_request
 * (CLD:2069-2137) for one linear skb holding only the IP packet. The
 * vendor builds a 16-byte ccci_header in front (PNET:264-269) and the
 * 6293 HIF strips it again (CLD:2082-2085), keeping only data[0] as the
 * TGPD netif byte (CLD:2125-2127); the header is therefore built on the
 * stack here, which is what reaches the hardware in both cases.
 * Non-blocking like port_net_send_skb_to_md (PROX:673-682). On a full
 * ring the netdev queue nq is stopped under ring_lock (TX_FULL,
 * CLD:2307-2308, PNET:443-466) and -EBUSY is returned.
 */
static int md1_cl_send(struct cosmo_md1 *md, int qno, struct sk_buff *skb, u8 netif, u16 ch,
		       struct netdev_queue *nq)
{
	u8 log_head[24];
	u32 log_n;
	struct md1_cldma *cl = md->cl;
	struct md1_cl_txq *t;
	struct md1_cl_req *r;
	struct md1_tgpd *g;
	unsigned long flags;
	u32 hdr[4], len = skb->len;
	u16 seq = 0;
	dma_addr_t a;
	bool active;

	if (!cl || qno < 0 || qno >= CL_TXQ_NUM)	/* CLD:2224-2227 */
		return -EINVAL;
	t = &cl->txq[qno];

	spin_lock_irqsave(&t->ring_lock, flags);
	r = &t->req[t->xmit];
	if (t->budget <= 0 || r->skb) {				/* CLD:2306-2358 */
		netif_tx_stop_queue(nq);			/* TX_FULL */
		t->busy++;
		spin_unlock_irqrestore(&t->ring_lock, flags);
		spin_lock_irqsave(&md->cl_lock, flags);		/* CLD:2311-2339 */
		md1_cl_tx_resume_locked(md, cl, qno);
		spin_unlock_irqrestore(&md->cl_lock, flags);
		return -EBUSY;
	}
	/* map before anything is committed (vendor maps inside the request, CLD:2108-2113) */
	a = dma_map_single(md->dev, skb->data, len, DMA_TO_DEVICE);
	if (dma_mapping_error(md->dev, a)) {
		spin_unlock_irqrestore(&t->ring_lock, flags);
		return -ENOMEM;
	}
	/* ccci_md_inc_tx_seq_num (HIFI:93-108) on the header the vendor builds (PNET:264-269) */
	hdr[0] = netif;				/* data[0] = ccmni index */
	hdr[1] = len + CCCI_HEADER_LEN;		/* data[1] = skb->len after skb_push */
	if (ch < MD1_SEQ_CH) {
		seq = cl->tx_seq[ch] & 0x7fff;
		cl->tx_seq[ch] = (seq + 1) & 0x7fff;
	}
	hdr[2] = ch | ((u32)seq << 16) | BIT(31);	/* assert bit 1: not an RPC/FS channel */
	hdr[3] = 0;
	wmb();						/* CLD:2251 */
	t->budget--;					/* CLD:2252 */
	g = md1_tgpd(r);
	/* TBD: CLD:2105-2121 */
	md1_desc_ptr(&r->bd->data, &r->bd->msb, false, a);
	WRITE_ONCE(r->bd->len, cpu_to_le16(len));
	r->bd->dbg = 1;
	WRITE_ONCE(r->bd->flags, BD_EOL);		/* single BD: EOL set (CLD:2117, 2121) */
	/* TGPD: CLD:2122-2128; the 32-bit length write clears psn */
	WRITE_ONCE(g->len, cpu_to_le16(len));
	WRITE_ONCE(g->psn, 0);
	WRITE_ONCE(g->netif, hdr[0] & 0xff);
	g->dbg = 1;
	r->skb = skb;
	r->data = a;
	r->data_len = len;
	/* review: the skb may be freed by TX done right after HWO; keep the log bytes now */
	log_n = min_t(u32, len, sizeof(log_head));
	memcpy(log_head, skb->data, log_n);
	dma_wmb();					/* descriptor before HWO */
	spin_lock(&md->cl_lock);			/* CLD:2130-2133 */
	if (cl->txq_active & BIT(qno))
		WRITE_ONCE(g->flags, READ_ONCE(g->flags) | GPD_HWO);
	spin_unlock(&md->cl_lock);
	t->xmit = (t->xmit + 1) % CL_TX_RING_LEN;	/* CLD:2255 */
	t->sent++;
	spin_unlock_irqrestore(&t->ring_lock, flags);

	if (cl->tx_logged < READ_ONCE(net_log_pkts)) {
		cl->tx_logged++;
		dev_info(md->dev, "CLDMA tx q%d: netif %u len %u ch %u seq %u (header 0x%08x 0x%08x 0x%08x 0x%08x, not sent) %*ph\n",
			 qno, netif, len, ch, seq, hdr[0], hdr[1], hdr[2], hdr[3],
			 (int)log_n, log_head);
	}

	spin_lock_irqsave(&md->cl_lock, flags);		/* CLD:2268-2305 */
	active = cl->running && (cl->txq_active & BIT(qno));
	if (active) {
		if (cl->txq_started) {
			if (!(readl(md->cl_pd + CL_PD_UL_STATUS) & BIT(qno)))
				writel(CL_BM_ALL_QUEUE & BIT(qno), md->cl_pd + CL_PD_UL_RESUME_CMD);
			readl(md->cl_pd + CL_PD_UL_RESUME_CMD);	/* CLD:2286 dummy read */
		} else {
			writel(CL_BM_ALL_QUEUE, md->cl_pd + CL_PD_UL_START_CMD);
			readl(md->cl_pd + CL_PD_UL_START_CMD);	/* CLD:2290 */
			cl->txq_started = true;
			dev_info(md->dev, "CLDMA: first TX, UL_START_CMD = 0xf [CLD:2289]\n");
		}
	}
	spin_unlock_irqrestore(&md->cl_lock, flags);
	if (!active)
		dev_warn_ratelimited(md->dev, "CLDMA tx q%d: queue stopped, packet left to be dropped by stop [CLD:2293-2304]\n",
				     qno);
	return 0;
}

/* --- RX (MD to AP) --- */

static void md1_net_rx(struct cosmo_md1 *md, struct sk_buff *skb, bool ims);

/* one received buffer: lhif_header (COMH:85-92) + IP packet (PNET:383-437) */
static void md1_cl_deliver(struct cosmo_md1 *md, struct md1_cldma *cl, struct sk_buff *skb,
			   u32 len)
{
	u8 netif;
	bool ims;

	if (len < LHIF_HDR_LEN || len > CL_RX_BUF) {	/* added bound on the hardware length */
		cl->rx_drop_len++;
		dev_err_ratelimited(md->dev, "CLDMA rx: bad length %u: dropped\n", len);
		kfree_skb(skb);
		return;
	}
	skb_put(skb, len);					/* CLD:536 */
	netif = skb->data[3] & 0x1f;				/* lhif_header.netif:5 */
	if (cl->rx_logged < READ_ONCE(net_log_pkts)) {
		cl->rx_logged++;
		dev_info(md->dev, "CLDMA rx: len %u lhif %*ph (pdcp %u flow %u f %u netif %u nw_type %u) %*ph\n",
			 len, LHIF_HDR_LEN, skb->data, get_unaligned_le16(skb->data),
			 skb->data[2] & 0xf, (skb->data[2] >> 4) & 0x7, netif, skb->data[3] >> 5,
			 (int)min_t(u32, len - LHIF_HDR_LEN, 24), skb->data + LHIF_HDR_LEN);
	}
	/* proxy_dispatch_recv_skb (PROX:905-921): netif -> ccmni channel -> port;
	 * one net device here: ccmni0 serves the modem ccmni index md->net_if */
	ims = netif == READ_ONCE(md->ims_if);	/* v12: the IMS index wins, see md1_net_remap */
	if (netif != READ_ONCE(md->net_if) && !ims) {
		cl->rx_drop_netif++;
		dev_warn_ratelimited(md->dev, "CLDMA rx: netif %u is not the one ccmni0 serves (%u): dropped\n",
				     netif, READ_ONCE(md->net_if));
		kfree_skb(skb);
		return;
	}
	skb_pull(skb, LHIF_HDR_LEN);				/* PNET:404 */
	if (!skb->len) {
		cl->rx_drop_len++;
		kfree_skb(skb);
		return;
	}
	cl->rx_pkts++;
	cl->rx_bytes += skb->len;
	md1_net_rx(md, skb, ims);
}

/*
 * cldma_gpd_rx_collect (CLD:464-730) for RX queue 0 with a budget: take
 * every RGPD with HWO=0, hand the buffer up, refill the same slot with a
 * new buffer, set HWO and resume the queue when it stopped.
 */
static int md1_cl_rx_collect(struct md1_cldma *cl, int budget)
{
	struct cosmo_md1 *md = cl->md;
	struct md1_cl_rxq *rq = &cl->rxq;
	unsigned long limit = jiffies + 2, flags;	/* CLD:483 */
	int count = 0, ret;
	u32 l2;

again:
	ret = CL_ALL_CLEAR;
	for (;;) {
		struct md1_cl_req *r = &rq->req[rq->done];
		struct md1_rgpd *g = r->gpd;
		struct sk_buff *skb, *nskb;
		dma_addr_t na;
		u32 len;

		if ((READ_ONCE(g->flags) & GPD_HWO) || !r->skb)	/* CLD:511-514 */
			break;
		dma_rmb();
		nskb = __netdev_alloc_skb(NULL, CL_RX_BUF, GFP_KERNEL);	/* CLD:516-521 */
		if (!nskb) {
			cl->rx_nomem++;
			return CL_LOW_MEMORY;
		}
		na = dma_map_single(md->dev, nskb->data, CL_RX_BUF, DMA_FROM_DEVICE);
		if (dma_mapping_error(md->dev, na)) {		/* CLD:613-620 */
			cl->rx_nomem++;
			kfree_skb(nskb);
			return CL_LOW_MEMORY;
		}
		skb = r->skb;
		dma_unmap_single(md->dev, r->data, CL_RX_BUF, DMA_FROM_DEVICE);	/* CLD:526-529 */
		len = le16_to_cpu(READ_ONCE(g->len));
		r->skb = NULL;					/* CLD:591 */
		md1_cl_deliver(md, cl, skb, len);		/* CLD:573-584 */
		/* refill the same slot (rx_refill == tr_done), CLD:607-629 */
		r->skb = nskb;
		r->data = na;
		md1_desc_ptr(&g->data, &g->msb, false, na);
		WRITE_ONCE(g->len, 0);
		dma_wmb();
		WRITE_ONCE(g->flags, GPD_IOC | GPD_HWO);	/* CLD:625 0x81 */
		rq->done = (rq->done + 1) % CL_RX_RING_LEN;
		/* CLD:650-657: resume RX if it stopped */
		spin_lock_irqsave(&md->cl_lock, flags);
		if (cl->running && (cl->rxq_active & BIT(0)) &&
		    !(readl(md->cl_ao + CL_AO_SO_STATUS) & BIT(0))) {
			writel(CL_BM_ALL_QUEUE & BIT(0), md->cl_pd + CL_PD_SO_RESUME_CMD);
			readl(md->cl_pd + CL_PD_SO_RESUME_CMD);
		}
		spin_unlock_irqrestore(&md->cl_lock, flags);
		count++;
		if (count >= budget || time_after_eq(jiffies, limit)) {	/* CLD:663-669 */
			ret = CL_ONCE_MORE;
			break;
		}
	}
	/* CLD:679-710 */
	spin_lock_irqsave(&md->cl_lock, flags);
	if (cl->running && (cl->rxq_active & BIT(0))) {
		if (!(readl(md->cl_ao + CL_AO_SO_STATUS) & BIT(0))) {
			writel(CL_BM_ALL_QUEUE & BIT(0), md->cl_pd + CL_PD_SO_RESUME_CMD);
			readl(md->cl_pd + CL_PD_SO_RESUME_CMD);
		}
		l2 = md1_cl_gather(readl(md->cl_pd + CL_PD_L2RISAR0));
		if ((l2 & CL_RX_INT_DONE & BIT(0)) && ret != CL_ONCE_MORE) {
			writel(BIT(0) << (CL_RX_QE_OFFSET * 8), md->cl_pd + CL_PD_L2RISAR0);
			writel(BIT(0), md->cl_pd + CL_PD_L2RISAR0);
			writel(readl(md->cl_pd + CL_PD_IP_BUSY), md->cl_pd + CL_PD_IP_BUSY);
			spin_unlock_irqrestore(&md->cl_lock, flags);
			goto again;
		}
	}
	spin_unlock_irqrestore(&md->cl_lock, flags);
	return ret;
}

/* md_cldma_rxq0_tasklet (CLD:2385-2407) as a work item */
static void md1_cl_rx_work(struct work_struct *work)
{
	struct md1_cldma *cl = container_of(to_delayed_work(work), struct md1_cldma, rxq.work);
	struct cosmo_md1 *md = cl->md;
	unsigned long flags;
	int ret;

	if (!READ_ONCE(cl->running))
		return;
	ret = md1_cl_rx_collect(cl, CL_RX_RING_LEN);	/* queue->budget = ring length, CLD:1232 */
	if (ret == CL_ONCE_MORE) {
		queue_delayed_work(cl->wq, &cl->rxq.work, 0);
	} else if (ret == CL_LOW_MEMORY) {
		/* CLD:2396-2399 requeues at once; here 10 ms later */
		dev_warn_ratelimited(md->dev, "CLDMA rx: out of memory, retry in 10 ms\n");
		queue_delayed_work(cl->wq, &cl->rxq.work, msecs_to_jiffies(10));
	} else {
		spin_lock_irqsave(&md->cl_lock, flags);	/* CLD:2402-2404 */
		if (cl->running)
			md1_cl_ao_misc(md, CL_AO_L2RIMCR0, CL_RX_INT_DONE | CL_RX_INT_QE);
		spin_unlock_irqrestore(&md->cl_lock, flags);
	}
}

/* cldma_isr / cldma_irq_work_cb, CLD:1312-1440 */
static irqreturn_t md1_cl_isr(int irq, void *data)
{
	struct cosmo_md1 *md = data;
	struct md1_cldma *cl;
	u32 t, r, tm, rm, r_reg, qe = 0;
	int q;

	spin_lock(&md->cl_lock);
	cl = md->cl;
	if (!cl || !cl->running || !md1_cl_regs_ok(md)) {
		spin_unlock(&md->cl_lock);
		return IRQ_NONE;
	}
	t = readl(md->cl_pd + CL_PD_L2TISAR0);
	r = readl(md->cl_pd + CL_PD_L2RISAR0);
	tm = readl(md->cl_pd + CL_PD_L2TIMR0);
	rm = readl(md->cl_ao + CL_AO_L2RIMR0);
	t &= ~tm;						/* CLD:1331 */
	r = md1_cl_gather(r) & ~rm;				/* CLD:1334-1336 */
	r_reg = md1_cl_scatter(r);
	if (!t && !r) {
		/* level-high line with nothing unmasked pending: storm guard (added) */
		if (++cl->irq_idle > 1000) {
			md1_cl_irq_disable_nosync(md);
			dev_err(md->dev, "CLDMA: interrupt storm (L2TISAR0 0x%x/0x%x L2RISAR0 0x%x/0x%x); line disabled, run \"off\"\n",
				readl(md->cl_pd + CL_PD_L2TISAR0), tm,
				readl(md->cl_pd + CL_PD_L2RISAR0), rm);
		}
		spin_unlock(&md->cl_lock);
		return IRQ_NONE;
	}
	cl->irq_idle = 0;
	cl->irqs++;
	if (t & CL_TX_INT_ERROR) {				/* CLD:1342-1345 */
		cl->tx_err_irq++;
		dev_err_ratelimited(md->dev, "CLDMA Tx error L2 0x%x (L3 0x%x/0x%x) UL_ERROR 0x%x\n",
				    t, readl(md->cl_pd + CL_PD_L3TISAR0),
				    readl(md->cl_pd + CL_PD_L3TISAR1),
				    readl(md->cl_pd + CL_PD_UL_ERROR));
	}
	if (r & CL_RX_INT_ERROR) {				/* CLD:1346-1349 */
		cl->rx_err_irq++;
		dev_err_ratelimited(md->dev, "CLDMA Rx error L2 0x%x (L3 0x%x/0x%x) SO_ERROR 0x%x\n",
				    r, readl(md->cl_pd + CL_PD_L3RISAR0),
				    readl(md->cl_pd + CL_PD_L3RISAR1),
				    readl(md->cl_pd + CL_PD_SO_ERROR));
	}
	if (t) {						/* CLD:1372-1405 */
		writel(t, md->cl_pd + CL_PD_L2TISAR0);
		for (q = 0; q < CL_TXQ_NUM; q++) {
			if (t & CL_TX_INT_DONE & BIT(q)) {
				writel((CL_TX_INT_DONE & BIT(q)) |
				       (CL_TX_INT_QE & (BIT(q) << CL_TX_QE_OFFSET)),
				       md->cl_pd + CL_PD_L2TIMSR0);
				queue_delayed_work(cl->wq, &cl->txq[q].work,
						   msecs_to_jiffies(1000 / HZ));
			}
			if (t & CL_TX_INT_QE & (BIT(q) << CL_TX_QE_OFFSET))
				qe |= BIT(q);
		}
	}
	if (r) {						/* CLD:1407-1429 */
		writel(r_reg, md->cl_pd + CL_PD_L2RISAR0);
		writel(readl(md->cl_pd + CL_PD_IP_BUSY), md->cl_pd + CL_PD_IP_BUSY);
		if ((r & CL_RX_INT_DONE & BIT(0)) ||
		    (r & CL_RX_INT_QE & (BIT(0) << CL_RX_QE_OFFSET))) {
			md1_cl_ao_misc(md, CL_AO_L2RIMSR0, (CL_RX_INT_DONE & BIT(0)) |
				       (CL_RX_INT_QE & (BIT(0) << CL_RX_QE_OFFSET)));
			readl(md->cl_ao + CL_AO_L2RIMSR0);		/* CLD:1424 */
			queue_delayed_work(cl->wq, &cl->rxq.work, 0);	/* CLD:1426 */
		}
	}
	spin_unlock(&md->cl_lock);
	/* CLD:1402-1403, outside cl_lock because the handler takes it */
	for (q = 0; q < CL_TXQ_NUM; q++)
		if (qe & BIT(q))
			md1_cl_tx_empty(cl, q);
	return IRQ_HANDLED;
}

/* ------------------------------------------------------------------ */
/* ccmni0: raw-IP net device on CLDMA (PNET, CCMNI)                   */
/* ------------------------------------------------------------------ */

struct md1_net_priv {
	struct cosmo_md1 *md;
	bool ims;		/* ims0: sends on MD1_IMS_TXQ with the index md->ims_if */
};

/* is_ack_skb (CCMNI:94-131) without the MD tag part, with bounded reads */
static bool md1_is_ack_skb(struct sk_buff *skb)
{
	const u32 lim = 128 - CCCI_HEADER_LEN;		/* CCMNI:114, 124 (no MD tag) */
	struct tcphdr _th;
	const struct tcphdr *th;
	u8 v;

	if (skb_copy_bits(skb, 0, &v, 1))
		return false;
	if ((v & 0xf0) == 0x60) {
		struct ipv6hdr _h;
		const struct ipv6hdr *h = skb_header_pointer(skb, 0, sizeof(_h), &_h);
		u8 nexthdr;
		__be16 frag;
		int l4;
		u32 total;

		if (!h)
			return false;
		total = sizeof(struct ipv6hdr) + ntohs(h->payload_len);
		if (total > lim)
			return false;
		nexthdr = h->nexthdr;
		l4 = ipv6_skip_exthdr(skb, sizeof(struct ipv6hdr), &nexthdr, &frag);
		if (l4 < 0 || nexthdr != IPPROTO_TCP)
			return false;
		th = skb_header_pointer(skb, l4, sizeof(_th), &_th);
		return th && !th->syn && !th->fin && !th->rst && total - l4 == th->doff * 4U;
	}
	if ((v & 0xf0) == 0x40) {
		struct iphdr _h;
		const struct iphdr *h = skb_header_pointer(skb, 0, sizeof(_h), &_h);

		if (!h || ntohs(h->tot_len) > lim || h->protocol != IPPROTO_TCP)
			return false;
		th = skb_header_pointer(skb, h->ihl * 4, sizeof(_th), &_th);
		return th && !th->syn && !th->fin && !th->rst &&
		       ntohs(h->tot_len) == h->ihl * 4U + th->doff * 4U;
	}
	return false;
}

/* ccmni_select_queue, CCMNI:335-348 (multiq = 1 for ccmni0 on MD1, PNET:53; DATA_ACK_DVD, PNET:311) */
static u16 md1_net_select_queue(struct net_device *dev, struct sk_buff *skb,
				struct net_device *sb_dev)
{
	return md1_is_ack_skb(skb) ? CCMNI_TXQ_FAST : CCMNI_TXQ_NORMAL;
}

/* ccmni_open, CCMNI:350-383 */
static int md1_net_open(struct net_device *dev)
{
	struct md1_net_priv *p = netdev_priv(dev);
	struct cosmo_md1 *md = p->md;

	if (!READ_ONCE(md->net_tx_ok))
		return -ENODEV;
	netif_carrier_on(dev);
	netif_tx_start_all_queues(dev);
	dev_info(md->dev, "%s up: the data path to the modem is open from now on\n", dev->name);
	return 0;
}

/* ccmni_close, CCMNI:385-413 */
static int md1_net_stop(struct net_device *dev)
{
	struct md1_net_priv *p = netdev_priv(dev);

	netif_tx_disable(dev);
	dev_info(p->md->dev, "%s down\n", dev->name);
	return 0;
}

/* ccmni_start_xmit (CCMNI:415-543) + ccmni_send_pkt (PNET:237-290) */
static netdev_tx_t md1_net_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct md1_net_priv *p = netdev_priv(dev);
	struct cosmo_md1 *md = p->md;
	u16 qmap = skb_get_queue_mapping(skb);
	bool is_ack = qmap == CCMNI_TXQ_FAST;
	struct netdev_queue *nq = netdev_get_tx_queue(dev, qmap);
	u32 len = skb->len;
	int hwq, ret;
	u8 net_if;

	/*
	 * PROX:679-680 refuses unless the MD is READY (HS2) and ccmni turns
	 * that into TX_BUSY (PNET:279-283, CCMNI:506-508); dropping here avoids
	 * a requeue loop while the modem is not ready or is being stopped.
	 */
	if (!READ_ONCE(md->net_tx_ok) || READ_ONCE(md->md_ee) || READ_ONCE(md->wdt_fired) ||
	    !READ_ONCE(md->hs2_seen))
		goto drop;
	if (len > dev->mtu || !len)			/* CCMNI:462-468 */
		goto drop;
	if (skb_linearize(skb))				/* one TBD per packet (REVIEW3.md) */
		goto drop;
	if (p->ims) {
		/* PRPC:525-530: data and ACK of an IMS mapping both go to cldma3 */
		net_if = READ_ONCE(md->ims_if);
		if (net_if >= MD1_CCMNI_MAX || !md1_ccmni_ch[net_if].tx)
			goto drop;			/* no IMS PDN mapped yet */
		hwq = MD1_IMS_TXQ;
		is_ack = false;
	} else {
		hwq = is_ack ? READ_ONCE(md->ccmni0_ackq) : READ_ONCE(md->ccmni0_txq);	/* PROX:476-487 */
		net_if = READ_ONCE(md->net_if);
	}
	ret = md1_cl_send(md, hwq, skb, net_if /* ccmni index, PNET:269 */,
			  is_ack ? md1_ccmni_ch[net_if].dl_ack : md1_ccmni_ch[net_if].tx,
			  nq);					/* PNET:243, 265 */
	if (ret == -EBUSY)
		return NETDEV_TX_BUSY;			/* CCMNI:512-513, 528-543 */
	if (ret)
		goto drop;
	DEV_STATS_INC(dev, tx_packets);			/* CCMNI:514-515 */
	DEV_STATS_ADD(dev, tx_bytes, len);
	return NETDEV_TX_OK;
drop:
	DEV_STATS_INC(dev, tx_dropped);
	dev_kfree_skb_any(skb);
	return NETDEV_TX_OK;
}

/* ccmni_change_mtu, CCMNI:545-555: anything up to CCMNI_MTU */
static int md1_net_change_mtu(struct net_device *dev, int new_mtu)
{
	WRITE_ONCE(dev->mtu, new_mtu);
	return 0;
}

static const struct net_device_ops md1_net_ops = {
	.ndo_open = md1_net_open,
	.ndo_stop = md1_net_stop,
	.ndo_start_xmit = md1_net_xmit,
	.ndo_select_queue = md1_net_select_queue,
	.ndo_change_mtu = md1_net_change_mtu,
};

/*
 * ccmni_dev_init (CCMNI:835-878), but a raw-IP device: the vendor uses an
 * Ethernet device with no header ops and writes a fake Ethernet header in
 * front of every RX packet (CCMNI:65-92, 1103-1105) only because its stack
 * expects one; mainline WWAN drivers use a header-less type (REVIEW3.md).
 */
static void md1_net_setup(struct net_device *dev)
{
	dev->netdev_ops = &md1_net_ops;
	dev->header_ops = NULL;				/* CCMNI:839 */
	dev->type = ARPHRD_RAWIP;
	dev->hard_header_len = 0;
	dev->addr_len = 0;
	dev->mtu = CCMNI_MTU;				/* CCMNI:840 */
	dev->min_mtu = ETH_MIN_MTU;
	dev->max_mtu = CCMNI_MTU;			/* CCMNI:549 */
	dev->tx_queue_len = CCMNI_TX_QUEUE;		/* CCMNI:841 */
	dev->watchdog_timeo = HZ;			/* CCMH:49 */
	dev->flags = IFF_POINTOPOINT | IFF_NOARP;	/* CCMNI:844-845 (NOARP, no broadcast/multicast) */
	dev->features = NETIF_F_VLAN_CHALLENGED;	/* CCMNI:847 */
}

static void md1_net_wake(struct cosmo_md1 *md, int hwq)
{
	struct net_device *dev;
	int i;

	rcu_read_lock();
	dev = rcu_dereference(md->ndev);
	if (dev && READ_ONCE(md->net_tx_ok)) {
		for (i = 0; i < CCMNI_NUM_TXQ; i++) {
			int m = i == CCMNI_TXQ_FAST ? READ_ONCE(md->ccmni0_ackq) :
						       READ_ONCE(md->ccmni0_txq);
			struct netdev_queue *nq = netdev_get_tx_queue(dev, i);

			if (m == hwq && netif_tx_queue_stopped(nq))
				netif_tx_wake_queue(nq);	/* CCMNI:1210-1223 */
		}
	}
	dev = rcu_dereference(md->ims_ndev);
	if (dev && hwq == MD1_IMS_TXQ && READ_ONCE(md->net_tx_ok))
		netif_tx_wake_all_queues(dev);
	rcu_read_unlock();
}

/* ccmni_rx_callback (CCMNI:1080-1153) for a raw-IP device */
static void md1_net_rx(struct cosmo_md1 *md, struct sk_buff *skb, bool ims)
{
	struct md1_cldma *cl = md->cl;
	struct net_device *dev;
	u32 len = skb->len;

	rcu_read_lock();
	dev = ims ? rcu_dereference(md->ims_ndev) : rcu_dereference(md->ndev);
	if (!dev) {
		rcu_read_unlock();
		cl->rx_drop_nodev++;
		kfree_skb(skb);
		return;
	}
	skb->dev = dev;
	skb_reset_mac_header(skb);
	skb_reset_network_header(skb);
	skb->protocol = (skb->data[0] & 0xf0) == 0x60 ? htons(ETH_P_IPV6) : htons(ETH_P_IP);	/* CCMNI:1110-1113 */
	skb->ip_summed = CHECKSUM_NONE;			/* CCMNI:1115 */
	DEV_STATS_INC(dev, rx_packets);			/* CCMNI:1154-1155 */
	DEV_STATS_ADD(dev, rx_bytes, len);
	netif_rx(skb);
	rcu_read_unlock();
}

/*
 * ccci_rpc_remap_queue, PRPC:509-534. There is one net device, ccmni0. The
 * modem sends this mapping when it opens a PDN on a ccmni index; a mapping
 * to the normal queue (Q0) moves ccmni0 to that index, so that a reconnect
 * on ccmni1..6 keeps working. An IMS-queue (Q1) mapping for another index
 * is left alone: an IMS PDN must not take the internet device away.
 */
static void md1_net_remap(struct cosmo_md1 *md, u32 net_if, u32 lhif_q)
{
	if (net_if >= MD1_CCMNI_MAX || !md1_ccmni_ch[net_if].tx) {
		dev_warn(md->dev, "LHIF mapping for ccmni%u: no channel known for it, ignored\n", net_if);
		return;
	}
	/*
	 * v12: with ims0 registered an IMS-queue mapping always belongs to it,
	 * also for the index ccmni0 serves right now. KT attaches on the IMS
	 * APN, so the IMS PDN takes index 0 before the internet PDN exists
	 * (2026-12-07): the mapping used to move ccmni0 to the IMS queue and
	 * ims0 dropped everything. ccmni0 keeps its (now stale) index until
	 * the mapping of the internet PDN moves it.
	 */
	if (lhif_q != LHIF_HWQ_AP_UL_Q0 && rcu_access_pointer(md->ims_ndev)) {
		WRITE_ONCE(md->ims_if, net_if);
		dev_info(md->dev, "LHIF mapping for ccmni%u on q%u (IMS queue): ims0 serves index %u, ccmni0 index %u\n",
			 net_if, lhif_q, net_if, READ_ONCE(md->net_if));
		md1_net_wake(md, MD1_IMS_TXQ);
		return;
	}
	if (lhif_q == LHIF_HWQ_AP_UL_Q0 && net_if == READ_ONCE(md->ims_if))
		WRITE_ONCE(md->ims_if, MD1_IMS_NONE);	/* the index went back to a normal PDN */
	if (net_if != READ_ONCE(md->net_if)) {
		if (lhif_q != LHIF_HWQ_AP_UL_Q0) {
			WRITE_ONCE(md->ims_if, net_if);
			dev_info(md->dev, "LHIF mapping for ccmni%u on q%u (not the normal queue): ccmni0 stays on index %u, ims0 %s index %u\n",
				 net_if, lhif_q, READ_ONCE(md->net_if),
				 rcu_access_pointer(md->ims_ndev) ? "serves" : "(not registered) would serve",
				 net_if);
			md1_net_wake(md, MD1_IMS_TXQ);
			return;
		}
		if (net_if == READ_ONCE(md->ims_if))
			WRITE_ONCE(md->ims_if, MD1_IMS_NONE);	/* the index went back to a normal PDN */
		dev_info(md->dev, "ccmni0 now serves modem ccmni index %u (was %u)\n",
			 net_if, READ_ONCE(md->net_if));
		WRITE_ONCE(md->net_if, net_if);
	}
	if (lhif_q == LHIF_HWQ_AP_UL_Q0) {			/* PRPC:520-524 */
		WRITE_ONCE(md->ccmni0_txq, 0);
		WRITE_ONCE(md->ccmni0_ackq, 0x1);
	} else if (lhif_q == LHIF_HWQ_AP_UL_Q1) {		/* PRPC:525-530 (IMS) */
		WRITE_ONCE(md->ccmni0_txq, 3);
		WRITE_ONCE(md->ccmni0_ackq, 0x3);
	} else {
		dev_err(md->dev, "LHIF mapping: invalid remap for q%u (PRPC:531): kept TX q%u ACK q%u\n",
			lhif_q, md->ccmni0_txq, md->ccmni0_ackq);
		return;
	}
	dev_info(md->dev, "remap port ccmni0 Tx to cldma%u, ACK to cldma%u [PRPC:523, 528]\n",
		 md->ccmni0_txq, md->ccmni0_ackq);
	/* a netdev queue stopped on the old hardware queue must not stay stopped */
	md1_net_wake(md, md->ccmni0_txq);
	md1_net_wake(md, md->ccmni0_ackq);
}

/*
 * Remove ccmni0, md->lock held. Order: no new packet reaches CLDMA
 * (net_tx_ok), carrier off (port_net_md_state_notify WAITING_TO_STOP,
 * CCMNI:1304-1307), unpublish the pointer and wait for RCU readers (RX
 * work, wake), then unregister (waits for every running xmit and flushes
 * the backlog) and free. CLDMA itself is stopped later by md1_cldma_clear.
 */
static void md1_net_teardown(struct cosmo_md1 *md)
{
	struct net_device *dev = rcu_dereference_protected(md->ndev, 1);
	struct net_device *ims = rcu_dereference_protected(md->ims_ndev, 1);

	WRITE_ONCE(md->net_tx_ok, false);
	/* port table defaults for the next modem run (PCFG:54) */
	WRITE_ONCE(md->ccmni0_txq, CCMNI0_TXQ);
	WRITE_ONCE(md->ccmni0_ackq, CCMNI0_ACK_TXQ);
	WRITE_ONCE(md->net_if, 0);
	WRITE_ONCE(md->ims_if, MD1_IMS_NONE);
	if (ims) {
		netif_carrier_off(ims);
		RCU_INIT_POINTER(md->ims_ndev, NULL);
	}
	if (!dev) {
		if (ims) {
			synchronize_rcu();
			unregister_netdev(ims);
			free_netdev(ims);
		}
		return;
	}
	netif_carrier_off(dev);
	RCU_INIT_POINTER(md->ndev, NULL);
	synchronize_rcu();
	unregister_netdev(dev);
	dev_info(md->dev, "ccmni0 (%s) unregistered\n", dev->name);
	free_netdev(dev);
	if (ims) {
		unregister_netdev(ims);
		dev_info(md->dev, "%s unregistered\n", ims->name);
		free_netdev(ims);
	}
}

/* ------------------------------------------------------------------ */
/* Setup and teardown of everything added after 1c                     */
/* ------------------------------------------------------------------ */

/* 1c, before the rings exist; md->lock held */
static int md1_ext_prepare(struct cosmo_md1 *md)
{
	struct md1_cport *fs, *at, *aud = NULL;
	struct md1_cport *xp[MD1_XPORT_N] = { NULL };
	int i;

	if (md->fs_port || md->at_port || md->aud_port) {
		dev_err(md->dev, "ports of an earlier run still present\n");
		return -EBUSY;
	}
	/* PCFG:105-106 ccci_fs: FS_TX/FS_RX, q4, user header; PCFG:103-104 ttyC0: UART2, q5 */
	fs = md1_cport_new(md, "ccci_fs", CCCI_FS_RX, CCCI_FS_TX, MD1_Q_FS, true);
	at = md1_cport_new(md, "cosmo_md1_at", CCCI_UART2_RX, CCCI_UART2_TX, MD1_Q_AT, false);
	/* PCFG:99-100 ccci_aud: PCM_TX/PCM_RX, q0, user header; only with allow_aud */
	if (allow_aud)
		aud = md1_cport_new(md, "ccci_aud", CCCI_PCM_RX, CCCI_PCM_TX, MD1_Q_CTRL, true);
	if (!fs || !at || (allow_aud && !aud)) {
		if (fs)
			kref_put(&fs->ref, md1_cport_release);
		if (at)
			kref_put(&at->ref, md1_cport_release);
		if (aud)
			kref_put(&aud->ref, md1_cport_release);
		return -ENOMEM;
	}
	if (allow_ims) {
		for (i = 0; i < MD1_XPORT_N; i++) {
			xp[i] = md1_cport_new(md, md1_xport_cfg[i].name, md1_xport_cfg[i].rx_ch,
					      md1_xport_cfg[i].tx_ch, md1_xport_cfg[i].q, false);
			if (!xp[i])
				dev_warn(md->dev, "no memory for port %s\n", md1_xport_cfg[i].name);
		}
	}
	mutex_lock(&md->rx_lock);
	md->fs_port = fs;
	md->at_port = at;
	md->aud_port = aud;
	for (i = 0; i < MD1_XPORT_N; i++)
		md->xport[i] = xp[i];
	md->rpc_on = false;
	md->md_ee = false;
	md->rpc_count = 0;
	md->rpc_answered = 0;
	md->tx_count = 0;
	md->t_1c = ktime_get();
	/* ccci_reset_seq_num HIFI:82-87: OUT 0, IN -1 */
	memset(md->tx_seq, 0, sizeof(md->tx_seq));
	for (i = 0; i < MD1_SEQ_CH; i++)
		md->rx_seq[i] = -1;
	/* the vendor checked HS1 (SRAM) through the same counter, HIFC:275-276 */
	if ((md->hs1_hdr[2] & 0xffff) < MD1_SEQ_CH)
		md->rx_seq[md->hs1_hdr[2] & 0xffff] = (md->hs1_hdr[2] >> 16) & 0x7fff;
	for (i = 0; i < CCIF_CH_RINGQ_NUM; i++) {
		md->rings[i].tx_wr = 0;			/* RBUF:166-168 */
		md->rings[i].tx_stuck = false;
	}
	mutex_unlock(&md->rx_lock);
	return 0;
}

/*
 * Undo everything added after 1c, from any state, md->lock held. Called first
 * in "off", on a failed 1c, and on remove. Order: stop TX (in-flight senders
 * see tx_ok false and return), wake and remove the char devices (readers and
 * writers get -EIO), then drop the queues.
 */
static void md1_ext_teardown(struct cosmo_md1 *md)
{
	struct md1_cport *fs, *at, *aud;
	struct md1_cport *xp[MD1_XPORT_N];
	struct md1_pkt *p, *t;
	LIST_HEAD(rpc);
	int i;

	mutex_lock(&md->tx_lock);
	md->tx_ok = false;
	mutex_unlock(&md->tx_lock);

	md1_cport_kill(md, md->fs_port);
	md1_cport_kill(md, md->at_port);
	md1_cport_kill(md, md->aud_port);
	for (i = 0; i < MD1_XPORT_N; i++)
		md1_cport_kill(md, md->xport[i]);

	mutex_lock(&md->rx_lock);
	fs = md->fs_port;
	at = md->at_port;
	aud = md->aud_port;
	md->fs_port = NULL;
	md->at_port = NULL;
	md->aud_port = NULL;
	for (i = 0; i < MD1_XPORT_N; i++) {
		xp[i] = md->xport[i];
		md->xport[i] = NULL;
	}
	md->rpc_on = false;
	list_splice_init(&md->rpc_backlog, &rpc);
	md->rpc_backlog_n = 0;
	mutex_unlock(&md->rx_lock);

	list_for_each_entry_safe(p, t, &rpc, node)
		kfree(p);
	if (fs)
		kref_put(&fs->ref, md1_cport_release);
	if (at)
		kref_put(&at->ref, md1_cport_release);
	if (aud)
		kref_put(&aud->ref, md1_cport_release);
	for (i = 0; i < MD1_XPORT_N; i++)
		if (xp[i])
			kref_put(&xp[i]->ref, md1_cport_release);
}

/* ------------------------------------------------------------------ */
/* Stages                                                              */
/* ------------------------------------------------------------------ */

/* md_cd_stop() (SYS1:534-563) with md_cd_power_off() (PLAT:1011-1053) */
static int md1_power_off(struct cosmo_md1 *md, const char *why)
{
	int ret = 0;

	dev_info(md->dev, "power off (%s)\n", why);
	md1_log_state(md, "off start");

	/* added (REVIEW3): ccmni0 stops taking packets and goes away first (FSM:339
	 * WAITING_TO_STOP blocks port writes before the hardware stop) */
	md1_net_teardown(md);

	/* added (REVIEW2): stop TX, remove /dev/ccci_fs and /dev/cosmo_md1_at, drop queues */
	md1_ext_teardown(md);

	/* SYS1:540 ccif_disable_irq, SYS1:476 wdt_disable_irq */
	md1_irqs_off(md);
	cancel_work_sync(&md->rx_work);
	mutex_lock(&md->rx_lock);
	md->rings_ready = false;
	mutex_unlock(&md->rx_lock);

	/* PLAT:1026: clk_disable_unprepare(scp-sys-md1-main) == PG:713-760 */
	if (md->mtcmos_touched || md1_hw_powered(md)) {
		ret = md1_mtcmos_off(md);
		if (ret) {
			/* added (REVIEW3): CLDMA is AP-side and its clock is still on:
			 * stop and reset it so no DMA outlives the driver */
			md1_cldma_clear(md);
			dev_err(md->dev,
				"power-off stopped: MD1 MTCMOS still on; CCIF clocks, VMODEM and srcclkena left as they are. Reboot to recover.\n");
			md1_log_state(md, "off failed");
			return ret;
		}
		md->mtcmos_touched = false;
	}
	md->md_regs_ok = false;
	md->released = false;

	/* PLAT:1029-1031: srcclkena low byte to 0 */
	if (md->srcclk_touched) {
		md1_rmw(md, md->infra, "INFRA", INFRA_MD_SRCCLKENA, INFRA_MD_SRCCLKENA_MASK, 0,
			"PLAT:1029-1031");
		md->srcclk_touched = false;
	}

	/* PLAT:1036 clk_buf_set_by_flightmode(true): no mainline equivalent, not done */

	/* PLAT:1038 md1_pmic_setting_off() is empty (pmic/mt6358/v1/pmic.c:59-62);
	 * only drop the reference taken in 1a. VMODEM is always-on in mt6358.dtsi. */
	if (md->vmodem_on) {
		regulator_disable(md->vmodem);
		md->vmodem_on = false;
	}

	/* PLAT:1041-1043: gate MD clock mode bits again */
	if (md->topck_touched) {
		md1_rmw(md, md->topck, "TOPCKGEN", TOPCKGEN_CLK_MODE, 0, TOPCKGEN_MD_CLK_BITS,
			"PLAT:1041-1043");
		md->topck_touched = false;
	}

	/* SYS1:549 md_cldma_clear (REVIEW3): wait, stop, reset, then free the rings */
	md1_cldma_clear(md);

	if (md->clks_on) {
		/* SYS1:552: ccci_reset_ccif_hw again (clears SRAM, rewrites magic) */
		if (md->have_smem_layout)
			md1_ccif_hw_reset(md);
		/* SYS1:556 ccci_set_clk_cg(md, 0) */
		clk_bulk_disable_unprepare(md->num_clks, md->clks);
		md->clks_on = false;
	}

	mutex_lock(&md->rx_lock);
	md->hs1_ok = false;
	md->hs2_seen = false;
	mutex_unlock(&md->rx_lock);
	md->stage = MD1_IDLE;
	md1_log_state(md, "off end");
	return 0;
}

static bool md1_touched(struct cosmo_md1 *md)
{
	return md->clks_on || md->vmodem_on || md->topck_touched || md->srcclk_touched ||
	       md->mtcmos_touched;
}

/*
 * Stage 1a (PORTING-PLAN E): clock gates, CCIF and CLDMA reset, topckgen,
 * VMODEM, MTCMOS on, pre_access, read MD PLL version, stop.
 * Order is md_cd_start() SYS1:363-388 then md_cd_power_on() PLAT:942-966.
 */
static int md1_stage_1a(struct cosmo_md1 *md)
{
	int ret;

	if (md->stage != MD1_IDLE) {
		dev_err(md->dev, "1a: stage is \"%s\", want idle\n", md1_stage_name[md->stage]);
		return -EBUSY;
	}
	if (md1_touched(md)) {
		dev_err(md->dev, "1a: an earlier run left state behind (failed off?); reboot first\n");
		return -EBUSY;
	}
	if (!md->have_smem_layout || !md->smem) {
		dev_err(md->dev, "1a: LK smem layout not usable (needed for the CCIF SRAM magic)\n");
		return -ENODEV;
	}
	if (md1_hw_powered(md)) {
		dev_err(md->dev, "1a: MD1 already powered (not by this driver); refusing\n");
		return -EBUSY;
	}
	md1_log_state(md, "1a start");
	dev_info(md->dev, "1a: SPM POWERON_CONFIG_EN reads 0x%08x (not written by this driver)\n",
		 md1_rd(md->spm, SPM_POWERON_CONFIG_EN));

	/* SYS1:364 ccci_set_clk_cg(md, 1) == PLAT:246-262 (CLDMA, CCIF, CCIF1, CCIF2) */
	ret = clk_bulk_prepare_enable(md->num_clks, md->clks);
	if (ret) {
		dev_err(md->dev, "1a: clock enable failed (%d); nothing else touched\n", ret);
		return ret;
	}
	md->clks_on = true;
	md1_trace(md, "1a: %d CCIF/CLDMA clocks enabled [SYS1:364]\n", md->num_clks);

	/* SYS1:372 md_ccif_sram_reset is a subset of the next call (both clear AP SRAM) */
	ret = md1_ccif_hw_reset(md);			/* SYS1:383 */
	if (ret)
		goto fail;
	ret = md1_cldma_hw_reset(md);			/* SYS1:385 */
	if (ret)
		goto fail;

	/* PLAT:943-945 step 1: modem clock setting */
	md->topck_touched = true;
	ret = md1_rmw(md, md->topck, "TOPCKGEN", TOPCKGEN_CLK_MODE, TOPCKGEN_MD_CLK_BITS, 0,
		      "PLAT:943-945");
	if (ret)
		goto fail;

	/* PLAT:950 step 2: md1_pmic_setting_on() only restores the boot VOSEL.
	 * We enable only; never regulator_set_voltage(). */
	ret = regulator_enable(md->vmodem);
	if (ret)
		goto fail;
	md->vmodem_on = true;
	dev_info(md->dev, "1a: VMODEM enabled, %d uV (expected unchanged from stage 0)\n",
		 regulator_get_voltage(md->vmodem));

	/* PLAT:955 clk_buf_set_by_flightmode(false): TODO, no mainline driver (REVIEW.md) */
	dev_warn(md->dev, "1a: skipping clk_buf_set_by_flightmode(false) [PLAT:955], see REVIEW.md\n");

	/* PLAT:957 clk_prepare_enable(scp-sys-md1-main) == PG:761-804 */
	ret = md1_mtcmos_on(md);
	md1_log_state(md, "1a after MTCMOS on");
	if (ret)
		goto fail;
	md->md_regs_ok = true;

	/* PLAT:959 kicker_pbm_by_md: not ported (power budget only) */

	ret = md1_pre_access(md);			/* PLAT:966 */
	if (ret)
		goto fail;

	/*
	 * No MD-side (0x2000xxxx) access in 1a: the vendor first sets srcclkena
	 * (PLAT:968-972) and only then reads 0x20140000 inside md1_pll_init
	 * (PLAT:980). Without it the MD bus clock may be absent and the read
	 * could hang the bus (independent review, 2026-11-30). Stage 1b does
	 * the first MD-side read, in the vendor order.
	 */
	md1_log_state(md, "1a end");
	md->stage = MD1_1A_DONE;
	dev_info(md->dev, "1a done. MD1 powered, held (boot slave not set).\n");
	return 0;

fail:
	dev_err(md->dev, "1a failed (%d); running power-off from the point reached\n", ret);
	md1_power_off(md, "1a failure");
	return ret;
}

/*
 * Stage 1b: srcclkena, PLL, WDT off, boot slave, post_access, IRQs, wait HS1.
 * PLAT:968-986 then md_cd_let_md_go PLAT:996-1009 then SYS1:404-405.
 */
static int md1_stage_1b(struct cosmo_md1 *md)
{
	bool early = READ_ONCE(cldma_early);
	u32 v, stats[2];
	long left;
	int ret;

	if (md->stage != MD1_1A_DONE) {
		dev_err(md->dev, "1b: stage is \"%s\", want 1a done\n", md1_stage_name[md->stage]);
		return -EBUSY;
	}
	/* added (REVIEW3): with cldma_early the rings exist before anything in 1b is
	 * written, as md_cd_late_init runs before md_cd_start (SYS1:319) */
	if (early) {
		ret = md1_cldma_alloc(md);
		if (ret) {
			dev_err(md->dev, "1b: cldma_early=1 but CLDMA rings not available (%d); nothing written\n",
				ret);
			return ret;
		}
	}
	md1_log_state(md, "1b start");

	/* PLAT:969-972 step 4: md srcclkena */
	md->srcclk_touched = true;
	ret = md1_rmw(md, md->infra, "INFRA", INFRA_MD_SRCCLKENA, INFRA_MD_SRCCLKENA_MASK,
		      INFRA_MD_SRCCLKENA_ON, "PLAT:969-972");
	if (ret)
		goto fail;

	ret = md1_pll_init(md);				/* PLAT:982 */
	if (ret)
		goto fail;

	/* PLAT:986 step 6: disable MD WDT */
	ret = md1_md_wr(md, md->md_rgu, "MDRGU", MD_RGU_WDT_MODE, MD_RGU_WDT_MODE_KEY, "PLAT:986");
	if (ret)
		goto fail;

	/* CCIF SRAM magic: already written in 1a by ccci_reset_ccif_hw (CPLAT:170-172) */

	mutex_lock(&md->rx_lock);
	md->hs1_ok = false;
	md->hs2_seen = false;
	md->rings_ready = false;
	reinit_completion(&md->hs1_done);
	mutex_unlock(&md->rx_lock);

	/* PLAT:1004: boot slave, "make boot vector take effect" */
	ret = md1_md_wr(md, md->md_cfg, "MDCFG", MD_CFG_BOOT_SLAVE, 1, "PLAT:1004");
	if (ret)
		goto fail;
	md->released = true;
	if (!md1_md_rd(md, md->md_cfg, "MDCFG", MD_CFG_BOOT_SLAVE, &v))
		dev_info(md->dev, "1b: MD boot slave = 0x%x [PLAT:1005]\n", v);

	ret = md1_post_access(md);			/* PLAT:1007 */
	if (ret)
		goto fail;

	/* SYS1:404-405: WDT and CCIF interrupts. No ring exists yet: ring
	 * channels are acked and ignored until 1c. */
	md1_irqs_on(md);

	/*
	 * SYS1:407 cldma_reset() and SYS1:412 cldma_start(): the vendor starts
	 * the CLDMA RX queues here, before HS1. Done here only with
	 * cldma_early=1 (REVIEW3.md); otherwise stage "net" does it later.
	 */
	if (early) {
		md1_cldma_reset(md);				/* SYS1:407 */
		md1_cldma_start(md);				/* SYS1:412 */
		dev_info(md->dev, "1b: CLDMA reset and started at the vendor position (SYS1:407,412)\n");
	} else {
		dev_warn(md->dev, "1b: CLDMA reset/start (SYS1:407,412) skipped (cldma_early=0)\n");
	}

	md->stage = MD1_1B_DONE;
	md1_read_boot_stats(md, stats);
	dev_info(md->dev, "1b: MD released, boot stats 0x%08x 0x%08x; waiting up to %u ms for HS1\n",
		 stats[0], stats[1], hs1_timeout_ms);
	md1_log_state(md, "1b released");

	/* Called with md->lock held: drop it for the wait so "off" stays possible. */
	mutex_unlock(&md->lock);
	left = wait_for_completion_timeout(&md->hs1_done, msecs_to_jiffies(hs1_timeout_ms));
	mutex_lock(&md->lock);
	if (md->stage != MD1_1B_DONE) {
		dev_info(md->dev, "1b: stage changed to \"%s\" while waiting for HS1\n",
			 md1_stage_name[md->stage]);
		return 0;
	}
	md1_read_boot_stats(md, stats);
	if (!left)
		dev_err(md->dev, "1b: no HS1 within %u ms; boot stats 0x%08x 0x%08x, WDT %s. MD left running: inspect, then \"off\".\n",
			hs1_timeout_ms, stats[0], stats[1], md->wdt_fired ? "fired" : "quiet");
	else
		dev_info(md->dev, "1b done: HS1 recorded, boot stats now 0x%08x 0x%08x\n",
			 stats[0], stats[1]);
	return 0;

fail:
	dev_err(md->dev, "1b failed (%d); running power-off from the point reached\n", ret);
	md1_power_off(md, "1b failure");
	return ret;
}

/* ---- stage 1c helpers ---- */

static bool md1_smem_range_ok(struct cosmo_md1 *md, u32 off, u32 len)
{
	phys_addr_t s = md->smem_phys + off, e = s + len;

	if ((u64)off + len > md->smem_size)
		return false;
	/* never write over the LK tag block (it lives in this memory) */
	if (md->lk_base && s < md->lk_base + md->lk_size && md->lk_base < e)
		return false;
	return true;
}

/* config_ap_side_feature(), MODEM:734-843, with the draft decisions marked */
static u8 md1_ap_mask(struct cosmo_md1 *md, int id)
{
	switch (id) {
	case BOOT_INFO:
	case EXCEPTION_SHARE_MEMORY:
	case CCIF_SHARE_MEMORY:				/* MODEM:741 */
	case CCISM_SHARE_MEMORY_EXP:			/* MODEM:756 */
	case MD_CONSYS_SHARE_MEMORY:			/* MODEM:761 */
	case LWA_SHARE_MEMORY:				/* MODEM:780 */
	case DT_NETD_SHARE_MEMORY:			/* MODEM:781 */
	case DT_USB_SHARE_MEMORY:			/* MODEM:782 */
	case AUDIO_RAW_SHARE_MEMORY:			/* MODEM:783 */
	case MISC_INFO_HIF_DMA_REMAP:			/* MODEM:800 */
	case MULTI_MD_MPU:				/* MODEM:801 */
	case MISC_INFO_RANDOM_SEED_NUM:			/* MODEM:815 */
	case MISC_INFO_GPS_COCLOCK:			/* MODEM:816 */
	case MISC_INFO_SBP_ID:				/* MODEM:817 */
	case MISC_INFO_CCCI:				/* MODEM:818 */
	case MISC_INFO_CLIB_TIME:			/* MODEM:819 */
	case MISC_INFO_C2K:				/* MODEM:820 */
	case EE_AFTER_EPOF:				/* MODEM:822 */
	case AP_CCMNI_MTU:				/* MODEM:823 */
		return F_MUST;
	case MISC_INFO_RTC_32K_LESS:			/* MODEM:803-810 */
		return crystal_32k ? F_NOT_SUPPORT : F_MUST;
	case MD_MTEE_SMEM_ENABLE:			/* MODEM:842 */
		return F_OPTIONAL;
	case CCB_SHARE_MEMORY:		/* vendor MUST (MODEM:778); draft: plan B.7, [선행] */
	case DHL_RAW_SHARE_MEMORY:	/* vendor MUST (MODEM:779); draft: not offered */
	case MD_IMAGE_START_MEMORY:	/* vendor OPTIONAL (MODEM:821); draft: no image address */
	case MD_PHY_CAPTURE:		/* vendor MUST if md1_phy_cap > 0 (MODEM:757); draft: no */
	case CCISM_SHARE_MEMORY:	/* MODEM:752 (no FEATURE_SCP_CCCI_SUPPORT, CFG:48) */
	case MD1MD3_SHARE_MEMORY:	/* MODEM:762 */
	case MISC_INFO_CUSTOMER_VAL:	/* MODEM:833 */
	case MISC_INFO_C2K_MEID:	/* MODEM:838 */
	case SMART_LOGGING_SHARE_MEMORY: /* MODEM:840 */
		return F_NOT_SUPPORT;
	default:			/* incl. CCCI_FAST_HEADER: ENABLE_FAST_HEADER undefined */
		return F_NOT_EXIST;
	}
}

static void md1_rt_append(u8 **p, u8 id, u8 support, const void *data, u32 len)
{
	/* struct ccci_runtime_feature, MODH:324-330; append_runtime_feature MODEM:686-696 */
	(*p)[0] = id;
	(*p)[1] = support;
	(*p)[2] = 0;
	(*p)[3] = 0;
	put_unaligned_le32(len, *p + 4);
	*p += 8;
	if (data && len) {
		memcpy(*p, data, len);
		*p += len;
	}
}

/* ccci_md_prepare_runtime_data(), MODEM:858-1182, into buf (SMEM_RUNTIME_AP_SIZE) */
static int md1_build_runtime(struct cosmo_md1 *md, u8 *buf, u32 *out_len)
{
	const u8 *mdf = (const u8 *)&md->hs1_rt[1];
	u8 *p = buf, *end = buf + SMEM_RUNTIME_AP_SIZE;
	u32 d[4];
	time64_t now;
	int i;

	md->multi_md_mpu = false;
	for (i = 0; i < FEATURE_COUNT; i++) {
		u8 md_mask = mdf[i] & 0xf, md_ver = mdf[i] >> 4;
		u8 ap_mask = md1_ap_mask(md, i), ap_ver = 0;
		u8 sup_mask = 0, sup_ver = 0;
		u32 len = 0;

		if (end - p < 8 + (int)sizeof(d)) {
			dev_err(md->dev, "runtime data would overflow 0x%x bytes\n",
				SMEM_RUNTIME_AP_SIZE);
			return -E2BIG;
		}
		/* MODEM:902-906 */
		if (md_mask == F_MUST && ap_mask < F_MUST) {
			dev_err(md->dev, "1c: MD requires feature %d, AP side does not offer it; not answering\n",
				i);
			return -EOPNOTSUPP;
		}
		/* MODEM:912-933 */
		if (md_mask == F_NOT_EXIST || md_mask == F_MUST) {
			sup_mask = md_mask;
			sup_ver = md_ver;
		} else if (md_mask == F_OPTIONAL) {
			sup_mask = (md_ver == ap_ver && ap_mask >= F_MUST) ? F_MUST : F_NOT_SUPPORT;
			sup_ver = ap_ver;
		} else if (md_mask == F_BACKWARD) {
			sup_mask = (md_ver >= ap_ver) ? F_MUST : F_NOT_SUPPORT;
			sup_ver = ap_ver;
		}
		/* any other MD mask (1 = NOT_SUPPORT) leaves support_info zero, as vendor */

		if (mdf[i] || ap_mask)
			md1_trace(md, "feature %2d: md mask %u ver %u, ap mask %u -> %u ver %u\n",
				  i, md_mask, md_ver, ap_mask, sup_mask, sup_ver);

		if (sup_mask != F_MUST) {
			md1_rt_append(&p, i, sup_mask | (sup_ver << 4), NULL, 0); /* MODEM:1170-1173 */
			continue;
		}
		if (ap_mask < F_MUST) {
			/* BACKWARD with an AP mask below MUST: vendor would fill data
			 * for a feature it does not offer. Refuse rather than guess. */
			dev_err(md->dev, "1c: feature %d resolved to MUST but AP does not offer it\n", i);
			return -EOPNOTSUPP;
		}

		memset(d, 0, sizeof(d));
		switch (i) {
		case BOOT_INFO:		/* MODEM:937-943, ccci_runtime_boot_info MODH:332-337 */
			d[0] = CCCI_CONTROL_RX;
			d[1] = 0;	/* NORMAL_BOOT_ID 0, logging mode MODE_IDLE 0 (MODEM:706-731) */
			len = 16;
			break;
		case EXCEPTION_SHARE_MEMORY:	/* MODEM:944-950 */
			d[0] = md1_md_view(md, SMEM_MDCCCI_DBG);
			d[1] = SMEM_EE_TOTAL_SIZE;
			len = 8;
			break;
		case CCIF_SHARE_MEMORY:		/* MODEM:951-957, size per HIFC:1115 */
			d[0] = md1_md_view(md, SMEM_CCISM_MCU);
			d[1] = md->ccism_size;
			len = 8;
			break;
		case LWA_SHARE_MEMORY:		/* MODEM:1003-1009, MODEM:65 */
		case MD_CONSYS_SHARE_MEMORY:	/* MODEM:1154-1160, MODEM:66 */
			d[0] = md1_md_view(md, SMEM_SIB);
			d[1] = 0;
			len = 8;
			break;
		case MULTI_MD_MPU:		/* MODEM:1010-1015 */
			md->multi_md_mpu = true;
			len = 0;
			break;
		case DT_NETD_SHARE_MEMORY:	/* MODEM:1016-1022 */
			d[0] = md1_md_view(md, SMEM_NETD);
			d[1] = SZ_4K;
			len = 8;
			break;
		case DT_USB_SHARE_MEMORY:	/* MODEM:1023-1029 */
			d[0] = md1_md_view(md, SMEM_USB);
			d[1] = SZ_4K;
			len = 8;
			break;
		case MISC_INFO_HIF_DMA_REMAP:	/* MODEM:1045-1048 */
		case MISC_INFO_RTC_32K_LESS:	/* MODEM:1049-1052 */
		case MISC_INFO_GPS_COCLOCK:	/* MODEM:1059-1062 */
		case EE_AFTER_EPOF:		/* MODEM:1119-1122 */
			len = 16;
			break;
		case MISC_INFO_RANDOM_SEED_NUM:	/* MODEM:1053-1058 */
			d[0] = get_random_u32();
			len = 16;
			break;
		case MISC_INFO_SBP_ID:		/* MODEM:1063-1073: sbp_code unknown, 0 */
			len = 16;
			break;
		case MISC_INFO_CCCI:		/* MODEM:1074-1079 */
			d[0] = BIT(0) | BIT(1);	/* sequence check, polling MD status */
			len = 16;
			break;
		case MISC_INFO_CLIB_TIME:	/* MODEM:1080-1092 */
			now = ktime_get_real_seconds();
			d[0] = lower_32_bits(now);
			d[1] = upper_32_bits(now);
			d[2] = 0;	/* current_time_zone: not known here */
			d[3] = 0;
			len = 16;
			break;
		case MISC_INFO_C2K:		/* MODEM:1093-1112, no MD3 on this board */
			if (md->c2k_lte_mode == 1)
				d[0] |= BIT(1);
			if (md->c2k_lte_mode == 2)
				d[0] |= BIT(2);
			len = 16;
			break;
		case AP_CCMNI_MTU:		/* MODEM:1123-1127 */
			d[0] = NET_RX_BUF - CCCI_HEADER_LEN;
			len = 4;
			break;
		case AUDIO_RAW_SHARE_MEMORY:	/* MODEM:1133-1139 */
			d[0] = md1_md_view(md, SMEM_AUDIO);
			d[1] = SMEM_AUDIO_SIZE;
			len = 8;
			break;
		case CCISM_SHARE_MEMORY_EXP:	/* MODEM:1140-1146 */
			d[0] = md1_md_view(md, SMEM_CCISM_MCU_EXP);
			d[1] = SMEM_CCISM_MCU_EXP_SIZE;
			len = 8;
			break;
		case MD_MTEE_SMEM_ENABLE:	/* MODEM:1161-1166 */
			d[0] = md->mtee;
			len = 4;
			break;
		default:
			/* MODEM:1167-1168: a MUST feature with no case appends nothing */
			dev_warn(md->dev, "feature %d MUST but has no vendor data case: not appended\n", i);
			continue;
		}
		md1_rt_append(&p, i, sup_mask | (sup_ver << 4), d, len);
	}
	*out_len = p - buf;
	return 0;
}

/* ccci_create_ringbuf(), RBUF:137-171, for each queue (HIFC:1051-1117, 1019-1049) */
static u32 md1_create_rings(struct cosmo_md1 *md, u32 off, const u32 *rx, const u32 *tx,
			    struct md1_ring *rings)
{
	u32 start = off;
	int i;

	for (i = 0; i < CCIF_CH_RINGQ_NUM; i++) {
		u32 buflen = RBF_CTL_LEN + rx[i] + tx[i];
		u8 *b = (u8 *)md->smem + off;
		u32 *ctl = (u32 *)(b + 8);

		memset(b, 0, buflen);					/* RBUF:148 */
		put_unaligned_le32(RBF_HEADER, b);			/* RBUF:150-151 */
		put_unaligned_le32(RBF_HEADER, b + 4);
		put_unaligned_le32(RBF_FOOTER, b + buflen - 4);		/* RBUF:155-156 */
		put_unaligned_le32(RBF_FOOTER, b + buflen - 8);
		ctl[2] = rx[i];						/* RBUF:163-168 */
		ctl[5] = tx[i];
		if (rings) {
			rings[i].off = off;
			rings[i].rx_len = rx[i];
			rings[i].tx_len = tx[i];
			rings[i].stuck = false;
		}
		off += buflen;
	}
	return off - start;
}

/*
 * Stage 1c: answer HS1 with runtime data, then only log what the modem sends.
 * ccci_md_prepare_runtime_data (MODEM:858) + md_cd_send_runtime_data_v2
 * (SYS1:714-766).
 */
static int md1_stage_1c(struct cosmo_md1 *md)
{
	u32 ap[AP_RT_V2_WORDS], words, rt_len, normal, exp, pkt;
	u8 *buf;
	int ret, i;

	if (md->stage != MD1_1B_DONE || !md->hs1_ok) {
		dev_err(md->dev, "1c: needs 1b done with a valid HS1 (stage \"%s\", HS1 %s)\n",
			md1_stage_name[md->stage], md->hs1_ok ? "yes" : "no");
		return -EBUSY;
	}
	if (crystal_32k < 0) {
		dev_err(md->dev, "1c: set module parameter crystal_32k to 0 or 1 first (MISC_INFO_RTC_32K_LESS)\n");
		return -EINVAL;
	}
	if (md->wdt_fired) {
		dev_err(md->dev, "1c: MD WDT fired; run off\n");
		return -EIO;
	}
	if (md->smem_size < SMEM_NEEDED ||
	    !md1_smem_range_ok(md, SMEM_RUNTIME_DATA, SMEM_RUNTIME_DATA_SIZE) ||
	    !md1_smem_range_ok(md, SMEM_DBM, SMEM_DBM_S) ||
	    !md1_smem_range_ok(md, SMEM_CCISM_MCU, SMEM_CCISM_MCU_SIZE) ||
	    !md1_smem_range_ok(md, SMEM_CCISM_MCU_EXP, SMEM_CCISM_MCU_EXP_SIZE)) {
		dev_err(md->dev, "1c: share memory too small or overlaps the LK tag block\n");
		return -EINVAL;
	}

	/* added (REVIEW2): port queues exist before the doorbell so no FS packet is lost */
	ret = md1_ext_prepare(md);
	if (ret)
		return ret;

	buf = kzalloc(SMEM_RUNTIME_AP_SIZE, GFP_KERNEL);
	if (!buf) {
		md1_ext_teardown(md);
		return -ENOMEM;
	}

	mutex_lock(&md->rx_lock);

	/* rings first: the CCIF_SHARE_MEMORY size is the ring total (HIFC:1115) */
	normal = 0;
	for (i = 0; i < CCIF_CH_RINGQ_NUM; i++)
		normal += RBF_CTL_LEN + ring_rx_size[i] + ring_tx_size[i];
	exp = 0;
	for (i = 0; i < CCIF_CH_RINGQ_NUM; i++)
		exp += RBF_CTL_LEN + 2 * ring_exp_size[i];
	if (normal > SMEM_CCISM_MCU_SIZE || exp > SMEM_CCISM_MCU_EXP_SIZE) {	/* HIFC:1067 */
		ret = -E2BIG;
		goto out;
	}
	md->ccism_size = normal;

	ret = md1_build_runtime(md, buf, &rt_len);
	if (ret)
		goto out;	/* nothing written to share memory or SRAM yet */

	md1_create_rings(md, SMEM_CCISM_MCU, ring_rx_size, ring_tx_size, md->rings);
	md1_create_rings(md, SMEM_CCISM_MCU_EXP, ring_exp_size, ring_exp_size, NULL);
	md1_trace(md, "1c: rings at smem+0x%x (%u bytes) and +0x%x (%u bytes) [HIFC:1051-1117]\n",
		  SMEM_CCISM_MCU, normal, SMEM_CCISM_MCU_EXP, exp);

	/* runtime data region: vendor cleared it at first boot (SYS1:323) */
	memset((u8 *)md->smem + SMEM_RUNTIME_DATA, 0, SMEM_RUNTIME_DATA_SIZE);
	memcpy((u8 *)md->smem + SMEM_RUNTIME_DATA, buf, rt_len);
	md1_trace(md, "1c: %u bytes of AP runtime data at smem+0x%x [MODEM:858-1182]\n",
		  rt_len, SMEM_RUNTIME_DATA);
	print_hex_dump(KERN_INFO, "cosmo-md1 AP rt: ", DUMP_PREFIX_OFFSET, 16, 4, buf, rt_len,
		       false);

	/* ap_query_md_feature(_v2_1), SYS1:639-688 */
	memset(ap, 0, sizeof(ap));
	ap[0] = AP_FEATURE_PATTERN;
	ap[1] = 0x1 << 12;	/* feature_set[1]: mask 0, version 1 (SYS1:656-659, 683-686) */
	ap[18] = md1_md_view(md, SMEM_RUNTIME_DATA);
	ap[19] = SMEM_RUNTIME_AP_SIZE;
	ap[20] = ap[18] + SMEM_RUNTIME_AP_SIZE;
	ap[21] = SMEM_RUNTIME_MD_SIZE;
	ap[22] = md->smem_md_view;				/* noncacheable total */
	ap[23] = md->smem_md1_size + md->smem_md1md3_size;	/* MODEM:320 */
	if (md->multi_md_mpu) {
		ap[17] = MULTI_MD_MPU_SUPPORT;			/* SYS1:671 */
		if (md->ccb_addr && md->ccb_size) {		/* SYS1:679-680, MODEM:341-345 */
			ap[24] = MD_VIEW_BASE + MD_VIEW_CACHE_OFFSET +
				 (u32)(md->ccb_addr - round_down(md->ccb_addr, SZ_1M));
			ap[25] = md->ccb_size;
		}
		ap[38] = AP_FEATURE_PATTERN;
		words = AP_RT_V2_1_WORDS;
	} else {
		ap[17] = INTERNAL_MODEM;			/* SYS1:646 */
		ap[24] = AP_FEATURE_PATTERN;			/* tail, then 120 reserved bytes */
		words = AP_RT_V2_WORDS;
	}
	pkt = words * 4 + CCCI_HEADER_LEN;

	/* md_cd_smem_sub_region_init(), SYS1:613-637 (DISABLE_PBM_FEATURE undefined: zeros) */
	{
		u32 *dbm = (u32 *)((u8 *)md->smem + SMEM_DBM);

		memset(dbm, 0, SMEM_DBM_S);
		dbm[0] = SMEM_DBM_GUARD;
		dbm[1] = SMEM_DBM_GUARD;
		dbm[SMEM_DBM_SIZE / 4 + 2] = SMEM_DBM_GUARD;
		dbm[SMEM_DBM_SIZE / 4 + 3] = SMEM_DBM_GUARD;
	}

	/* ccif_hif_fill_rt_header(), HIFC:1224-1231 */
	writel(0, md->ap_ccif + CCIF_CHDATA + SRAM_UP_HEADER);
	writel(pkt, md->ap_ccif + CCIF_CHDATA + SRAM_UP_HEADER + 4);
	writel(CCCI_CONTROL_TX, md->ap_ccif + CCIF_CHDATA + SRAM_UP_HEADER + 8);
	writel(MD_INIT_CHK_ID, md->ap_ccif + CCIF_CHDATA + SRAM_UP_HEADER + 12);
	/* SYS1:739/752 memset_io then fill */
	for (i = 0; i < (int)words; i++)
		writel(ap[i], md->ap_ccif + CCIF_CHDATA + SRAM_AP_RT + 4 * i);
	md1_trace(md, "1c: AP query (%s, %u bytes) written to AP_CCIF SRAM 0x1f0/0x200 [HIFC:1224-1239]\n",
		  md->multi_md_mpu ? "v2_1" : "v2", pkt);

	md->rings_ready = true;
	wmb();	/* share memory and SRAM visible before the doorbell */

	/* md_ccif_send(H2D_SRAM), HIFC:592-607 */
	if (readl(md->ap_ccif + CCIF_BUSY) & BIT(CCIF_CH_SRAM)) {
		dev_err(md->dev, "1c: CCIF channel 15 busy; runtime data not sent\n");
		md->rings_ready = false;
		ret = -EBUSY;
		goto out;
	}
	writel(BIT(CCIF_CH_SRAM), md->ap_ccif + CCIF_BUSY);
	writel(CCIF_CH_SRAM, md->ap_ccif + CCIF_TCHNUM);
	md1_trace(md, "W AP_CCIF+0x04 = 0x%08lx, +0x0c = %d [HIFC:601-602]\n",
		  BIT(CCIF_CH_SRAM), CCIF_CH_SRAM);
	md->stage = MD1_1C_DONE;
	/* added (REVIEW2): the ring TX path may be used from now on; nothing uses it before 1d */
	mutex_lock(&md->tx_lock);
	md->tx_ok = true;
	mutex_unlock(&md->tx_lock);
	dev_info(md->dev, "1c done: runtime data sent. Nothing is answered before stage 1d.\n");
	ret = 0;
out:
	mutex_unlock(&md->rx_lock);
	kfree(buf);
	if (ret)
		md1_ext_teardown(md);
	return ret;
}

/*
 * Stage 1d: answer RPC as port_rpc.c does, including the requests that came
 * in after 1c, and from now on answer the system echo test. HS2 is logged by
 * the control channel handler whenever it comes.
 */
static int md1_stage_1d(struct cosmo_md1 *md)
{
	struct md1_pkt *p, *t;
	LIST_HEAD(todo);
	unsigned int n = 0;

	if (md->stage != MD1_1C_DONE) {
		dev_err(md->dev, "1d: stage is \"%s\", want 1c done\n", md1_stage_name[md->stage]);
		return -EBUSY;
	}
	if (md->wdt_fired || md->md_ee) {
		dev_err(md->dev, "1d: modem WDT or exception seen; run off\n");
		return -EIO;
	}
	mutex_lock(&md->rx_lock);
	md->rpc_on = true;
	list_splice_init(&md->rpc_backlog, &todo);
	md->rpc_backlog_n = 0;
	list_for_each_entry_safe(p, t, &todo, node) {
		md1_rpc_handle(md, p->data, p->len);
		list_del(&p->node);
		kfree(p);
		n++;
	}
	mutex_unlock(&md->rx_lock);
	md->stage = MD1_1D_DONE;
	dev_info(md->dev, "1d done: %u kept RPC request(s) handled; RPC answered from now on. HS2 %s.\n",
		 n, md->hs2_seen ? "seen" : "not yet seen");
	return 0;
}

/* Stage fs: /dev/ccci_fs (PCFG:105-106, PCHR, PROX) for a userspace NVRAM daemon */
static int md1_stage_fs(struct cosmo_md1 *md)
{
	int ret;

	if (!allow_fs) {
		dev_err(md->dev, "fs: module parameter allow_fs is 0\n");
		return -EPERM;
	}
	if (md->stage != MD1_1D_DONE || !md->fs_port) {
		dev_err(md->dev, "fs: stage is \"%s\", want 1d done\n", md1_stage_name[md->stage]);
		return -EBUSY;
	}
	md->fs_port->misc.parent = md->dev;
	ret = misc_register(&md->fs_port->misc);
	if (ret) {
		dev_err(md->dev, "fs: misc_register failed (%d)\n", ret);
		return ret;
	}
	md->fs_port->registered = true;
	md->stage = MD1_FS_DONE;
	dev_info(md->dev, "fs done: /dev/ccci_fs (0600), %u packet(s) already queued\n",
		 md->fs_port->qlen);
	return 0;
}

/* Stage at: /dev/cosmo_md1_at, raw AT bytes of ttyC0 (PCFG:103-104) */
static int md1_stage_at(struct cosmo_md1 *md)
{
	int ret;

	if (!allow_at) {
		dev_err(md->dev, "at: module parameter allow_at is 0\n");
		return -EPERM;
	}
	if (md->stage != MD1_FS_DONE || !md->at_port) {
		dev_err(md->dev, "at: stage is \"%s\", want fs done\n", md1_stage_name[md->stage]);
		return -EBUSY;
	}
	if (at_wwan) {
		struct wwan_port *wp = wwan_create_port(md->dev, WWAN_PORT_AT, &md1_wwan_ops,
							NULL, md->at_port);

		if (IS_ERR(wp)) {
			dev_err(md->dev, "at: wwan_create_port failed (%ld)\n", PTR_ERR(wp));
			return PTR_ERR(wp);
		}
		spin_lock(&md->at_port->lock);
		md->at_port->wport = wp;
		spin_unlock(&md->at_port->lock);
		md->at_port->registered = true;
		md->stage = MD1_AT_DONE;
		dev_info(md->dev, "at done: WWAN AT port, HS2 %s\n",
			 md->hs2_seen ? "seen" : "NOT seen");
		return 0;
	}
	md->at_port->misc.parent = md->dev;
	ret = misc_register(&md->at_port->misc);
	if (ret) {
		dev_err(md->dev, "at: misc_register failed (%d)\n", ret);
		return ret;
	}
	md->at_port->registered = true;
	md->stage = MD1_AT_DONE;
	dev_info(md->dev, "at done: /dev/cosmo_md1_at (0600), HS2 %s, %u packet(s) queued\n",
		 md->hs2_seen ? "seen" : "NOT seen (writes return -ENODEV until HS2)",
		 md->at_port->qlen);
	return 0;
}

/*
 * Stage aud: /dev/ccci_aud (PCFG:99-100, SPEECH-PROTOCOL.md 1.1, 5), any time
 * after 1d with HS2 seen. Like "net" it leaves md->stage alone, so fs and at
 * stay possible. The port object (and ch 4 queueing) exists only if
 * allow_aud was set when 1c ran.
 */
static int md1_stage_aud(struct cosmo_md1 *md)
{
	int ret;

	if (!allow_aud) {
		dev_err(md->dev, "aud: module parameter allow_aud is 0\n");
		return -EPERM;
	}
	if (md->stage < MD1_1D_DONE || !md->hs2_seen || md->md_ee || md->wdt_fired) {
		dev_err(md->dev, "aud: needs 1d done, HS2 seen, no exception (stage \"%s\", HS2 %d, ee %d, wdt %d)\n",
			md1_stage_name[md->stage], md->hs2_seen, md->md_ee, md->wdt_fired);
		return -EBUSY;
	}
	if (!md->aud_port) {
		dev_err(md->dev, "aud: no port object; allow_aud must be 1 before stage 1c\n");
		return -ENODEV;
	}
	if (md->aud_port->registered) {
		dev_err(md->dev, "aud: /dev/ccci_aud already registered\n");
		return -EBUSY;
	}
	md->aud_port->misc.parent = md->dev;
	ret = misc_register(&md->aud_port->misc);
	if (ret) {
		dev_err(md->dev, "aud: misc_register failed (%d)\n", ret);
		return ret;
	}
	md->aud_port->registered = true;
	dev_info(md->dev, "aud done: /dev/ccci_aud (0600), %u packet(s) already queued\n",
		 md->aud_port->qlen);
	return 0;
}

/* Stage ims: register the devices of the IMS ports created at 1c (allow_ims=1). */
static int md1_stage_ims(struct cosmo_md1 *md)
{
	int i, ret, done = 0;

	if (!allow_ims) {
		dev_err(md->dev, "ims: module parameter allow_ims is 0\n");
		return -EPERM;
	}
	if (md->stage < MD1_1D_DONE || !md->hs2_seen || md->md_ee || md->wdt_fired) {
		dev_err(md->dev, "ims: needs 1d done, HS2 seen, no exception\n");
		return -EBUSY;
	}
	for (i = 0; i < MD1_XPORT_N; i++) {
		struct md1_cport *c = md->xport[i];

		if (!c || c->registered)
			continue;
		c->misc.parent = md->dev;
		ret = misc_register(&c->misc);
		if (ret) {
			dev_err(md->dev, "ims: misc_register of %s failed (%d)\n", md1_xport_cfg[i].name, ret);
			continue;
		}
		c->registered = true;
		done++;
		dev_info(md->dev, "ims: /dev/%s (0600), ch %u/%u q%u, %u packet(s) already queued\n",
			 md1_xport_cfg[i].name, c->rx_ch, c->tx_ch, c->q_no, c->qlen);
	}
	return done ? 0 : -ENODEV;
}

/*
 * Stage net (REVIEW3.md): any time after 1d with HS2 seen (it does not
 * change md->stage, so fs and at stay possible). If 1b did not start CLDMA
 * (cldma_early=0), allocate the rings and run cldma_reset + cldma_start
 * now. Then register ccmni0, carrier off and down: nothing is sent on the
 * data path until userspace brings the interface up.
 */
static int md1_stage_net(struct cosmo_md1 *md)
{
	struct md1_net_priv *p;
	struct net_device *dev;
	int ret;

	if (!allow_net) {
		dev_err(md->dev, "net: module parameter allow_net is 0\n");
		return -EPERM;
	}
	if (md->stage < MD1_1D_DONE || !md->hs2_seen || md->md_ee || md->wdt_fired) {
		dev_err(md->dev, "net: needs 1d done, HS2 seen, no exception (stage \"%s\", HS2 %d, ee %d, wdt %d)\n",
			md1_stage_name[md->stage], md->hs2_seen, md->md_ee, md->wdt_fired);
		return -EBUSY;
	}
	if (rcu_access_pointer(md->ndev)) {
		dev_err(md->dev, "net: ccmni0 already registered\n");
		return -EBUSY;
	}
	if (!md->cl || !md->cl->started) {
		ret = md1_cldma_alloc(md);
		if (ret)
			return ret;
		md1_cldma_reset(md);			/* SYS1:407, late */
		md1_cldma_start(md);			/* SYS1:412, late */
		dev_info(md->dev, "net: CLDMA reset and started late (after HS2, not at SYS1:407-412)\n");
	}

	dev = alloc_netdev_mqs(sizeof(*p), "ccmni%d", NET_NAME_ENUM, md1_net_setup,
			       CCMNI_NUM_TXQ, 1);
	if (!dev)
		return -ENOMEM;	/* CLDMA keeps running; "off" stops it */
	p = netdev_priv(dev);
	p->md = md;
	SET_NETDEV_DEV(dev, md->dev);
	netif_carrier_off(dev);			/* carrier on only in open (CCMNI:359) */
	WRITE_ONCE(md->net_tx_ok, true);
	ret = register_netdev(dev);
	if (ret) {
		WRITE_ONCE(md->net_tx_ok, false);
		dev_err(md->dev, "net: register_netdev failed (%d)\n", ret);
		free_netdev(dev);
		return ret;
	}
	rcu_assign_pointer(md->ndev, dev);
	dev_info(md->dev, "net done: %s registered (raw IP, MTU %u, TX q%u / ACK q%u, down). Nothing is sent until it is brought up.\n",
		 dev->name, dev->mtu, md->ccmni0_txq, md->ccmni0_ackq);
	if (ims_net) {
		/* added: a second raw-IP device for the PDN on the IMS queue; a
		 * failure here leaves ccmni0 as it is */
		struct net_device *ims = alloc_netdev_mqs(sizeof(*p), "ims%d", NET_NAME_ENUM,
							  md1_net_setup, CCMNI_NUM_TXQ, 1);

		if (!ims) {
			dev_warn(md->dev, "net: no memory for ims0\n");
			return 0;
		}
		p = netdev_priv(ims);
		p->md = md;
		p->ims = true;
		SET_NETDEV_DEV(ims, md->dev);
		netif_carrier_off(ims);
		ret = register_netdev(ims);
		if (ret) {
			dev_warn(md->dev, "net: register_netdev for ims0 failed (%d)\n", ret);
			free_netdev(ims);
			return 0;
		}
		rcu_assign_pointer(md->ims_ndev, ims);
		dev_info(md->dev, "net: %s registered (raw IP, TX q%u, down)\n", ims->name, MD1_IMS_TXQ);
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* Read-only dump                                                      */
/* ------------------------------------------------------------------ */

static void md1_dump_tags(struct cosmo_md1 *md, const u8 *blk, const char *label)
{
	u32 off = 0, i;

	if (!blk)
		return;
	for (i = 0; i < md->lk_tag_num && i < LK_TAG_MAX; i++) {
		char name[LK_TAG_NAME_LEN];
		u32 doff, dsize, next, first = 0;

		if ((u64)off + LK_TAG_V2_LEN > md->lk_size) {
			dev_info(md->dev, "%s tag %u: offset 0x%x outside block\n", label, i, off);
			break;
		}
		memcpy(name, blk + off, LK_TAG_NAME_LEN);
		name[LK_TAG_NAME_LEN - 1] = '\0';
		doff = get_unaligned_le32(blk + off + 64);
		dsize = get_unaligned_le32(blk + off + 68);
		next = get_unaligned_le32(blk + off + 72);
		if ((u64)doff + dsize <= md->lk_size && dsize >= 4)
			first = get_unaligned_le32(blk + doff);
		dev_info(md->dev, "%s tag %2u: %-24s off 0x%04x size %4u first 0x%08x%s\n",
			 label, i, name, doff, dsize, first,
			 (u64)doff + dsize > md->lk_size ? " (DATA OUTSIDE BLOCK)" : "");
		if (next <= off || next >= md->lk_size)
			break;
		off = next;
	}
}

static void md1_stage_dump(struct cosmo_md1 *md)
{
	static const u32 spm_regs[] = { 0x000, 0x180, 0x184, 0x320, 0x394, 0x398 };
	static const u32 infra_regs[] = { 0x090, 0x094, 0x0ac, 0x0c8, 0x220, 0x224, 0x228,
					  0x250, 0x254, 0x258, 0x370, 0xc00, 0xf0c };
	u32 cg1, stats[2];
	u8 *live;
	int i;

	dev_info(md->dev, "dump: stage \"%s\" clks %d vmodem %d mtcmos %d md_regs_ok %d released %d irqs 0x%lx wdt %d\n",
		 md1_stage_name[md->stage], md->clks_on, md->vmodem_on, md->mtcmos_touched,
		 md->md_regs_ok, md->released, md->irq_enabled, md->wdt_fired);
	for (i = 0; i < ARRAY_SIZE(spm_regs); i++)
		dev_info(md->dev, "dump: SPM+0x%03x = 0x%08x\n", spm_regs[i],
			 md1_rd(md->spm, spm_regs[i]));
	for (i = 0; i < ARRAY_SIZE(infra_regs); i++)
		dev_info(md->dev, "dump: INFRA+0x%03x = 0x%08x\n", infra_regs[i],
			 md1_rd(md->infra, infra_regs[i]));
	dev_info(md->dev, "dump: TOPCKGEN+0x000 = 0x%08x APMIXED+0x000 = 0x%08x\n",
		 md1_rd(md->topck, 0), md1_rd(md->apmixed, 0));
	dev_info(md->dev, "dump: vmodem %s, %d uV\n",
		 regulator_is_enabled(md->vmodem) ? "enabled" : "disabled",
		 regulator_get_voltage(md->vmodem));

	/* CCIF registers only when its clock gates are open */
	cg1 = md1_rd(md->infra, INFRA_CG1_STA);
	if (md->clks_on || !(cg1 & (INFRA_CG1_CCIF_AP | INFRA_CG1_CCIF_MD)))
		dev_info(md->dev, "dump: AP_CCIF CON 0x%08x BUSY 0x%08x START 0x%08x RCHNUM 0x%08x\n",
			 readl(md->ap_ccif + CCIF_CON), readl(md->ap_ccif + CCIF_BUSY),
			 readl(md->ap_ccif + CCIF_START), readl(md->ap_ccif + CCIF_RCHNUM));
	else
		dev_info(md->dev, "dump: CCIF gated (CG1 sta 0x%08x), not read\n", cg1);

	if (md1_hw_powered(md)) {
		md1_read_boot_stats(md, stats);
		dev_info(md->dev, "dump: MD boot stats 0x%08x 0x%08x\n", stats[0], stats[1]);
	}
	/* added (REVIEW3): CLDMA registers, read only, only with its clock on */
	if (md1_cl_regs_ok(md))
		dev_info(md->dev, "dump: CLDMA AO SO_CFG 0x%08x SO_STATUS 0x%08x SO_CUR 0x%08x DL_MTU %u L2RIMR0 0x%08x | PD UL_STATUS 0x%08x L2TISAR0 0x%08x L2TIMR0 0x%08x L2RISAR0 0x%08x IP_BUSY 0x%08x UL_ERR 0x%08x SO_ERR 0x%08x DMA_ERR 0x%08x\n",
			 readl(md->cl_ao + CL_AO_SO_CFG), readl(md->cl_ao + CL_AO_SO_STATUS),
			 readl(md->cl_ao + CL_AO_SO_CURRENT_ADDR),
			 readl(md->cl_ao + CL_AO_DL_MTU_SIZE), readl(md->cl_ao + CL_AO_L2RIMR0),
			 readl(md->cl_pd + CL_PD_UL_STATUS), readl(md->cl_pd + CL_PD_L2TISAR0),
			 readl(md->cl_pd + CL_PD_L2TIMR0), readl(md->cl_pd + CL_PD_L2RISAR0),
			 readl(md->cl_pd + CL_PD_IP_BUSY), readl(md->cl_pd + CL_PD_UL_ERROR),
			 readl(md->cl_pd + CL_PD_SO_ERROR), readl(md->cl_pd + CL_PD_DMA_ERR));
	/* 0x2000xxxx is read only while the guard allows it */
	if (md->md_regs_ok && md->stage >= MD1_1B_DONE && !md1_md_side_ok(md, "dump")) {
		u32 a, b, c;

		a = readl(md->md_pll);
		b = readl(md->md_pll + 0xf00);
		c = readl(md->md_cfg + MD_CFG_BOOT_SLAVE);
		dev_info(md->dev, "dump: MDPLL+0x0 0x%08x MDPLL+0xf00 0x%08x MDCFG+0x24 0x%08x\n",
			 a, b, c);
	}

	dev_info(md->dev, "dump: /chosen ccci,modem_info_v2 (%d words): %*ph\n",
		 md->lk_raw_words, md->lk_raw_words * 4, md->lk_raw);
	dev_info(md->dev, "dump: LK base 0x%llx size 0x%x err %d version %u tags %u -> %s\n",
		 md->lk_base, md->lk_size, (int)md->lk_err, md->lk_version, md->lk_tag_num,
		 md->tags_ok ? "usable" : "NOT usable");
	if (md->have_smem_layout)
		dev_info(md->dev, "dump: smem base 0x%llx md1 +0x%x size 0x%x md1md3 size 0x%x total 0x%x; AP-MD1 phys %pa MD view 0x%08x; CCB 0x%llx+0x%x; phy_cap 0x%x c2k %u mtee %u\n",
			 md->smem_base, md->smem_md1_off, md->smem_md1_size,
			 md->smem_md1md3_size, md->smem_total, &md->smem_phys, md->smem_md_view,
			 md->ccb_addr, md->ccb_size, md->phy_cap, md->c2k_lte_mode, md->mtee);
	md1_dump_tags(md, md->tags, "copy");

	/* compare with the live block; read only, never zeroed */
	if (md->tags && md->lk_base) {
		live = memremap(md->lk_base, md->lk_size, MEMREMAP_WC);
		if (live) {
			bool same = !memcmp(live, md->tags, md->lk_size);

			dev_info(md->dev, "dump: live LK tag block %s the copy taken at probe\n",
				 same ? "matches" : "DIFFERS FROM");
			if (!same)
				md1_dump_tags(md, live, "live");
			memunmap(live);
		}
	}
	md1_log_state(md, "dump");
}

/* ------------------------------------------------------------------ */
/* LK tags (probe, read only)                                          */
/* ------------------------------------------------------------------ */

static const u8 *md1_find_tag(struct cosmo_md1 *md, const char *want, u32 min_size)
{
	u32 off = 0, i;

	for (i = 0; i < md->lk_tag_num && i < LK_TAG_MAX; i++) {
		u32 doff, dsize, next;

		if ((u64)off + LK_TAG_V2_LEN > md->lk_size)
			return NULL;
		doff = get_unaligned_le32(md->tags + off + 64);
		dsize = get_unaligned_le32(md->tags + off + 68);
		next = get_unaligned_le32(md->tags + off + 72);
		/* UTIL:286: strcmp on the 64-byte name; bounded here */
		if (!strncmp((const char *)md->tags + off, want, LK_TAG_NAME_LEN) &&
		    (u64)doff + dsize <= md->lk_size && dsize >= min_size)
			return md->tags + doff;
		if (next <= off || next >= md->lk_size)
			return NULL;
		off = next;
	}
	return NULL;
}

/*
 * Validation of a tag block (added, REVIEW3.md section 1; the vendor parser
 * UTIL:255-293 checks nothing). Applied the same way to the live block and
 * to the firmware dump: the length is the one /chosen gives, each of the
 * lk_tag_num tags has a NUL-terminated printable name, its data inside the
 * block after its header, a forward next offset, and smem_layout is present
 * with a non-zero base and AP-MD1 size.
 */
static bool md1_lk_check(struct cosmo_md1 *md, const u8 *blk, size_t len, const char *what)
{
	u32 off = 0, i, j, doff, dsize, next;
	bool smem = false;

	if (len != md->lk_size) {
		dev_warn(md->dev, "LK tags (%s): %zu bytes, /chosen says %u\n", what, len, md->lk_size);
		return false;
	}
	for (i = 0; i < md->lk_tag_num; i++) {
		const char *name = (const char *)blk + off;
		size_t nl;

		if ((u64)off + LK_TAG_V2_LEN > len)
			goto bad;
		nl = strnlen(name, LK_TAG_NAME_LEN);
		if (!nl || nl == LK_TAG_NAME_LEN)
			goto bad;
		for (j = 0; j < nl; j++)
			if (!isgraph(name[j]))
				goto bad;
		doff = get_unaligned_le32(blk + off + 64);
		dsize = get_unaligned_le32(blk + off + 68);
		next = get_unaligned_le32(blk + off + 72);
		if (doff < off + LK_TAG_V2_LEN || (u64)doff + dsize > len)
			goto bad;
		if (i + 1 < md->lk_tag_num ? (next <= off || next >= len) : next > len)
			goto bad;
		if (!strcmp(name, "smem_layout") && dsize >= 36 &&
		    get_unaligned_le64(blk + doff) && get_unaligned_le32(blk + doff + 12))
			smem = true;
		off = next;
	}
	if (!smem) {
		dev_warn(md->dev, "LK tags (%s): no usable smem_layout tag\n", what);
		return false;
	}
	return true;
bad:
	dev_warn(md->dev, "LK tags (%s): tag %u at offset 0x%x does not validate (overwritten after the modem ran?)\n",
		 what, i, off);
	return false;
}

/* T1: the verbatim 3016-byte stage-0 dump of this unit (NOTES.md), never written anywhere */
static void md1_lk_from_firmware(struct cosmo_md1 *md)
{
	const struct firmware *fw;
	int ret;

	ret = request_firmware_direct(&fw, LK_TAGS_FW, md->dev);
	if (ret) {
		dev_warn(md->dev, "LK tags: /lib/firmware/%s not loaded (%d)\n", LK_TAGS_FW, ret);
		return;
	}
	if (md1_lk_check(md, fw->data, fw->size, "firmware " LK_TAGS_FW)) {
		md->tags = devm_kmemdup(md->dev, fw->data, fw->size, GFP_KERNEL);
		if (md->tags)
			md->lk_src = "firmware file " LK_TAGS_FW " (stage-0 dump; live block did not validate)";
	}
	release_firmware(fw);
}

static void md1_parse_lk(struct cosmo_md1 *md)
{
	struct device_node *np;
	const u8 *raw, *t;
	void *blk;
	int len;

	np = of_find_node_by_path("/chosen");
	raw = np ? of_get_property(np, "ccci,modem_info_v2", &len) : NULL;	/* UTIL:997 */
	if (!raw || len < LK_INFO_V2_LEN) {
		of_node_put(np);
		dev_warn(md->dev, "no usable /chosen ccci,modem_info_v2\n");
		return;
	}
	md->lk_raw_words = min_t(int, len / 4, ARRAY_SIZE(md->lk_raw));
	memcpy(md->lk_raw, raw, md->lk_raw_words * 4);
	/* struct _ccci_lk_info_v2 (UTIL:75-83), little-endian as LK writes it (UTIL:852) */
	md->lk_base = get_unaligned_le64(raw);
	md->lk_size = get_unaligned_le32(raw + 8);
	md->lk_err = get_unaligned_le32(raw + 12);
	md->lk_version = get_unaligned_le32(raw + 16);
	md->lk_tag_num = get_unaligned_le32(raw + 20);
	of_node_put(np);

	/* UTIL:863-880, plus stricter checks */
	if (!md->lk_base || md->lk_err || md->lk_version != 2 || !md->lk_size ||
	    md->lk_size > LK_INFO_MAX_SIZE || !md->lk_tag_num || md->lk_tag_num > LK_TAG_MAX) {
		dev_warn(md->dev, "LK info rejected: base 0x%llx size 0x%x err %d version %u tags %u\n",
			 md->lk_base, md->lk_size, (int)md->lk_err, md->lk_version, md->lk_tag_num);
		return;
	}
	if (region_intersects(md->lk_base, md->lk_size, IORESOURCE_SYSTEM_RAM,
			      IORES_DESC_NONE) != REGION_DISJOINT) {
		dev_warn(md->dev, "LK tag block 0x%llx is in System RAM; not mapping it\n",
			 md->lk_base);
		return;
	}
	blk = memremap(md->lk_base, md->lk_size, MEMREMAP_WC);
	if (blk) {
		/* probe-time copy of the live block, exported read-only in debugfs */
		md->lk_live = devm_kmemdup(md->dev, blk, md->lk_size, GFP_KERNEL);
		memunmap(blk);
	}
	/* added (REVIEW3, T1): live block first, then the stage-0 dump, same checks */
	if (md->lk_live && md1_lk_check(md, md->lk_live, md->lk_size, "live block")) {
		md->tags = md->lk_live;
		md->lk_src = "live block";
	} else {
		md1_lk_from_firmware(md);
	}
	if (!md->tags) {
		dev_err(md->dev, "LK tags: neither the live block nor /lib/firmware/%s is usable; stages refuse to run\n",
			LK_TAGS_FW);
		return;
	}
	dev_info(md->dev, "LK tags: using the %s\n", md->lk_src);
	md->tags_ok = true;

	/* struct _smem_layout UTIL:580-589 (36 bytes used) */
	t = md1_find_tag(md, "smem_layout", 36);
	if (t) {
		md->smem_base = get_unaligned_le64(t);
		md->smem_md1_off = get_unaligned_le32(t + 8);
		md->smem_md1_size = get_unaligned_le32(t + 12);
		md->smem_md1md3_size = get_unaligned_le32(t + 28);
		md->smem_total = get_unaligned_le32(t + 32);
		md->have_smem_layout = md->smem_base && md->smem_md1_size;
	}
	t = md1_find_tag(md, "ccb_info", 12);			/* UTIL:591-594, 615 */
	if (t) {
		md->ccb_addr = get_unaligned_le64(t);
		md->ccb_size = get_unaligned_le32(t + 8);
	}
	t = md1_find_tag(md, "md1_phy_cap", 4);			/* UTIL:625 */
	if (t)
		md->phy_cap = get_unaligned_le32(t);
	t = md1_find_tag(md, "opt_c2k_lte_mode", 4);		/* MODEM:1099 */
	if (t)
		md->c2k_lte_mode = get_unaligned_le32(t);
	t = md1_find_tag(md, "mtee_support", 4);		/* UTIL:683 */
	if (t)
		md->mtee = get_unaligned_le32(t);
	if (md->phy_cap)
		dev_warn(md->dev, "md1_phy_cap 0x%x > 0: vendor would offer MD_PHY_CAPTURE; this draft does not\n",
			 md->phy_cap);

	if (!md->have_smem_layout) {
		dev_warn(md->dev, "LK smem_layout tag missing\n");
		return;
	}
	/* md_resv_smem_addr = base + ap_md1_offset (UTIL:654-655) */
	md->smem_phys = md->smem_base + md->smem_md1_off;
	md->smem_size = md->smem_md1_size;
	/* MODEM:324-326 */
	md->smem_md_view = MD_VIEW_BASE + (u32)(md->smem_phys - round_down(md->smem_phys, SZ_32M));
	if (region_intersects(md->smem_phys, md->smem_size, IORESOURCE_SYSTEM_RAM,
			      IORES_DESC_NONE) != REGION_DISJOINT) {
		dev_warn(md->dev, "AP-MD1 share memory %pa is in System RAM; refusing\n",
			 &md->smem_phys);
		md->have_smem_layout = false;
		return;
	}
	/* mapping only; nothing is written before stage 1c */
	md->smem = devm_memremap(md->dev, md->smem_phys, md->smem_size, MEMREMAP_WC);
	if (IS_ERR(md->smem)) {
		md->smem = NULL;
		md->have_smem_layout = false;
	}
}

/* ------------------------------------------------------------------ */
/* debugfs                                                             */
/* ------------------------------------------------------------------ */

static ssize_t md1_run_write(struct file *file, const char __user *ubuf, size_t count,
			     loff_t *ppos)
{
	struct cosmo_md1 *md = file->private_data;
	char buf[8], *cmd;
	size_t n = min(count, sizeof(buf) - 1);
	int ret;

	if (copy_from_user(buf, ubuf, n))
		return -EFAULT;
	buf[n] = '\0';
	cmd = strim(buf);

	mutex_lock(&md->lock);
	if (sysfs_streq(cmd, "dump")) {
		md1_stage_dump(md);
		ret = 0;
	} else if (sysfs_streq(cmd, "1a")) {
		ret = md1_stage_1a(md);
	} else if (sysfs_streq(cmd, "1b")) {
		ret = md1_stage_1b(md);
	} else if (sysfs_streq(cmd, "1c")) {
		ret = md1_stage_1c(md);
	} else if (sysfs_streq(cmd, "1d")) {
		ret = md1_stage_1d(md);
	} else if (sysfs_streq(cmd, "fs")) {
		ret = md1_stage_fs(md);
	} else if (sysfs_streq(cmd, "at")) {
		ret = md1_stage_at(md);
	} else if (sysfs_streq(cmd, "net")) {
		ret = md1_stage_net(md);
	} else if (sysfs_streq(cmd, "aud")) {
		ret = md1_stage_aud(md);
	} else if (sysfs_streq(cmd, "ims")) {
		ret = md1_stage_ims(md);
	} else if (sysfs_streq(cmd, "off")) {
		ret = md1_power_off(md, "requested");
	} else {
		ret = -EINVAL;
	}
	mutex_unlock(&md->lock);
	return ret ? ret : count;
}

static const struct file_operations md1_run_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.write = md1_run_write,
	.llseek = noop_llseek,
};

static int md1_status_show(struct seq_file *s, void *unused)
{
	struct cosmo_md1 *md = s->private;
	int q;

	seq_printf(s, "stage: %s\n", md1_stage_name[md->stage]);
	seq_printf(s, "clks %d vmodem %d topck %d srcclk %d mtcmos %d md_regs_ok %d released %d irqs 0x%lx wdt %d\n",
		   md->clks_on, md->vmodem_on, md->topck_touched, md->srcclk_touched,
		   md->mtcmos_touched, md->md_regs_ok, md->released, md->irq_enabled,
		   md->wdt_fired);
	seq_printf(s, "MD1_PWR_CON 0x%08x PWR_STATUS 0x%08x/0x%08x\n",
		   md1_rd(md->spm, SPM_MD1_PWR_CON), md1_rd(md->spm, SPM_PWR_STATUS),
		   md1_rd(md->spm, SPM_PWR_STATUS_2ND));
	seq_printf(s, "LK tags %s (source: %s), smem %s (phys %pa size 0x%x md view 0x%08x)\n",
		   md->tags_ok ? "ok" : "unusable", md->lk_src ?: "none",
		   md->have_smem_layout ? "ok" : "unusable",
		   &md->smem_phys, md->smem_size, md->smem_md_view);

	mutex_lock(&md->rx_lock);
	seq_printf(s, "HS1: %s", md->hs1_ok ? "recorded" : "none");
	if (md->hs1_ok) {
		seq_printf(s, " hdr %08x %08x %08x %08x boot stats %08x %08x\nfeature_set: %*ph\n",
			   md->hs1_hdr[0], md->hs1_hdr[1], md->hs1_hdr[2], md->hs1_hdr[3],
			   md->hs1_boot_stats[0], md->hs1_boot_stats[1],
			   FEATURE_COUNT, &md->hs1_rt[1]);
	} else {
		seq_puts(s, "\n");
	}
	seq_printf(s, "multi_md_mpu %d rings %s rx packets %u HS2 %s\n", md->multi_md_mpu,
		   md->rings_ready ? "ready" : "none", md->rx_count, md->hs2_seen ? "seen" : "no");
	for (q = 0; q < CCIF_CH_RINGQ_NUM && md->rings_ready; q++)
		seq_printf(s, "  q%d off 0x%x rx %u tx %u%s tx_wr %u%s\n", q, md->rings[q].off,
			   md->rings[q].rx_len, md->rings[q].tx_len,
			   md->rings[q].stuck ? " STUCK" : "", md->rings[q].tx_wr,
			   md->rings[q].tx_stuck ? " TX STUCK" : "");
	seq_printf(s, "tx %s, packets sent %lu; md exception %d; rpc %s, requests %u, answered %u, kept %u\n",
		   md->tx_ok ? "on" : "off", md->tx_count, md->md_ee,
		   md->rpc_on ? "answering" : "not answering", md->rpc_count, md->rpc_answered,
		   md->rpc_backlog_n);
	for (q = 0; q < 3; q++) {
		struct md1_cport *c = q == 2 ? md->aud_port : q ? md->at_port : md->fs_port;

		if (!c)
			continue;
		spin_lock(&c->lock);
		seq_printf(s, "/dev/%s: %s, %s, queued %u%s, rx %lu tx %lu dropped %lu\n",
			   c->misc.name, c->registered ? "registered" : "not registered",
			   c->opened ? "open" : "closed", c->qlen,
			   c->rx_full ? " (ring holds more)" : "", c->rx_pkts, c->tx_pkts,
			   c->rx_drop);
		spin_unlock(&c->lock);
	}
	mutex_unlock(&md->rx_lock);

	/* added (REVIEW3); md->lock keeps the rings from being freed meanwhile,
	 * the counters themselves are read without the data-path locks */
	mutex_lock(&md->lock);
	seq_printf(s, "CLDMA: hw %s, cldma_early %d, rings %s", md->cl_hw_ok ? "ok" : "unavailable",
		   cldma_early, md->cl ? "allocated" : "none");
	if (md->cl) {
		struct md1_cldma *cl = md->cl;

		seq_printf(s, ", %s%s, active tx 0x%x rx 0x%x, irqs %lu, rx %lu pkts %lu bytes, drop len %lu netif %lu nodev %lu nomem %lu, err irq tx %lu rx %lu\n",
			   cl->started ? "started" : "not started",
			   cl->running ? " running" : "", cl->txq_active, cl->rxq_active, cl->irqs,
			   cl->rx_pkts, cl->rx_bytes, cl->rx_drop_len, cl->rx_drop_netif,
			   cl->rx_drop_nodev, cl->rx_nomem, cl->tx_err_irq, cl->rx_err_irq);
		for (q = 0; q < CL_TXQ_NUM; q++)
			seq_printf(s, "  txq%d budget %d done %u xmit %u sent %lu freed %lu busy %lu\n",
				   q, cl->txq[q].budget, cl->txq[q].done, cl->txq[q].xmit,
				   cl->txq[q].sent, cl->txq[q].freed, cl->txq[q].busy);
		seq_printf(s, "  rxq0 done %u\n", cl->rxq.done);
	} else {
		seq_puts(s, "\n");
	}
	seq_printf(s, "ccmni0: %s, tx %s, TX q%u ACK q%u; adc_raw given for %u channel(s)\n",
		   rcu_access_pointer(md->ndev) ? "registered" : "not registered",
		   READ_ONCE(md->net_tx_ok) ? "allowed" : "refused", md->ccmni0_txq,
		   md->ccmni0_ackq, adc_raw_n);
	mutex_unlock(&md->lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(md1_status);

/* ------------------------------------------------------------------ */
/* Probe                                                               */
/* ------------------------------------------------------------------ */

/* map without claiming: some of these blocks may be shared with other nodes */
static void __iomem *md1_map(struct platform_device *pdev, const char *name)
{
	struct resource *res = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);

	if (!res) {
		dev_err(&pdev->dev, "missing reg \"%s\"\n", name);
		return IOMEM_ERR_PTR(-EINVAL);
	}
	return devm_ioremap(&pdev->dev, res->start, resource_size(res)) ?:
	       IOMEM_ERR_PTR(-ENOMEM);
}

static struct regmap *md1_syscon(struct device *dev, const char *prop)
{
	struct regmap *map = syscon_regmap_lookup_by_phandle(dev->of_node, prop);

	if (IS_ERR(map))
		dev_err(dev, "syscon \"%s\": %ld\n", prop, PTR_ERR(map));
	return map;
}

static int md1_probe(struct platform_device *pdev)
{
	static const char *const irq_names[IRQ_NUM] = { "ccif0", "ccif1", "wdt" };
	struct device *dev = &pdev->dev;
	struct cosmo_md1 *md;
	int i, ret;

	md = devm_kzalloc(dev, sizeof(*md), GFP_KERNEL);
	if (!md)
		return -ENOMEM;
	md->dev = dev;
	mutex_init(&md->lock);
	mutex_init(&md->rx_lock);
	mutex_init(&md->tx_lock);
	INIT_LIST_HEAD(&md->rpc_backlog);
	spin_lock_init(&md->irq_lock);
	INIT_WORK(&md->rx_work, md1_rx_work);
	init_completion(&md->hs1_done);
	platform_set_drvdata(pdev, md);

	md->spm = md1_syscon(dev, "mediatek,scpsys");
	md->infra = md1_syscon(dev, "mediatek,infracfg");
	md->topck = md1_syscon(dev, "mediatek,topckgen");
	md->apmixed = md1_syscon(dev, "mediatek,apmixedsys");
	if (IS_ERR(md->spm) || IS_ERR(md->infra) || IS_ERR(md->topck) || IS_ERR(md->apmixed))
		return -ENODEV;

	md->ap_ccif = md1_map(pdev, "ap-ccif");
	md->md_ccif = md1_map(pdev, "md-ccif");
	md->boot_stats = md1_map(pdev, "md-boot-stats");
	md->md_cfg = md1_map(pdev, "md-cfg");
	md->md_rgu = md1_map(pdev, "md-rgu");
	md->md_pll = md1_map(pdev, "md-pll");
	md->md_clksw = md1_map(pdev, "md-clksw");
	if (IS_ERR(md->ap_ccif) || IS_ERR(md->md_ccif) || IS_ERR(md->boot_stats) ||
	    IS_ERR(md->md_cfg) || IS_ERR(md->md_rgu) || IS_ERR(md->md_pll) ||
	    IS_ERR(md->md_clksw))
		return -ENOMEM;

	ret = devm_clk_bulk_get_all(dev, &md->clks);
	if (ret < 0)
		return dev_err_probe(dev, ret, "clocks\n");
	md->num_clks = ret;

	md->rst_ccif = devm_reset_control_get_exclusive(dev, "ccif");
	if (IS_ERR(md->rst_ccif))
		return dev_err_probe(dev, PTR_ERR(md->rst_ccif), "reset ccif\n");
	md->rst_cldma_ao = devm_reset_control_get_exclusive(dev, "cldma-ao");
	if (IS_ERR(md->rst_cldma_ao))
		return dev_err_probe(dev, PTR_ERR(md->rst_cldma_ao), "reset cldma-ao\n");
	md->rst_cldma_pd = devm_reset_control_get_exclusive(dev, "cldma-pd");
	if (IS_ERR(md->rst_cldma_pd))
		return dev_err_probe(dev, PTR_ERR(md->rst_cldma_pd), "reset cldma-pd\n");

	md->vmodem = devm_regulator_get(dev, "vmodem");
	if (IS_ERR(md->vmodem))
		return dev_err_probe(dev, PTR_ERR(md->vmodem), "vmodem\n");

	for (i = 0; i < IRQ_NUM; i++) {
		md->irq[i] = platform_get_irq_byname(pdev, irq_names[i]);
		if (md->irq[i] < 0)
			return md->irq[i];
		/* requested disabled; enabled only in 1b (SYS1:404-405) */
		ret = devm_request_irq(dev, md->irq[i],
				       i == IRQ_WDT ? md1_wdt_isr : md1_ccif_isr,
				       IRQF_NO_AUTOEN, irq_names[i], md);
		if (ret)
			return dev_err_probe(dev, ret, "irq %s\n", irq_names[i]);
	}

	/*
	 * added (REVIEW3): CLDMA blocks, IRQ (requested disabled, enabled by
	 * cldma_start as CLD:1733) and the 36-bit DMA mask the vendor sets
	 * (SYS1:1178-1179, 1216-1217). Missing pieces only disable the net path.
	 */
	spin_lock_init(&md->cl_lock);
	atomic_set(&md->cl_irq_on, 0);
	md->ccmni0_txq = CCMNI0_TXQ;
	md->ccmni0_ackq = CCMNI0_ACK_TXQ;
	md->net_if = 0;
	md->ims_if = MD1_IMS_NONE;
	md->cl_ao = md1_map(pdev, "cldma-ao");
	md->cl_pd = md1_map(pdev, "cldma-pdn");
	md->cl_irq = platform_get_irq_byname_optional(pdev, "cldma");
	if (IS_ERR(md->cl_ao) || IS_ERR(md->cl_pd) || md->cl_irq <= 0) {
		dev_warn(dev, "CLDMA registers or IRQ missing: stage \"net\" and cldma_early unavailable\n");
		md->cl_ao = NULL;
		md->cl_pd = NULL;
	} else if (devm_request_irq(dev, md->cl_irq, md1_cl_isr, IRQF_NO_AUTOEN, "cldma", md)) {
		dev_warn(dev, "CLDMA IRQ %d not requested: net path unavailable\n", md->cl_irq);
	} else if (cldma_dma_bits < 32 || cldma_dma_bits > CL_DMA_BITS) {
		dev_warn(dev, "cldma_dma_bits %u outside 32..%d: net path unavailable\n",
			 cldma_dma_bits, CL_DMA_BITS);
	} else if (dma_set_mask_and_coherent(dev, DMA_BIT_MASK(cldma_dma_bits))) {
		dev_warn(dev, "%u-bit DMA mask refused: net path unavailable\n", cldma_dma_bits);
	} else {
		md->cl_hw_ok = true;
		dev_info(dev, "CLDMA: AO/PDN mapped, IRQ %d (disabled), DMA mask %u bits\n",
			 md->cl_irq, cldma_dma_bits);
	}

	md1_parse_lk(md);

	md->dbg = debugfs_create_dir("cosmo-md1", NULL);
	debugfs_create_file("run", 0200, md->dbg, md, &md1_run_fops);
	debugfs_create_file("status", 0400, md->dbg, md, &md1_status_fops);
	if (md->lk_live) {
		/* added (REVIEW3, T1): read-only blob, to refresh the firmware dump */
		md->lk_blob.data = md->lk_live;
		md->lk_blob.size = md->lk_size;
		debugfs_create_blob("lk_tags_live", 0400, md->dbg, &md->lk_blob);
	}

	md1_log_state(md, "probe");
	dev_info(dev, "draft loaded; nothing powered. LK tags %s, smem %s. Stages via debugfs cosmo-md1/run\n",
		 md->tags_ok ? "ok" : "unusable", md->have_smem_layout ? "ok" : "unusable");
	return 0;
}

static void md1_remove(struct platform_device *pdev)
{
	struct cosmo_md1 *md = platform_get_drvdata(pdev);

	/* waits for a running stage write to finish */
	debugfs_remove_recursive(md->dbg);
	mutex_lock(&md->lock);
	if (md1_touched(md))
		md1_power_off(md, "module remove");
	md1_net_teardown(md);	/* added (REVIEW3); idempotent */
	md1_cldma_clear(md);	/* added (REVIEW3); idempotent; frees only a stopped block */
	md1_ext_teardown(md);	/* idempotent; md is freed after this (devm) */
	md1_irqs_off(md);
	mutex_unlock(&md->lock);
	cancel_work_sync(&md->rx_work);
}

static void md1_shutdown(struct platform_device *pdev)
{
	struct cosmo_md1 *md = platform_get_drvdata(pdev);

	mutex_lock(&md->lock);
	if (md1_touched(md))
		md1_power_off(md, "shutdown");
	mutex_unlock(&md->lock);
}

/*
 * System resume with the modem kept running (cosmo-lte SUSPEND_MODEM=keep).
 * ccci_modem_restore_reg (mt6771/md_sys1_platform.c:1144-1235, called from
 * the vendor's syscore resume): deep sleep powers down the CLDMA "PDN"
 * register bank, so after resume the UL start addresses read 0 and the RX
 * queue and the L2/L3 interrupt masks are gone. Without this the downlink
 * stalls after a suspend (rx 7 / tx 261 packets) and the modem raises an
 * exception about a minute later (2026-12-02). The AO bank (SO start
 * address, L2RIMR) keeps its contents. Runs with device IRQs still off.
 */
static int md1_resume_noirq(struct device *dev)
{
	struct cosmo_md1 *md = dev_get_drvdata(dev);
	struct md1_cldma *cl;
	unsigned long flags;
	bool lost;
	int q;

	if (!md)
		return 0;
	cl = md->cl;
	if (!cl || !cl->running || !md->cl_pd || !md->cl_ao)
		return 0;
	if (md->ap_ccif)
		writel(0x1, md->ap_ccif + CCIF_CON);		/* arbitration, MDP:1158 */

	spin_lock_irqsave(&md->cl_lock, flags);
	lost = !readl(md->cl_pd + CL_PD_UL_START_ADDR(0)) &&
	       !readl(md->cl_pd + CL_PD_UL_START_ADDR_4MSB);	/* MDP:1160-1162 */
	if (!lost) {
		if (!readl(md->cl_ao + CL_AO_SO_STATUS)) {	/* MDP:1165-1167 */
			writel(CL_BM_ALL_QUEUE & BIT(0), md->cl_pd + CL_PD_SO_RESUME_CMD);
			readl(md->cl_pd + CL_PD_SO_RESUME_CMD);
		}
	} else {
		writel(CL_BM_ALL_QUEUE & BIT(0), md->cl_pd + CL_PD_SO_RESUME_CMD);	/* MDP:1179-1180 */
		readl(md->cl_pd + CL_PD_SO_RESUME_CMD);
		for (q = 0; q < CL_TXQ_NUM; q++) {		/* MDP:1183-1215 */
			dma_addr_t a = cl->txq[q].req[cl->txq[q].done].gpd_addr;

			writel(lower_32_bits(a), md->cl_pd + CL_PD_UL_START_ADDR(q));
			md1_cl_set_4msb(md->cl_pd + CL_PD_UL_START_ADDR_4MSB, q, a);
			writel(lower_32_bits(a), md->cl_ao + CL_AO_UL_START_ADDR_BK(q));
			md1_cl_set_4msb(md->cl_ao + CL_AO_UL_START_ADDR_BK_4MSB, q, a);
		}
		wmb();						/* MDP:1217 */
		cl->txq_started = false;			/* MDP:1219-1220 */
		cl->txq_active |= CL_BM_ALL_QUEUE;
		writel(CL_TX_INT_DONE | CL_TX_INT_QE | CL_TX_INT_ERROR,	/* MDP:1225-1226 */
		       md->cl_pd + CL_PD_L2TIMCR0);
		writel(CL_BM_INT_ALL, md->cl_pd + CL_PD_L3TIMCR0);	/* MDP:1228-1231 */
		writel(CL_BM_INT_ALL, md->cl_pd + CL_PD_L3TIMCR1);
		writel(CL_BM_INT_ALL, md->cl_pd + CL_PD_L3RIMCR0);
		writel(CL_BM_INT_ALL, md->cl_pd + CL_PD_L3RIMCR1);
	}
	spin_unlock_irqrestore(&md->cl_lock, flags);
	if (cl->wq)
		queue_delayed_work(cl->wq, &cl->rxq.work, 0);	/* drain what came in */
	dev_info(dev, "resume: CLDMA %s (SO_STATUS 0x%x UL_STATUS 0x%x)\n",
		 lost ? "PDN registers restored" : "PDN registers kept, RX resumed",
		 readl(md->cl_ao + CL_AO_SO_STATUS), readl(md->cl_pd + CL_PD_UL_STATUS));
	return 0;
}

static const struct dev_pm_ops md1_pm_ops = {
	.resume_noirq = md1_resume_noirq,
};

static const struct of_device_id md1_of_match[] = {
	{ .compatible = "cosmo,mt6771-md1-draft" },
	{ }
};
MODULE_DEVICE_TABLE(of, md1_of_match);

static struct platform_driver md1_driver = {
	.probe = md1_probe,
	.remove = md1_remove,
	.shutdown = md1_shutdown,
	.driver = {
		.name = "cosmo-md1",
		.of_match_table = md1_of_match,
		.pm = &md1_pm_ops,
	},
};
module_platform_driver(md1_driver);

MODULE_DESCRIPTION("Cosmo Communicator MT6771 MD1 staged power-on (draft)");
MODULE_LICENSE("GPL");
