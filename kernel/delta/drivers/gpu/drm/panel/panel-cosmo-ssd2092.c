// SPDX-License-Identifier: GPL-2.0-only
/*
 * Planet Computers Cosmo Communicator panel: Solomon SSD2092 TDDI controller,
 * 1080x2160, 4-lane DSI sync-pulse video mode.
 *
 * Stock reference (vendor kernel 4.4, LCM aeon_ssd2092_fhd_dsi_solomon,
 * drivers/misc/mediatek/lcm/aeon_ssd2092_fhd_dsi_solomon/): the init table
 * below is generated from the stock init_setting[] table, in order, without
 * its first two entries (0x28, 0x10) and its last two (0x11, 0x29), which
 * are sent by the code around it. Power sequences follow the stock source:
 *
 *   on:  reset low, bias +5.4 V then -5.4 V (MT6370 DSV; lcm_resume_power),
 *        reset 0/20 ms/1/10 ms/0/10 ms/1/20 ms (lcm_poweron), 0x28, 0x10,
 *        init table, 0x11 + 120 ms, 0x29 + 50 ms (lcm_init). DSI is already
 *        up in LP-11 (prepare_prev_first).
 *   off: 0x28 + 50 ms, 0x10 + 120 ms, 10 ms, reset low (lcm_suspend), bias
 *        -5.4 V off then +5.4 V off (lcm_suspend_power). Unlike the NT36672
 *        panel, stock holds this one in reset while it is off.
 *
 * Packet types as the stock DSI driver (ddp_dsi.c DSI_set_cmdq_V2): command
 * < 0xB0 as DCS, otherwise as generic writes; all sent in low-power mode.
 *
 * Timings are the stock ones (hfp 26, hsa 4, hbp 20; vfp 76, vsa 1, vbp 43).
 * Stock sets the DSI PLL to 502 MHz (1004 Mbit/s per lane). The pixel clock
 * here is the nominal 60 Hz one (928 Mbit/s per lane), the value the PennyOS
 * driver for this panel runs on glass (planet-community/pennyos,
 * kernel/drivers/panel-planet-ssd2092.c). mtk_dsi adds D-PHY overhead per
 * line that these porches cannot absorb, so the real rate is below 60 Hz
 * and mtk_dsi warns about it ("HFP + HBP less than d-phy").
 *
 * The SSD2092 is a TDDI: the panel reset also resets its touch half, which
 * then has to be booted again. The touch driver (cosmo-ssd2092-ts) listens on
 * cosmo_ssd2092_panel_notifier: event 1 once the panel has been initialised,
 * event 0 before it is put into reset.
 *
 * Panel check: Cosmos shipped with an NT36672 or an SSD2092 panel. LK probes
 * the panel and names the one it found in the /chosen "atag,videolfb" blob.
 * If that blob does not name the SSD2092, the driver sends nothing to the
 * panel and powers the device off: the panel stays as LK left it (lit, bias
 * on), and nothing else could turn it off for sleep. Without the blob (e.g.
 * after kexec, where the first kernel already checked) the driver carries on.
 */

#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/reboot.h>
#include <linux/regulator/consumer.h>
#include <linux/string.h>

#include <drm/drm_connector.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>

#include <video/mipi_display.h>

BLOCKING_NOTIFIER_HEAD(cosmo_ssd2092_panel_notifier);
EXPORT_SYMBOL_GPL(cosmo_ssd2092_panel_notifier);

struct cosmo_panel {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi;
	struct gpio_desc *reset_gpio;	/* active low: 1 = held in reset */
	struct regulator *vsp;
	struct regulator *vsn;
	enum drm_panel_orientation orientation;
};

static inline struct cosmo_panel *to_cosmo_panel(struct drm_panel *panel)
{
	return container_of(panel, struct cosmo_panel, panel);
}

/* Generated from the stock table, 182 commands: [len, cmd, params...] */
static const u8 cosmo_ssd2092_init[] = {
	3, 0xb5, 0x00, 0x00,
	3, 0xb3, 0x03, 0x96,
	3, 0xb4, 0x21, 0xff,
	3, 0xe1, 0x00, 0x00,
	4, 0xe1, 0x03, 0x00, 0x10,
	3, 0xb0, 0x04, 0x01,
	3, 0xb0, 0x07, 0x14,
	3, 0xc6, 0x04, 0x2d,
	3, 0xb9, 0x0e, 0x44,
	3, 0xc1, 0x0c, 0x26,
	3, 0xc1, 0x08, 0x99,
	3, 0xb9, 0x23, 0x00,
	3, 0xc2, 0x04, 0x0f,
	3, 0xb9, 0x11, 0x22,
	3, 0xb9, 0x12, 0x22,
	3, 0xb9, 0x13, 0x22,
	3, 0xb3, 0x19, 0x0b,
	3, 0xb0, 0x3d, 0xc8,
	3, 0xb3, 0x0f, 0x20,
	2, 0x36, 0x02,
	3, 0xc7, 0x01, 0x09,
	3, 0xb3, 0x15, 0x80,
	3, 0xb3, 0x1e, 0x02,
	3, 0xb3, 0x14, 0xc0,
	3, 0xb3, 0x16, 0x50,
	3, 0xb3, 0x1c, 0xe4,
	3, 0xb3, 0x28, 0x09,
	3, 0xb3, 0x24, 0x19,
	3, 0xb0, 0x12, 0x00,
	3, 0xb0, 0x13, 0x14,
	3, 0xb0, 0x1a, 0x00,
	3, 0xb0, 0x1b, 0x14,
	3, 0xc1, 0x0d, 0x87,
	3, 0xc1, 0x0e, 0x87,
	23, 0xc3, 0x00, 0x10, 0x2e, 0x3e, 0x48, 0x5e, 0x6b, 0x7a, 0x83, 0x97, 0xa3, 0xa8, 0xa5, 0xac, 0xad, 0xb5, 0xc1, 0xc4, 0x4e, 0x4f, 0x59, 0x5a,
	23, 0xc3, 0x15, 0x10, 0x2e, 0x3e, 0x48, 0x5e, 0x6b, 0x7a, 0x83, 0x97, 0xa3, 0xa8, 0xa5, 0xac, 0xad, 0xb5, 0xc1, 0xc4, 0x4e, 0x4f, 0x59, 0x5a,
	3, 0xbb, 0x01, 0x8a,
	3, 0xbb, 0x02, 0x23,
	3, 0xbb, 0x03, 0xbc,
	3, 0xbb, 0x04, 0xc0,
	3, 0xbb, 0x05, 0x19,
	3, 0xbb, 0x06, 0x37,
	3, 0xbb, 0x07, 0xee,
	3, 0xbb, 0x08, 0xdd,
	3, 0xbb, 0x09, 0xcc,
	3, 0xbb, 0x0a, 0x36,
	3, 0xbb, 0x0b, 0x70,
	3, 0xbb, 0x0c, 0x00,
	3, 0xbb, 0x0d, 0x8a,
	3, 0xbb, 0x0e, 0x23,
	3, 0xbb, 0x0f, 0xbc,
	3, 0xbb, 0x10, 0xc0,
	3, 0xbb, 0x11, 0x18,
	3, 0xbb, 0x12, 0xa7,
	3, 0xbb, 0x13, 0xee,
	3, 0xbb, 0x14, 0xdd,
	3, 0xbb, 0x15, 0xcc,
	3, 0xbb, 0x16, 0x36,
	3, 0xbb, 0x17, 0x70,
	3, 0xbb, 0x18, 0x00,
	3, 0xbb, 0x31, 0x01,
	3, 0xbd, 0x00, 0xf0,
	3, 0xbd, 0x01, 0xf0,
	3, 0xbd, 0x02, 0xf0,
	3, 0xbd, 0x03, 0xf0,
	3, 0xbd, 0x1a, 0x02,
	3, 0xbd, 0x1b, 0x24,
	3, 0xbd, 0x1d, 0x01,
	3, 0xbd, 0x1e, 0x01,
	3, 0xbd, 0x21, 0x00,
	3, 0xbd, 0x1f, 0x79,
	3, 0xbd, 0x20, 0x14,
	3, 0xbd, 0x22, 0x89,
	3, 0xbd, 0x23, 0x13,
	3, 0xbd, 0x24, 0x35,
	3, 0xbd, 0x26, 0x01,
	3, 0xbd, 0x27, 0x01,
	3, 0xbd, 0x2a, 0x00,
	3, 0xbd, 0x28, 0x79,
	3, 0xbd, 0x29, 0x14,
	3, 0xbd, 0x2b, 0x89,
	3, 0xbd, 0x2c, 0x33,
	3, 0xbd, 0x2d, 0x33,
	3, 0xbd, 0x2e, 0x11,
	3, 0xbd, 0x2f, 0x11,
	3, 0xbd, 0x31, 0x22,
	3, 0xbd, 0x32, 0x01,
	3, 0xbd, 0x33, 0x04,
	3, 0xbd, 0x34, 0x11,
	3, 0xbd, 0x35, 0x11,
	3, 0xbd, 0x37, 0x22,
	3, 0xbd, 0x38, 0x01,
	3, 0xbd, 0x39, 0x04,
	3, 0xbd, 0x3a, 0x1e,
	3, 0xbd, 0x3b, 0x1e,
	3, 0xbd, 0x3c, 0x1e,
	3, 0xbd, 0x3d, 0x1e,
	3, 0xbd, 0x40, 0xaa,
	3, 0xbd, 0x42, 0x1e,
	3, 0xbd, 0x43, 0x1e,
	3, 0xbd, 0x44, 0x1e,
	3, 0xbd, 0x45, 0x1e,
	3, 0xbd, 0x48, 0xaa,
	3, 0xba, 0x02, 0x05,
	3, 0xba, 0x03, 0x01,
	3, 0xbc, 0x1e, 0x71,
	3, 0xbc, 0x24, 0x83,
	3, 0xb8, 0x03, 0xa9,
	3, 0xba, 0x15, 0x41,
	3, 0xbb, 0x19, 0x8a,
	3, 0xbb, 0x1a, 0x32,
	3, 0xbb, 0x1b, 0xbc,
	3, 0xbb, 0x1c, 0xc2,
	3, 0xbb, 0x1d, 0x39,
	3, 0xbb, 0x1e, 0x37,
	3, 0xbb, 0x1f, 0xee,
	3, 0xbb, 0x20, 0xdd,
	3, 0xbb, 0x21, 0xcc,
	3, 0xbb, 0x22, 0x36,
	3, 0xbb, 0x23, 0x70,
	3, 0xbb, 0x24, 0x00,
	3, 0xbb, 0x25, 0x8a,
	3, 0xbb, 0x26, 0x32,
	3, 0xbb, 0x27, 0xbc,
	3, 0xbb, 0x28, 0xc2,
	3, 0xbb, 0x29, 0x38,
	3, 0xbb, 0x2a, 0xa7,
	3, 0xbb, 0x2b, 0xee,
	3, 0xbb, 0x2c, 0xdd,
	3, 0xbb, 0x2d, 0xcc,
	3, 0xbb, 0x2e, 0x36,
	3, 0xbb, 0x2f, 0x70,
	3, 0xbb, 0x30, 0x00,
	3, 0xb8, 0x15, 0xa2,
	3, 0xb0, 0x39, 0x00,
	4, 0xc6, 0x00, 0x03, 0x40,
	3, 0xb3, 0x18, 0x00,
	3, 0xba, 0x17, 0x28,
	3, 0xba, 0x23, 0x15,
	3, 0xb0, 0x06, 0x2c,
	3, 0xba, 0x17, 0x28,
	3, 0xba, 0x23, 0x15,
	3, 0xba, 0x16, 0x00,
	4, 0xba, 0x28, 0x02, 0x02,
	3, 0xba, 0x0f, 0x8c,
	3, 0xba, 0x10, 0x0c,
	3, 0xba, 0x11, 0x23,
	5, 0xba, 0x12, 0x9d, 0x9d, 0x9d,
	3, 0xba, 0x25, 0x22,
	4, 0xba, 0x0d, 0x40, 0x02,
	3, 0xba, 0x2f, 0x8c,
	3, 0xc2, 0x04, 0x00,
	3, 0xc2, 0x05, 0xc0,
	11, 0xb9, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	3, 0xba, 0x15, 0x33,
	6, 0xb9, 0x00, 0x5f, 0x5f, 0x61, 0x0a,
	3, 0xbd, 0x08, 0x07,
	3, 0xbd, 0x09, 0x07,
	3, 0xbc, 0x03, 0x00,
	3, 0xbc, 0x04, 0x00,
	3, 0xbc, 0x05, 0x00,
	3, 0xbc, 0x07, 0x10,
	3, 0xbc, 0x08, 0x10,
	3, 0xbc, 0x09, 0x10,
	3, 0xb9, 0x11, 0x00,
	3, 0xb9, 0x12, 0x00,
	3, 0xb9, 0x13, 0x00,
	3, 0xb9, 0x1d, 0x00,
	3, 0xb9, 0x1e, 0x00,
	3, 0xb9, 0x1f, 0x00,
	3, 0xc2, 0x00, 0x07,
	3, 0xc1, 0x0b, 0x1f,
	3, 0xb1, 0x05, 0x2f,
	2, 0x35, 0x00,
	4, 0xb0, 0x01, 0x08, 0x70,
	3, 0xb9, 0x25, 0xa0,
	3, 0xba, 0x2f, 0xcc,
	3, 0xc1, 0x02, 0xb0,
	3, 0xb3, 0x1c, 0xc4,
	3, 0xb3, 0x1d, 0x80,
	4, 0xbd, 0x11, 0x02, 0x22,
	2, 0x36, 0x09,
};

static void cosmo_panel_write(struct mipi_dsi_multi_context *ctx,
			      const u8 *buf, size_t len)
{
	if (buf[0] < 0xb0)
		mipi_dsi_dcs_write_buffer_multi(ctx, buf, len);
	else
		mipi_dsi_generic_write_multi(ctx, buf, len);
}

static int cosmo_panel_on(struct cosmo_panel *ctx)
{
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };
	static const u8 display_off[] = { MIPI_DCS_SET_DISPLAY_OFF };
	static const u8 sleep_in[] = { MIPI_DCS_ENTER_SLEEP_MODE };
	static const u8 sleep_out[] = { MIPI_DCS_EXIT_SLEEP_MODE, 0x00 };
	static const u8 display_on[] = { MIPI_DCS_SET_DISPLAY_ON, 0x00 };
	size_t i = 0;

	/* Stock init_setting[] starts with these two, without a delay. */
	cosmo_panel_write(&dsi_ctx, display_off, sizeof(display_off));
	cosmo_panel_write(&dsi_ctx, sleep_in, sizeof(sleep_in));

	while (i < ARRAY_SIZE(cosmo_ssd2092_init)) {
		u8 len = cosmo_ssd2092_init[i];

		cosmo_panel_write(&dsi_ctx, &cosmo_ssd2092_init[i + 1], len);
		i += len + 1;
	}

	cosmo_panel_write(&dsi_ctx, sleep_out, sizeof(sleep_out));
	mipi_dsi_msleep(&dsi_ctx, 120);
	cosmo_panel_write(&dsi_ctx, display_on, sizeof(display_on));
	mipi_dsi_msleep(&dsi_ctx, 50);

	return dsi_ctx.accum_err;
}

/* Bias off in stock order (negative first), then report what the PMIC says. */
static void cosmo_panel_bias_off(struct cosmo_panel *ctx)
{
	struct device *dev = &ctx->dsi->dev;
	int ret;

	ret = regulator_disable(ctx->vsn);
	if (ret)
		dev_err(dev, "vsn disable failed: %d\n", ret);
	ret = regulator_disable(ctx->vsp);
	if (ret)
		dev_err(dev, "vsp disable failed: %d\n", ret);

	/* is_enabled reads the MT6370 DB_CTRL2 enable bits. */
	if (regulator_is_enabled(ctx->vsp) > 0 ||
	    regulator_is_enabled(ctx->vsn) > 0)
		dev_warn(dev, "panel bias still on after power-off\n");
	else
		dev_info(dev, "panel off, bias off\n");
}

static int cosmo_panel_prepare(struct drm_panel *panel)
{
	struct cosmo_panel *ctx = to_cosmo_panel(panel);
	struct device *dev = &ctx->dsi->dev;
	int ret;

	/* Stock lcm_resume_power: reset low, then bias on. */
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);

	ret = regulator_enable(ctx->vsp);
	if (ret) {
		dev_err(dev, "vsp enable failed: %d\n", ret);
		return ret;
	}
	ret = regulator_enable(ctx->vsn);
	if (ret) {
		dev_err(dev, "vsn enable failed: %d\n", ret);
		regulator_disable(ctx->vsp);
		return ret;
	}

	/* Stock lcm_poweron. */
	msleep(20);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	msleep(10);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	msleep(10);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	msleep(20);

	ret = cosmo_panel_on(ctx);
	if (ret) {
		dev_err(dev, "init sequence failed: %d\n", ret);
		/* As stock leaves a panel that is off: in reset, bias off. */
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);
		cosmo_panel_bias_off(ctx);
		return ret;
	}

	dev_info(dev, "panel on\n");
	/* The reset restarted the touch half of the chip: boot it again. */
	blocking_notifier_call_chain(&cosmo_ssd2092_panel_notifier, 1, NULL);
	return 0;
}

static int cosmo_panel_unprepare(struct drm_panel *panel)
{
	struct cosmo_panel *ctx = to_cosmo_panel(panel);
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };
	static const u8 display_off[] = { MIPI_DCS_SET_DISPLAY_OFF };
	static const u8 sleep_in[] = { MIPI_DCS_ENTER_SLEEP_MODE };

	/* The touch half goes into reset with the panel: stop it first. */
	blocking_notifier_call_chain(&cosmo_ssd2092_panel_notifier, 0, NULL);

	/* Stock lcm_suspend: table, then 10 ms. Errors do not stop power-off. */
	cosmo_panel_write(&dsi_ctx, display_off, sizeof(display_off));
	if (dsi_ctx.accum_err)
		dev_err(&ctx->dsi->dev, "display-off failed: %d\n", dsi_ctx.accum_err);
	msleep(50);
	dsi_ctx.accum_err = 0;
	cosmo_panel_write(&dsi_ctx, sleep_in, sizeof(sleep_in));
	if (dsi_ctx.accum_err)
		dev_err(&ctx->dsi->dev, "sleep-in failed: %d\n", dsi_ctx.accum_err);
	msleep(120);
	msleep(10);

	/* Stock lcm_suspend ends with reset low, then lcm_suspend_power. */
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	cosmo_panel_bias_off(ctx);

	return 0;
}

static const struct drm_display_mode cosmo_panel_mode = {
	/* Stock timings: hfp 26, hsa 4, hbp 20; vfp 76, vsa 1, vbp 43. */
	.clock = 1130 * 2280 * 60 / 1000,
	.hdisplay = 1080,
	.hsync_start = 1080 + 26,
	.hsync_end = 1080 + 26 + 4,
	.htotal = 1080 + 26 + 4 + 20,
	.vdisplay = 2160,
	.vsync_start = 2160 + 76,
	.vsync_end = 2160 + 76 + 1,
	.vtotal = 2160 + 76 + 1 + 43,
	.width_mm = 68,
	.height_mm = 136,
	.type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED,
};

static int cosmo_panel_get_modes(struct drm_panel *panel,
				 struct drm_connector *connector)
{
	return drm_connector_helper_get_modes_fixed(connector, &cosmo_panel_mode);
}

static enum drm_panel_orientation cosmo_panel_get_orientation(struct drm_panel *panel)
{
	return to_cosmo_panel(panel)->orientation;
}

static const struct drm_panel_funcs cosmo_panel_funcs = {
	.prepare = cosmo_panel_prepare,
	.unprepare = cosmo_panel_unprepare,
	.get_modes = cosmo_panel_get_modes,
	.get_orientation = cosmo_panel_get_orientation,
};

static bool unsupported_poweroff = true;
module_param(unsupported_poweroff, bool, 0444);
MODULE_PARM_DESC(unsupported_poweroff,
		 "Power off when LK reports a panel other than the SSD2092 (default: on)");

/* 0: LK reports the SSD2092 or says nothing; -ENODEV: another panel. */
static int cosmo_panel_check_lk(struct device *dev)
{
	struct device_node *np;
	const char *blob;
	int len = 0;

	np = of_find_node_by_path("/chosen");
	blob = np ? of_get_property(np, "atag,videolfb", &len) : NULL;
	of_node_put(np);

	if (!blob || len <= 0) {
		dev_warn(dev, "LK panel name not found (atag,videolfb); not checked\n");
		return 0;
	}
	if (strnstr(blob, "ssd2092", len) && !strnstr(blob, "nt36672", len))
		return 0;

	dev_emerg(dev, "LK reports %s, not the SSD2092: this DTB is for the SSD2092 panel; not driving it\n",
		  strnstr(blob, "nt36672", len) ? "an NT36672 panel" : "an unknown panel");
	if (unsupported_poweroff) {
		dev_emerg(dev, "powering off (wrong panel for this DTB)\n");
		orderly_poweroff(true);
	}
	return -ENODEV;
}

static int cosmo_panel_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct cosmo_panel *ctx;
	int ret;

	/* Before anything touches the panel, its supplies or its reset. */
	ret = cosmo_panel_check_lk(dev);
	if (ret)
		return ret;

	ctx = devm_drm_panel_alloc(dev, struct cosmo_panel, panel,
				   &cosmo_panel_funcs, DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(ctx))
		return PTR_ERR(ctx);

	ctx->vsp = devm_regulator_get(dev, "vsp");
	if (IS_ERR(ctx->vsp))
		return dev_err_probe(dev, PTR_ERR(ctx->vsp), "no vsp supply\n");
	ctx->vsn = devm_regulator_get(dev, "vsn");
	if (IS_ERR(ctx->vsn))
		return dev_err_probe(dev, PTR_ERR(ctx->vsn), "no vsn supply\n");

	/*
	 * Logical 0 = reset released = pad high, the state LK leaves, so the
	 * bootloader picture stays until the first prepare.
	 */
	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->reset_gpio),
				     "no reset gpio\n");

	ret = of_drm_get_panel_orientation(dev->of_node, &ctx->orientation);
	if (ret)
		return dev_err_probe(dev, ret, "bad rotation property\n");

	ctx->dsi = dsi;
	mipi_dsi_set_drvdata(dsi, ctx);

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	/* Stock: SYNC_PULSE_VDO_MODE, noncont_clock. */
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_SYNC_PULSE |
			  MIPI_DSI_MODE_LPM | MIPI_DSI_CLOCK_NON_CONTINUOUS;

	ret = drm_panel_of_backlight(&ctx->panel);
	if (ret)
		return dev_err_probe(dev, ret, "no backlight\n");

	/*
	 * LK leaves the backlight on. Turn it off before the DSI host and
	 * the panel are reset for the takeover: a lit panel with no video
	 * shows white. drm_panel_enable() turns it back on once the new
	 * picture runs, so the takeover is a short black blank.
	 */
	backlight_disable(ctx->panel.backlight);

	ctx->panel.prepare_prev_first = true;
	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		dev_err(dev, "DSI attach failed: %d\n", ret);
		drm_panel_remove(&ctx->panel);
		return ret;
	}

	return 0;
}

static void cosmo_panel_remove(struct mipi_dsi_device *dsi)
{
	struct cosmo_panel *ctx = mipi_dsi_get_drvdata(dsi);

	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id cosmo_panel_of_match[] = {
	{ .compatible = "planet,cosmo-ssd2092" },
	{ }
};
MODULE_DEVICE_TABLE(of, cosmo_panel_of_match);

static struct mipi_dsi_driver cosmo_panel_driver = {
	.probe = cosmo_panel_probe,
	.remove = cosmo_panel_remove,
	.driver = {
		.name = "panel-cosmo-ssd2092",
		.of_match_table = cosmo_panel_of_match,
	},
};
module_mipi_dsi_driver(cosmo_panel_driver);

MODULE_DESCRIPTION("Cosmo Communicator SSD2092 DSI panel");
MODULE_LICENSE("GPL");
