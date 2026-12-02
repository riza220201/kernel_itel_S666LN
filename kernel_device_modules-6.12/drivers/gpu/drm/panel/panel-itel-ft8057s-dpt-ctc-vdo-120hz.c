// SPDX-License-Identifier: GPL-2.0
/*
 * itel RS4 (S666LN) panel: FocalTech FT8057S, DPT/CTC, 720x1612 video mode, 60/90/120 Hz (VFP).
 *
 * Structure: MediaTek's panel-truly-ft8756-vdo.c (6.12, GPL-2.0) - same vendor DCS style.
 * Data: recovered from the stock itel 5.10 module ft8057s_hdp_dsi_vdo_dpt_ctc_120hz_s666ln.ko
 * (sha256 c194f77d...) - modes from its drm_display_mode objects, mtk_panel_params from its three
 * identical ext_params objects (60,904 B each), the init/unprepare/backlight sequences from its code
 * (tools/dt612/panel-seq-extract.py), the DSI link from lcm_probe (4 lanes, RGB888, VIDEO|BURST).
 * The bias IC (i2c_lcd_bias, i2c-5 0x3e) is written through panel-aw37501-i2c (same reg/value writes).
 */

#include <drm/drm_modes.h>
#include <linux/delay.h>
#include <drm/drm_device.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_panel.h>
#include <drm/drm_connector.h>
#include <linux/backlight.h>
#include <linux/gpio/consumer.h>
#include <video/mipi_display.h>
#include <linux/module.h>
#include <linux/of_platform.h>
#include <linux/of_graph.h>
#include <linux/platform_device.h>

#define CONFIG_MTK_PANEL_EXT
#include "../mediatek/mediatek_v2/mtk_drm_graphics_base.h"
#include "../mediatek/mediatek_v2/mtk_panel_ext.h"

/* panel-aw37501-i2c.c: i2c client of "mediatek,I2C_LCD_BIAS" (of_compat_cmp is case-insensitive) */
extern int aw37501_write_bytes(unsigned char addr, unsigned char value);

struct lcm {
	struct device *dev;
	struct drm_panel panel;
	struct backlight_device *backlight;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *bias_pos, *bias_neg;

	bool prepared;
	bool enabled;

	int error;
};

#define lcm_dcs_write_seq_static(ctx, seq...)                                  \
	({                                                                     \
		static const u8 d[] = {seq};                                   \
		lcm_dcs_write(ctx, d, ARRAY_SIZE(d));                          \
	})

static inline struct lcm *panel_to_lcm(struct drm_panel *panel)
{
	return container_of(panel, struct lcm, panel);
}

static void lcm_dcs_write(struct lcm *ctx, const void *data, size_t len)
{
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	ssize_t ret;
	char *addr;

	if (ctx->error < 0)
		return;

	addr = (char *)data;
	if ((int)*addr < 0xB0)
		ret = mipi_dsi_dcs_write_buffer(dsi, data, len);
	else
		ret = mipi_dsi_generic_write(dsi, data, len);
	if (ret < 0) {
		dev_err(ctx->dev, "error %zd writing seq: %ph\n", ret, data);
		ctx->error = ret;
	}
}

static int lcm_gpio_set(struct lcm *ctx, const char *name, unsigned int idx, int value)
{
	struct gpio_desc *g = devm_gpiod_get_index(ctx->dev, name, idx, GPIOD_OUT_HIGH);

	if (IS_ERR(g)) {
		dev_err(ctx->dev, "cannot get %s-gpios %u: %ld\n", name, idx, PTR_ERR(g));
		return PTR_ERR(g);
	}
	gpiod_set_value(g, value);
	devm_gpiod_put(ctx->dev, g);
	return 0;
}

/*
 * Last backlight level sent (stock: bl_51_dbv). The init sequence ends with 51 00 00; the stock init then re-sends the
 * saved level when one exists. Without it the panel comes back from a power cycle dark (measured live: image
 * there, brightness 0, until the next backlight write).
 */
static unsigned int rs4_last_level;
static bool rs4_bias_off;

static bool rs4_gesture_enabled(void)
{
	struct device_node *np = of_find_compatible_node(NULL, NULL, "focaltech,fts");
	bool en = np && np->data;

	of_node_put(np);
	return en;
}

static void lcm_panel_init(struct lcm *ctx)
{
	/* stock: reset 1, 5 ms, 0, 3 ms, 1, 10 ms, then 2 ms before the first command */
	lcm_gpio_set(ctx, "reset", 0, 1);
	usleep_range(5000, 5100);
	lcm_gpio_set(ctx, "reset", 0, 0);
	usleep_range(3000, 3100);
	lcm_gpio_set(ctx, "reset", 0, 1);
	usleep_range(10000, 10100);
	usleep_range(2000, 2100);

	lcm_dcs_write_seq_static(ctx, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0xFF, 0x80, 0x57, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
	lcm_dcs_write_seq_static(ctx, 0xFF, 0x80, 0x57);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x2A, 0x00, 0x00, 0x02, 0xCF);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x2B, 0x00, 0x00, 0x06, 0x4B);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA3);
	lcm_dcs_write_seq_static(ctx, 0xB3, 0x06, 0x4C, 0x00, 0x18);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x93);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x75);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x97);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x75);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x9A);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x41);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x9C);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x41);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB6);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x61, 0x61);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB8);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x37, 0x37);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0xD8, 0x33, 0x33);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x82);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x55);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x83);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x07);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x96);
	lcm_dcs_write_seq_static(ctx, 0xF5, 0x0D);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x86);
	lcm_dcs_write_seq_static(ctx, 0xF5, 0x0D);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x94);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x25);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x9B);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x51);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA3);
	lcm_dcs_write_seq_static(ctx, 0xA5, 0x04);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x99);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x56);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x86);
	lcm_dcs_write_seq_static(ctx, 0xB7, 0x80);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA5);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x1D);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x00, 0xD2, 0x00, 0x2E, 0x00, 0x1C);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x90);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x00, 0x7F, 0x00, 0x2E, 0x00, 0x1C);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA0);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x00, 0xD2, 0x00, 0x2E, 0x00, 0x1C);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x01, 0x0F, 0x00, 0x2E, 0x1C);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xC1);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x01, 0x33, 0x01, 0x0A, 0x00, 0xCD, 0x01, 0x8F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x70);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x00, 0x7F, 0x00, 0x2E, 0x00, 0x1C);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA3);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0x00, 0x33, 0x00, 0x3C, 0x00, 0x02);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB7);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0x00, 0x33);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x73);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x09, 0x09);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x01, 0x81, 0x09, 0x09, 0x00, 0x78, 0x00, 0x96, 0x00, 0x78, 0x00, 0x96, 0x00, 0x78, 0x00, 0x96);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x90);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x00, 0xA5, 0x16, 0x8F, 0x00, 0xA5, 0x80, 0x09, 0x09, 0x00, 0x07, 0xD0, 0x16, 0x16, 0x17);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA0);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x20, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x87, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xD1);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xE1);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x08, 0x03, 0xC3, 0x03, 0xC3, 0x02, 0xB0, 0x00, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xF1);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x14, 0x14, 0x1E, 0x01, 0x52, 0x01, 0x52, 0x01, 0x53);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x00, 0x00, 0x6D, 0x71);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB5);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x03, 0x03, 0x5B, 0x5F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xC0);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x06, 0x06, 0x47, 0x4B);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xC5);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x06, 0x06, 0x4B, 0x4F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x60);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x00, 0x00, 0x6D, 0x71, 0x03, 0x03, 0x5B, 0x5F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x70);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x00, 0x00, 0x65, 0x69, 0x03, 0x03, 0x53, 0x57);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xAA);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x80, 0x80, 0x1C, 0x18);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xD1);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0x03, 0xAA, 0x05, 0x22, 0x09, 0x59, 0x05, 0x87, 0x08, 0x23, 0x0F, 0xAC);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xE1);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0x05, 0x22);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xE2);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x06, 0xDE, 0x06, 0xDD, 0x06, 0xDD, 0x06, 0xDD, 0x06, 0xDD, 0x06, 0xDD);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x90);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xF5);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xF6);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x78);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xF1);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x78);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xF7);
	lcm_dcs_write_seq_static(ctx, 0xCF, 0x11);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x1F, 0x78, 0x78);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xD1);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x00, 0x0A, 0x01, 0x01, 0x01, 0x50, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xE8);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x01, 0x50, 0x01, 0x50);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
	lcm_dcs_write_seq_static(ctx, 0xCC, 0x26, 0x1C, 0x26, 0x26, 0x26, 0x1D, 0x01, 0x00, 0x00, 0x07, 0x09, 0x0B, 0x0D, 0x0F, 0x11, 0x03);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x90);
	lcm_dcs_write_seq_static(ctx, 0xCC, 0x05, 0x23, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
	lcm_dcs_write_seq_static(ctx, 0xCD, 0x26, 0x1C, 0x26, 0x26, 0x26, 0x1D, 0x01, 0x00, 0x00, 0x06, 0x08, 0x0A, 0x0C, 0x0E, 0x10, 0x02);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x90);
	lcm_dcs_write_seq_static(ctx, 0xCD, 0x04, 0x22, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA0);
	lcm_dcs_write_seq_static(ctx, 0xCC, 0x26, 0x26, 0x1C, 0x26, 0x26, 0x1D, 0x01, 0x00, 0x00, 0x08, 0x06, 0x10, 0x0E, 0x0C, 0x0A, 0x04);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0xCC, 0x02, 0x22, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA0);
	lcm_dcs_write_seq_static(ctx, 0xCD, 0x26, 0x26, 0x1C, 0x26, 0x26, 0x1D, 0x01, 0x00, 0x00, 0x09, 0x07, 0x11, 0x0F, 0x0D, 0x0B, 0x05);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0xCD, 0x03, 0x23, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1, 0xC1);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xED);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0xC1);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x90);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xEE);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x90);
	lcm_dcs_write_seq_static(ctx, 0xC3, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA0);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x55, 0x55, 0x55, 0x55);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xC0);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x55, 0x55, 0x55, 0x55);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xD2);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x83, 0x00, 0x83, 0x83, 0x00, 0x83, 0x83, 0x00, 0x83, 0x83, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xE0);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x83, 0x83, 0x00, 0x83, 0x83, 0x00, 0x83, 0x83, 0x00, 0x83, 0x83, 0x00, 0x83);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xFA);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x83, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xEF);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x68);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x90, 0x05, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x6C);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x8F, 0x05, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x70);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x8E, 0x05, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x74);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x8D, 0x05, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xEA);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x12, 0x00, 0x11, 0x07, 0x20, 0x8C, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x8C);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x8A, 0x04, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x91);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x89, 0x05, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x96);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x88, 0x06, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x9B);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x87, 0x07, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA0);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x86, 0x00, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA5);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x85, 0x00, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xAA);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x84, 0x00, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xAF);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x83, 0x00, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB4);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x82, 0x01, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB9);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x81, 0x02, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xBE);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x80, 0x03, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xC3);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0x01, 0x04, 0x15, 0x9A, 0x9F);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xDC);
	lcm_dcs_write_seq_static(ctx, 0xC2, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xE8);
	lcm_dcs_write_seq_static(ctx, 0xC3, 0x00, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xEC);
	lcm_dcs_write_seq_static(ctx, 0xC3, 0x00, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xF9);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x20);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xFE);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x08);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xF8);
	lcm_dcs_write_seq_static(ctx, 0xCD, 0x8C, 0x55, 0x8B);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xFC);
	lcm_dcs_write_seq_static(ctx, 0xCB, 0x08, 0x40);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xFB);
	lcm_dcs_write_seq_static(ctx, 0xC3, 0x93, 0x08, 0x93, 0x08);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x98);
	lcm_dcs_write_seq_static(ctx, 0xC4, 0x08);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x90);
	lcm_dcs_write_seq_static(ctx, 0xE9, 0x10, 0xFF, 0xFF, 0xFF, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x85);
	lcm_dcs_write_seq_static(ctx, 0xC4, 0x80);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x86);
	lcm_dcs_write_seq_static(ctx, 0xA4, 0xB6);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x95);
	lcm_dcs_write_seq_static(ctx, 0xC4, 0x80);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x81);
	lcm_dcs_write_seq_static(ctx, 0xA4, 0x73);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xCA);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x90, 0x11);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB7);
	lcm_dcs_write_seq_static(ctx, 0xF5, 0x1D);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x90);
	lcm_dcs_write_seq_static(ctx, 0xC3, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB1);
	lcm_dcs_write_seq_static(ctx, 0xF5, 0x11);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB3);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB2);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x0D);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB5);
	lcm_dcs_write_seq_static(ctx, 0xC5, 0x02);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xC2);
	lcm_dcs_write_seq_static(ctx, 0xF5, 0x42);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xD0);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xE0);
	lcm_dcs_write_seq_static(ctx, 0xCE, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA1);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0xCC);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xA6);
	lcm_dcs_write_seq_static(ctx, 0xC1, 0x10);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x71);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x71, 0x01, 0x5F, 0x00, 0x22);
	lcm_dcs_write_seq_static(ctx, 0x00, 0xB0);
	lcm_dcs_write_seq_static(ctx, 0xCA, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x07);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0xFF, 0x00, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x80);
	lcm_dcs_write_seq_static(ctx, 0xFF, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x51, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x53, 0x2C);
	lcm_dcs_write_seq_static(ctx, 0x55, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x11);
	usleep_range(1000, 1100);
	lcm_dcs_write_seq_static(ctx, 0x29);
	lcm_dcs_write_seq_static(ctx, 0x35, 0x00);
	msleep(20);
	if (rs4_last_level) {
		u8 bl[] = {0x51, (rs4_last_level >> 4) & 0xFF, rs4_last_level & 0x0F};

		lcm_dcs_write(ctx, bl, ARRAY_SIZE(bl));
	}
}

static int lcm_disable(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);

	if (!ctx->enabled)
		return 0;

	if (ctx->backlight) {
		ctx->backlight->props.power = FB_BLANK_POWERDOWN;
		backlight_update_status(ctx->backlight);
	}

	ctx->enabled = false;
	return 0;
}

static int lcm_unprepare(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);

	if (!ctx->prepared)
		return 0;

	/* stock: 28, 1 ms, 10, 20 ms, FocalTech deep standby, 3 ms; then (no touch gesture) bias off */
	lcm_dcs_write_seq_static(ctx, 0x28);
	usleep_range(1000, 1100);
	lcm_dcs_write_seq_static(ctx, 0x10);
	msleep(20);
	lcm_dcs_write_seq_static(ctx, 0x00, 0x00);
	lcm_dcs_write_seq_static(ctx, 0xF7, 0x5A, 0xA5, 0x95, 0x27);
	usleep_range(3000, 3100);

	if (!rs4_gesture_enabled()) {
		usleep_range(5000, 5100);
		lcm_gpio_set(ctx, "bias", 1, 0);
		usleep_range(5000, 5100);
		lcm_gpio_set(ctx, "bias", 0, 0);
		rs4_bias_off = true;
	} else {
		pr_info("%s: gesture enabled, keeping panel bias on\n", __func__);
	}

	ctx->error = 0;
	ctx->prepared = false;
	return 0;
}

static int lcm_prepare(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);
	int ret;

	pr_info("%s\n", __func__);
	if (ctx->prepared)
		return 0;

	if (rs4_bias_off) {
		/* stock: reset 0, 5 ms, bias+ on, 5 ms, bias- on, 3 ms, bias IC 0x00=0x14, 1 ms, 0x01=0x14, 10 ms */
		lcm_gpio_set(ctx, "reset", 0, 0);
		usleep_range(5000, 5100);
		ret = lcm_gpio_set(ctx, "bias", 0, 1);
		if (ret)
			return ret;
		usleep_range(5000, 5100);
		ret = lcm_gpio_set(ctx, "bias", 1, 1);
		if (ret)
			return ret;
		usleep_range(3000, 3100);
		aw37501_write_bytes(0x00, 0x14);
		usleep_range(1000, 1100);
		aw37501_write_bytes(0x01, 0x14);
		usleep_range(10000, 10100);
		rs4_bias_off = false;
	}

	lcm_panel_init(ctx);

	ret = ctx->error;
	if (ret < 0)
		lcm_unprepare(panel);

	ctx->prepared = true;
	mtk_panel_tch_rst(panel);
	return ret;
}

static int lcm_enable(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);

	if (ctx->enabled)
		return 0;

	if (ctx->backlight) {
		ctx->backlight->props.power = FB_BLANK_UNBLANK;
		backlight_update_status(ctx->backlight);
	}

	ctx->enabled = true;
	return 0;
}

/* stock drm_display_mode objects (performance_mode_60hz / _90hz / _120Hz): only VFP changes */
#define HAC	720
#define HFP	68
#define HSA	4
#define HBP	16
#define VAC	1612
#define VSA	6
#define VBP	28
#define RS4_MODE(_clk, _vfp) {						\
	.clock = (_clk),						\
	.hdisplay = HAC,						\
	.hsync_start = HAC + HFP,					\
	.hsync_end = HAC + HFP + HSA,					\
	.htotal = HAC + HFP + HSA + HBP,				\
	.vdisplay = VAC,						\
	.vsync_start = VAC + (_vfp),					\
	.vsync_end = VAC + (_vfp) + VSA,				\
	.vtotal = VAC + (_vfp) + VSA + VBP,				\
}

static const struct drm_display_mode rs4_modes[] = {
	RS4_MODE(193726, 352),		/* 120 Hz: 808 x 1998 */
	RS4_MODE(193435, 1014),		/* 90 Hz:  808 x 2660 */
	RS4_MODE(193483, 2345),		/* 60 Hz:  808 x 3991 */
};

static int panel_ext_reset(struct drm_panel *panel, int on)
{
	return lcm_gpio_set(panel_to_lcm(panel), "reset", 0, on);
}

static int panel_ata_check(struct drm_panel *panel)
{
	return 1;
}

static int lcm_setbacklight_cmdq(void *dsi, dcs_write_gce cb, void *handle,
				 unsigned int level)
{
	/* stock: 12-bit level as 51 <level >> 4> <level & 0xf>; the first call re-sends the PWM setup */
	static bool pwm_init_sent;
	static const u8 c0[] = {0x00, 0x00}, c1[] = {0xFF, 0x80, 0x57, 0x01};
	static const u8 c2[] = {0x00, 0x80}, c3[] = {0xFF, 0x80, 0x57};
	static const u8 c4[] = {0x00, 0xB0}, c5[] = {0xCA, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x07};
	static const u8 c6[] = {0x53, 0x2C};
	u8 bl_tb[] = {0x51, 0x00, 0x00};

	if (!cb)
		return -1;

	rs4_last_level = level;
	bl_tb[1] = (level >> 4) & 0xFF;
	bl_tb[2] = level & 0x0F;

	if (!pwm_init_sent) {
		pwm_init_sent = true;
		cb(dsi, handle, (u8 *)c0, ARRAY_SIZE(c0));
		cb(dsi, handle, (u8 *)c1, ARRAY_SIZE(c1));
		cb(dsi, handle, (u8 *)c2, ARRAY_SIZE(c2));
		cb(dsi, handle, (u8 *)c3, ARRAY_SIZE(c3));
		cb(dsi, handle, (u8 *)c4, ARRAY_SIZE(c4));
		cb(dsi, handle, (u8 *)c5, ARRAY_SIZE(c5));
		cb(dsi, handle, (u8 *)c6, ARRAY_SIZE(c6));
	}
	cb(dsi, handle, bl_tb, ARRAY_SIZE(bl_tb));
	return 0;
}

/*
 * MediaTek's v1 DRM in this tree is built with CUSTOMER_USE_SIMPLE_API (v1/mtk_debug.h): DSI_SET_BL calls
 * funcs->set_lcm_backlight_cmdq(panel, handle, level) instead of set_backlight_cmdq, and a panel sends into that
 * cmdq packet with set_lcm_wrapper() (mtk_crtc->set_lcm_scn = SET_LCM_BL routes it to SET_LCM_CMDQ). Measured live:
 * DSI_SET_BL (io_cmd 40) reached the DSI and the classic hook was never called. Same commands as the stock 5.10
 * set_backlight_cmdq, as DCS packets (05 / 15 / 39 by length, as its dcs_write_gce sent them).
 */
struct cmdq_pkt;
extern int set_lcm_wrapper(struct cmdq_pkt *handle, struct mtk_ddic_dsi_msg *cmd_msg, int blocking);

static void rs4_msg_add(struct mtk_ddic_dsi_msg *msg, const u8 *buf, size_t len)
{
	unsigned int i = msg->tx_cmd_num;

	if (i >= MAX_TX_CMD_NUM)
		return;
	msg->type[i] = len == 1 ? 0x05 : (len == 2 ? 0x15 : 0x39);
	msg->tx_buf[i] = buf;
	msg->tx_len[i] = len;
	msg->tx_cmd_num++;
}

static int lcm_set_lcm_backlight_cmdq(struct drm_panel *panel, void *handle, unsigned int level)
{
	static bool pwm_init_sent;
	static const u8 c0[] = {0x00, 0x00}, c1[] = {0xFF, 0x80, 0x57, 0x01};
	static const u8 c2[] = {0x00, 0x80}, c3[] = {0xFF, 0x80, 0x57};
	static const u8 c4[] = {0x00, 0xB0}, c5[] = {0xCA, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x07};
	static const u8 c6[] = {0x53, 0x2C};
	static u8 bl_tb[] = {0x51, 0x00, 0x00};
	struct mtk_ddic_dsi_msg msg;

	memset(&msg, 0, sizeof(msg));
	rs4_last_level = level;
	bl_tb[1] = (level >> 4) & 0xFF;
	bl_tb[2] = level & 0x0F;
	if (!pwm_init_sent) {
		pwm_init_sent = true;
		rs4_msg_add(&msg, c0, sizeof(c0));
		rs4_msg_add(&msg, c1, sizeof(c1));
		rs4_msg_add(&msg, c2, sizeof(c2));
		rs4_msg_add(&msg, c3, sizeof(c3));
		rs4_msg_add(&msg, c4, sizeof(c4));
		rs4_msg_add(&msg, c5, sizeof(c5));
		rs4_msg_add(&msg, c6, sizeof(c6));
	}
	rs4_msg_add(&msg, bl_tb, sizeof(bl_tb));
	return set_lcm_wrapper((struct cmdq_pkt *)handle, &msg, 0);
}

/* stock ext_params_mode_60Hz (and its two identical siblings): every non-zero field */
static struct mtk_panel_params ext_params = {
	.pll_clk = 655,
	.data_rate = 1310,
	.dyn = {
		.switch_en = 1,
		.pll_clk = 646,
		.data_rate = 1292,
		.hfp = 56,
	},
	.cust_esd_check = 1,
	.esd_check_enable = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x0A,
		.count = 1,
		.para_list[0] = 0x9C,
	},
	.lcm_color_mode = MTK_DRM_COLOR_MODE_DISPLAY_P3,
	.physical_width_um = 67930,
	.physical_height_um = 152092,
};

static struct drm_display_mode *get_mode_by_id(struct drm_connector *connector, unsigned int mode)
{
	struct drm_display_mode *m;
	unsigned int i = 0;

	list_for_each_entry(m, &connector->modes, head) {
		if (i == mode)
			return m;
		i++;
	}
	return NULL;
}

static int mtk_panel_ext_param_set(struct drm_panel *panel, struct drm_connector *connector,
				   unsigned int mode)
{
	struct mtk_panel_ext *ext = find_panel_ext(panel);

	if (!get_mode_by_id(connector, mode))
		return -EINVAL;
	ext->params = &ext_params;	/* all three stock modes share one parameter set */
	return 0;
}

static int mtk_panel_ext_param_get(struct drm_panel *panel, struct drm_connector *connector,
				   struct mtk_panel_params **ext_param, unsigned int mode)
{
	if (!get_mode_by_id(connector, mode))
		return -EINVAL;
	*ext_param = &ext_params;
	return 0;
}

#if IS_ENABLED(CONFIG_USDM_PANEL_BIG_LOCK)
/*
 * This MediaTek tree is Samsung's (SM-A175F): with USDM_PANEL_BIG_LOCK=y, mtk_drm_setbacklight() and the mode-switch
 * path call ext funcs->set_panel_lock()/set_panel_lock_pid() WITHOUT a NULL check (v1/mtk_drm_crtc.c 3155, 21977),
 * assuming a Samsung USDM panel. Without them the first backlight change is a NULL indirect call (kCFI load at
 * 0xfffffffffffffffc, measured live). There is no USDM framework here to lock against: no-ops.
 */
static int rs4_set_panel_lock(struct drm_panel *panel, int lock)
{
	return 0;
}

static int rs4_set_panel_lock_pid(struct drm_panel *panel, int pid)
{
	return 0;
}
#endif

static struct mtk_panel_funcs ext_funcs = {
#if IS_ENABLED(CONFIG_USDM_PANEL_BIG_LOCK)
	.set_panel_lock = rs4_set_panel_lock,
	.set_panel_lock_pid = rs4_set_panel_lock_pid,
#endif
	.reset = panel_ext_reset,
	.set_backlight_cmdq = lcm_setbacklight_cmdq,
	.set_lcm_backlight_cmdq = lcm_set_lcm_backlight_cmdq,
	.ata_check = panel_ata_check,
	.ext_param_set = mtk_panel_ext_param_set,
	.ext_param_get = mtk_panel_ext_param_get,
};

static int lcm_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct drm_display_mode *mode;
	int i;

	for (i = 0; i < ARRAY_SIZE(rs4_modes); i++) {
		mode = drm_mode_duplicate(connector->dev, &rs4_modes[i]);
		if (!mode) {
			dev_info(connector->dev->dev, "failed to add mode %d\n", i);
			return -ENOMEM;
		}
		drm_mode_set_name(mode);
		mode->type = DRM_MODE_TYPE_DRIVER | (i == 0 ? DRM_MODE_TYPE_PREFERRED : 0);
		drm_mode_probed_add(connector, mode);
	}

	connector->display_info.width_mm = 68;
	connector->display_info.height_mm = 152;
	return ARRAY_SIZE(rs4_modes);
}

static const struct drm_panel_funcs lcm_drm_funcs = {
	.disable = lcm_disable,
	.unprepare = lcm_unprepare,
	.prepare = lcm_prepare,
	.enable = lcm_enable,
	.get_modes = lcm_get_modes,
};

static int lcm_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct lcm *ctx;
	struct device_node *backlight;
	struct device_node *dsi_node, *remote_node = NULL, *endpoint = NULL;
	int ret;

	pr_info("%s+\n", __func__);

	dsi_node = of_get_parent(dev->of_node);
	if (dsi_node) {
		endpoint = of_graph_get_next_endpoint(dsi_node, NULL);
		if (endpoint) {
			remote_node = of_graph_get_remote_port_parent(endpoint);
			if (!remote_node) {
				pr_info("No panel connected, skip probe lcm\n");
				return -ENODEV;
			}
			pr_info("device node name:%s\n", remote_node->name);
		}
	}
	if (remote_node != dev->of_node) {
		pr_info("%s+ skip probe due to not current lcm\n", __func__);
		return -ENODEV;
	}

	ctx = devm_kzalloc(dev, sizeof(struct lcm), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	mipi_dsi_set_drvdata(dsi, ctx);
	ctx->dev = dev;
	/*
	 * stock lcm_probe: lanes 4, format 0 (RGB888), mode_flags 3 (VIDEO|BURST). + MIPI_DSI_MODE_LPM: on 6.12's v1 DSI the
	 * panel is prepared right after mtk_preconfig_dsi_enable with the HS clock not yet running ("mtk_set_dpc_dsi_clk
	 * set 0"); HS command writes never completed (mtk_dsi_poll_for_idle timeout, -ETIME on the 2nd write, measured
	 * live). LP commands need no HS clock - MediaTek's own 6.12 samples all set LPM.
	 */
	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST | MIPI_DSI_MODE_LPM;

	backlight = of_parse_phandle(dev->of_node, "backlight", 0);
	if (backlight) {
		ctx->backlight = of_find_backlight_by_node(backlight);
		of_node_put(backlight);
		if (!ctx->backlight)
			return -EPROBE_DEFER;
	}

	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio)) {
		dev_err(dev, "%s: cannot get reset-gpios %ld\n", __func__, PTR_ERR(ctx->reset_gpio));
		return PTR_ERR(ctx->reset_gpio);
	}
	devm_gpiod_put(dev, ctx->reset_gpio);

	/* LK left the panel on for the boot logo (stock lcm_probe sets both, as MediaTek's samples) */
	ctx->prepared = true;
	ctx->enabled = true;

	drm_panel_init(&ctx->panel, dev, &lcm_drm_funcs, DRM_MODE_CONNECTOR_DSI);
	ctx->panel.dev = dev;
	ctx->panel.funcs = &lcm_drm_funcs;
	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0)
		drm_panel_remove(&ctx->panel);

#if IS_ENABLED(CONFIG_DRM_PANEL_MCD_COMMON)
	ext_params.drm_panel = &ctx->panel;	/* Samsung's hooks pass panel_params->drm_panel */
#endif
	mtk_panel_tch_handle_reg(&ctx->panel);
	ret = mtk_panel_ext_create(dev, &ext_params, &ext_funcs, &ctx->panel);
	if (ret < 0)
		return ret;

	pr_info("%s-\n", __func__);
	return ret;
}

static void lcm_remove(struct mipi_dsi_device *dsi)
{
	struct lcm *ctx = mipi_dsi_get_drvdata(dsi);
	struct mtk_panel_ctx *ext_ctx = find_panel_ctx(&ctx->panel);

	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);
	mtk_panel_detach(ext_ctx);
	mtk_panel_remove(ext_ctx);
}

static const struct of_device_id lcm_of_match[] = {
	{ .compatible = "ft8057s,hdp,dsi,vdo,dpt,ctc,120hz,s666ln", },
	{ }
};
MODULE_DEVICE_TABLE(of, lcm_of_match);

static struct mipi_dsi_driver lcm_driver = {
	.probe = lcm_probe,
	.remove = lcm_remove,
	.driver = {
		.name = "panel-itel-ft8057s-dpt-ctc-vdo-120hz",
		.owner = THIS_MODULE,
		.of_match_table = lcm_of_match,
	},
};
module_mipi_dsi_driver(lcm_driver);

MODULE_DESCRIPTION("itel RS4 FT8057S DPT/CTC 120Hz video-mode panel");
MODULE_LICENSE("GPL v2");
