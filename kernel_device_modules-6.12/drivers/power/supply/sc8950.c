// SPDX-License-Identifier: GPL-2.0
/*
 * Southchip SC8950 Switching Charger Driver for MediaTek 6.12
 * Reconstructed from itel RS4 (S666LN) 5.10 sc8950.ko with PMIC VCDT IIO VBUS ADC integration.
 */

#include <linux/types.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/i2c.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/mutex.h>
#include <linux/interrupt.h>
#include <linux/kthread.h>
#include <linux/workqueue.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>
#include <linux/phy/phy.h>
#include <linux/power_supply.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/of_address.h>
#include <linux/of_device.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/iio/iio.h>
#include <linux/iio/consumer.h>
#include <linux/iio/driver.h>
#include <linux/iio/machine.h>

#include "charger_class.h"
#include "mtk_charger.h"
#include "mtk_gauge.h"

/* SC8950 Register Map (0x00 .. 0x14 + hidden test registers) */
#define SC8950_REG_00			0x00
#define SC8950_REG_01			0x01
#define SC8950_REG_02			0x02
#define SC8950_REG_03			0x03
#define SC8950_REG_04			0x04
#define SC8950_REG_05			0x05
#define SC8950_REG_06			0x06
#define SC8950_REG_07			0x07
#define SC8950_REG_08			0x08
#define SC8950_REG_09			0x09
#define SC8950_REG_0A			0x0A
#define SC8950_REG_0B			0x0B
#define SC8950_REG_0C			0x0C
#define SC8950_REG_0D			0x0D
#define SC8950_REG_0E			0x0E
#define SC8950_REG_0F			0x0F
#define SC8950_REG_10			0x10
#define SC8950_REG_11			0x11
#define SC8950_REG_12			0x12
#define SC8950_REG_13			0x13
#define SC8950_REG_14			0x14
#define SC8950_REG_NUM			0x15

#define SC8950_REG_7D			0x7D
#define SC8950_REG_83			0x83
#define SC8950_REG_85			0x85

/* REG00 */
#define SC8950_ENHIZ_MASK		0x80
#define SC8950_ENHIZ_SHIFT		7
#define SC8950_IINLIM_MASK		0x3F
#define SC8950_IINLIM_SHIFT		0
#define SC8950_IINLIM_BASE		100
#define SC8950_IINLIM_STEP		50
#define SC8950_IINLIM_MIN		100
#define SC8950_IINLIM_MAX		3250

/* REG01 */
#define SC8950_VINDPM_OS_MASK		0x1F

/* REG02 */
#define SC8950_CONV_START_MASK		0x80
#define SC8950_CONV_RATE_MASK		0x40
#define SC8950_ICOEN_MASK		0x10
#define SC8950_HVDCPEN_MASK		0x08
#define SC8950_FORCE_DPDM_MASK		0x02
#define SC8950_AUTO_DPDM_EN_MASK	0x01

/* REG03 */
#define SC8950_BAT_LOADEN_MASK		0x80
#define SC8950_WDT_RESET_MASK		0x40
#define SC8950_OTG_CONFIG_MASK		0x20
#define SC8950_CHG_CONFIG_MASK		0x10
#define SC8950_SYS_MIN_MASK		0x0E
#define SC8950_SYS_MIN_SHIFT		1
#define SC8950_MIN_VBAT_SEL_MASK	0x01

/* REG04 */
#define SC8950_ICHG_MASK		0x7F
#define SC8950_ICHG_BASE		0
#define SC8950_ICHG_STEP		60
#define SC8950_ICHG_MAX			3780

/* REG05 */
#define SC8950_IPRECHG_MASK		0xF0
#define SC8950_IPRECHG_SHIFT		4
#define SC8950_ITERM_MASK		0x0F
#define SC8950_ITERM_SHIFT		0
#define SC8950_ITERM_BASE		30
#define SC8950_ITERM_STEP		60
#define SC8950_ITERM_MAX		930

/* REG06 */
#define SC8950_VREG_MASK		0xFC
#define SC8950_VREG_SHIFT		2
#define SC8950_VREG_BASE		3840
#define SC8950_VREG_STEP		16
#define SC8950_VREG_MAX			4608
#define SC8950_BATLOWV_MASK		0x02
#define SC8950_VRECHG_MASK		0x01

/* REG07 */
#define SC8950_EN_TERM_MASK		0x80
#define SC8950_STAT_DIS_MASK		0x40
#define SC8950_WDT_MASK			0x30
#define SC8950_WDT_SHIFT		4
#define SC8950_WDT_DISABLE		0
#define SC8950_WDT_40S			1
#define SC8950_WDT_80S			2
#define SC8950_WDT_160S			3
#define SC8950_EN_TIMER_MASK		0x08
#define SC8950_CHG_TIMER_MASK		0x06
#define SC8950_CHG_TIMER_SHIFT		1

/* REG08 */
#define SC8950_TREG_MASK		0x03

/* REG09 */
#define SC8950_BATFET_DIS_MASK		0x20
#define SC8950_BATFET_DLY_MASK		0x08
#define SC8950_BATFET_RST_EN_MASK	0x04

/* REG0A */
#define SC8950_BOOSTV_MASK		0xF0
#define SC8950_BOOSTV_SHIFT		4
#define SC8950_BOOST_LIM_MASK		0x07

/* REG0B */
#define SC8950_VBUS_STAT_MASK		0xE0
#define SC8950_VBUS_STAT_SHIFT		5
#define SC8950_CHRG_STAT_MASK		0x18
#define SC8950_CHRG_STAT_SHIFT		3
#define SC8950_PG_STAT_MASK		0x04
#define SC8950_VSYS_STAT_MASK		0x01

/* REG0D */
#define SC8950_FORCE_VINDPM_MASK	0x80
#define SC8950_VINDPM_MASK		0x7F
#define SC8950_VINDPM_BASE		2600
#define SC8950_VINDPM_STEP		100
#define SC8950_VINDPM_MIN		3900
#define SC8950_VINDPM_MAX		15300

/* REG0E / REG0F */
#define SC8950_VBAT_ADC_MASK		0x7F
#define SC8950_VBAT_ADC_BASE		2304
#define SC8950_VBAT_ADC_STEP		20

/* REG11 */
#define SC8950_VBUS_GD_MASK		0x80
#define SC8950_VBUS_ADC_MASK		0x7F
#define SC8950_VBUS_ADC_BASE		2600
#define SC8950_VBUS_ADC_STEP		100

/* REG12 */
#define SC8950_ICHGR_ADC_MASK		0x7F
#define SC8950_ICHGR_ADC_STEP		50

/* REG13 */
#define SC8950_VDPM_STAT_MASK		0x80
#define SC8950_IDPM_STAT_MASK		0x40

/* REG14 */
#define SC8950_RESET_MASK		0x80
#define SC8950_PN_MASK			0x38
#define SC8950_PN_SHIFT			3
#define SC8950_PN_ID			0x02

/* PMIC VCDT voltage divider (R_CHARGER_1 = 330k, R_CHARGER_2 = 39k) */
#define RS4_R_CHARGER_1			330
#define RS4_R_CHARGER_2			39

#define PHY_MODE_BC11_SET		1
#define PHY_MODE_BC11_CLR		2

enum sc8950_usbsw {
	SC8950_USBSW_CHG = 0,
	SC8950_USBSW_USB,
};

enum sc8950_vbus_type {
	SC8950_VBUS_NONE = 0,
	SC8950_VBUS_USB_SDP = 1,
	SC8950_VBUS_USB_CDP = 2,
	SC8950_VBUS_USB_DCP = 3,
	SC8950_VBUS_HVDCP = 4,
	SC8950_VBUS_UNKNOWN = 5,
	SC8950_VBUS_NONSTAND = 6,
	SC8950_VBUS_OTG = 7,
};

struct sc8950_chip {
	struct device *dev;
	struct i2c_client *client;
	struct mutex i2c_rw_lock;
	struct mutex attach_lock;

	struct charger_device *chg_dev;
	struct charger_properties chg_props;
	const char *chg_dev_name;

	struct power_supply *psy;
	struct power_supply_desc psy_desc;
	int psy_usb_type;

	struct regulator_dev *otg_rdev;
	struct delayed_work bc12_dwork;
	atomic_t attach;
	int bc12_retry;
	bool bc12_done;
	bool otg_enable;
	bool chg_enable;
	bool hiz_enable;
	bool pp_enable;
	u32 mivr_uV;

	/* PMIC VCDT IIO channel */
	struct iio_channel *vcdt_chan;
	bool vcdt_map_registered;
	struct iio_dev *auxadc_indio;
};

static struct iio_map sc8950_iio_map[] = {
	{
		.adc_channel_label = "VCDT",
		.consumer_dev_name = NULL,
		.consumer_channel = "sc8950_vcdt",
	},
	{ }
};

static int __sc8950_read_reg(struct sc8950_chip *sc, u8 reg, u8 *data)
{
	s32 ret;
	int retry = 3;

	while (retry--) {
		ret = i2c_smbus_read_byte_data(sc->client, reg);
		if (ret >= 0) {
			*data = (u8)ret;
			return 0;
		}
		udelay(200);
	}
	dev_err(sc->dev, "i2c read reg 0x%02x failed: %d\n", reg, ret);
	return ret;
}

static int __sc8950_write_reg(struct sc8950_chip *sc, u8 reg, u8 data)
{
	s32 ret;
	int retry = 3;

	while (retry--) {
		ret = i2c_smbus_write_byte_data(sc->client, reg, data);
		if (ret >= 0)
			return 0;
		udelay(200);
	}
	dev_err(sc->dev, "i2c write reg 0x%02x=0x%02x failed: %d\n", reg, data, ret);
	return ret;
}

static int sc8950_read_byte(struct sc8950_chip *sc, u8 reg, u8 *data)
{
	int ret;

	mutex_lock(&sc->i2c_rw_lock);
	ret = __sc8950_read_reg(sc, reg, data);
	mutex_unlock(&sc->i2c_rw_lock);
	return ret;
}

static int __maybe_unused sc8950_write_byte(struct sc8950_chip *sc, u8 reg, u8 data)
{
	int ret;

	mutex_lock(&sc->i2c_rw_lock);
	ret = __sc8950_write_reg(sc, reg, data);
	mutex_unlock(&sc->i2c_rw_lock);
	return ret;
}

static int sc8950_update_bits(struct sc8950_chip *sc, u8 reg, u8 mask, u8 data)
{
	int ret;
	u8 tmp = 0;

	mutex_lock(&sc->i2c_rw_lock);
	ret = __sc8950_read_reg(sc, reg, &tmp);
	if (ret < 0)
		goto out;
	tmp &= ~mask;
	tmp |= (data & mask);
	ret = __sc8950_write_reg(sc, reg, tmp);
out:
	mutex_unlock(&sc->i2c_rw_lock);
	return ret;
}

static int sc8950_set_key(struct sc8950_chip *sc)
{
	int ret;

	mutex_lock(&sc->i2c_rw_lock);
	ret = __sc8950_write_reg(sc, SC8950_REG_7D, 0x48);
	ret |= __sc8950_write_reg(sc, SC8950_REG_7D, 0x54);
	ret |= __sc8950_write_reg(sc, SC8950_REG_7D, 0x53);
	ret |= __sc8950_write_reg(sc, SC8950_REG_7D, 0x38);
	mutex_unlock(&sc->i2c_rw_lock);
	return ret;
}

static int sc8950_set_force_vindpm(struct sc8950_chip *sc, u32 mv)
{
	u8 val;
	int ret;

	if (mv < SC8950_VINDPM_MIN)
		mv = SC8950_VINDPM_MIN;
	else if (mv > SC8950_VINDPM_MAX)
		mv = SC8950_VINDPM_MAX;

	val = (mv - SC8950_VINDPM_BASE) / SC8950_VINDPM_STEP;
	ret = sc8950_update_bits(sc, SC8950_REG_0D,
				 SC8950_FORCE_VINDPM_MASK | SC8950_VINDPM_MASK,
				 SC8950_FORCE_VINDPM_MASK | (val & SC8950_VINDPM_MASK));
	if (ret < 0)
		return ret;

	sc8950_set_key(sc);
	sc8950_update_bits(sc, SC8950_REG_85, 0x06, 0x04);
	return sc8950_set_key(sc);
}

/* PMIC VCDT IIO lookup */
static int sc8950_match_auxadc(struct device *dev, const void *data)
{
	struct iio_dev *indio;

	if (!dev)
		return 0;
	indio = dev_to_iio_dev(dev);
	if (indio && indio->name && !strcmp(indio->name, "mt635x-auxadc"))
		return 1;
	return 0;
}

static struct iio_channel *sc8950_get_vcdt_chan(struct sc8950_chip *sc)
{
	struct device *adev;
	struct iio_channel *chan;
	int ret;

	if (!IS_ERR_OR_NULL(sc->vcdt_chan))
		return sc->vcdt_chan;

	if (!sc->vcdt_map_registered) {
		adev = bus_find_device(&iio_bus_type, NULL, NULL, sc8950_match_auxadc);
		if (adev) {
			sc->auxadc_indio = dev_to_iio_dev(adev);
			sc8950_iio_map[0].consumer_dev_name = dev_name(sc->dev);
			ret = iio_map_array_register(sc->auxadc_indio, sc8950_iio_map);
			if (ret == 0) {
				sc->vcdt_map_registered = true;
				dev_info(sc->dev, "registered VCDT iio_map on mt635x-auxadc for %s\n",
					 dev_name(sc->dev));
			} else {
				dev_warn(sc->dev, "iio_map_array_register failed: %d\n", ret);
			}
			put_device(adev);
		}
	}

	chan = iio_channel_get(sc->dev, "sc8950_vcdt");
	if (!IS_ERR_OR_NULL(chan)) {
		sc->vcdt_chan = chan;
		return sc->vcdt_chan;
	}
	sc->vcdt_chan = NULL;
	return NULL;
}

static int sc8950_read_vbus_uv(struct sc8950_chip *sc, u32 *vbus_uv)
{
	struct iio_channel *chan;
	int val = 0, ret;
	u8 reg11 = 0;

	chan = sc8950_get_vcdt_chan(sc);
	if (chan) {
		ret = iio_read_channel_processed(chan, &val);
		if (ret >= 0 && val >= 0) {
			*vbus_uv = ((RS4_R_CHARGER_1 + RS4_R_CHARGER_2) * val /
				    RS4_R_CHARGER_2) * 1000;
			return 0;
		}
	} else if (sc->auxadc_indio && sc->auxadc_indio->info &&
		   sc->auxadc_indio->info->read_raw) {
		int i;

		for (i = 0; i < sc->auxadc_indio->num_channels; i++) {
			const struct iio_chan_spec *ch = &sc->auxadc_indio->channels[i];

			if (ch->datasheet_name && !strcmp(ch->datasheet_name, "VCDT")) {
				ret = sc->auxadc_indio->info->read_raw(
					sc->auxadc_indio, ch, &val, NULL,
					IIO_CHAN_INFO_PROCESSED);
				if (ret >= 0 && val >= 0) {
					*vbus_uv = ((RS4_R_CHARGER_1 + RS4_R_CHARGER_2) * val /
						    RS4_R_CHARGER_2) * 1000;
					return 0;
				}
				break;
			}
		}
	}

	/* Fallback to SC8950 internal VBUS ADC in REG11 */
	sc8950_update_bits(sc, SC8950_REG_02, SC8950_CONV_START_MASK, SC8950_CONV_START_MASK);
	msleep(15);
	ret = sc8950_read_byte(sc, SC8950_REG_11, &reg11);
	if (ret < 0) {
		*vbus_uv = 0;
		return ret;
	}
	if (!(reg11 & SC8950_VBUS_GD_MASK)) {
		*vbus_uv = 0;
		return 0;
	}
	val = reg11 & SC8950_VBUS_ADC_MASK;
	if (val == 0)
		*vbus_uv = 5000000;
	else
		*vbus_uv = (SC8950_VBUS_ADC_BASE + val * SC8950_VBUS_ADC_STEP) * 1000;
	return 0;
}

static int sc8950_get_gauge_vbat_uv(void)
{
	struct power_supply *psy;
	union power_supply_propval prop = {0};
	int ret;

	psy = power_supply_get_by_name("mtk-gauge");
	if (!psy)
		return 4000000;
	ret = power_supply_get_property(psy, POWER_SUPPLY_PROP_VOLTAGE_NOW, &prop);
	power_supply_put(psy);
	if (ret < 0 || prop.intval <= 0)
		return 4000000;
	return prop.intval;
}

static int sc8950_read_vbat_uv(struct sc8950_chip *sc, u32 *vbat_uv)
{
	u8 reg0e = 0;
	int ret;

	ret = sc8950_read_byte(sc, SC8950_REG_0E, &reg0e);
	if (ret == 0 && (reg0e & SC8950_VBAT_ADC_MASK) != 0) {
		*vbat_uv = (SC8950_VBAT_ADC_BASE +
			    (reg0e & SC8950_VBAT_ADC_MASK) * SC8950_VBAT_ADC_STEP) * 1000;
		return 0;
	}
	*vbat_uv = sc8950_get_gauge_vbat_uv();
	return 0;
}

static int sc8950_read_ibat_ua(struct sc8950_chip *sc, u32 *ibat_ua)
{
	u8 reg12 = 0;
	int ret;

	ret = sc8950_read_byte(sc, SC8950_REG_12, &reg12);
	if (ret < 0) {
		*ibat_ua = 0;
		return ret;
	}
	*ibat_ua = (reg12 & SC8950_ICHGR_ADC_MASK) * SC8950_ICHGR_ADC_STEP * 1000;
	return 0;
}

/* USB2 PHY BC1.2 switch */
static int sc8950_chg_set_usbsw(struct sc8950_chip *sc, enum sc8950_usbsw usbsw)
{
	struct phy *phy;
	int ret, mode = (usbsw == SC8950_USBSW_CHG) ? PHY_MODE_BC11_SET : PHY_MODE_BC11_CLR;

	phy = phy_get(sc->dev, "usb2-phy");
	if (IS_ERR_OR_NULL(phy)) {
		dev_notice(sc->dev, "failed to get usb2-phy\n");
		return -ENODEV;
	}
	ret = phy_set_mode_ext(phy, PHY_MODE_USB_DEVICE, mode);
	if (ret)
		dev_notice(sc->dev, "failed to set phy ext mode %d: %d\n", mode, ret);
	phy_put(sc->dev, phy);
	return ret;
}

static bool is_usb_rdy(struct device *dev)
{
	bool ready = true;
	struct device_node *node;

	node = of_parse_phandle(dev->of_node, "usb", 0);
	if (node) {
		ready = !of_property_read_bool(node, "cdp-block");
		of_node_put(node);
	}
	return ready;
}

static int sc8950_chg_enable_bc12(struct sc8950_chip *sc, bool en)
{
	int i;
	const int max_wait_cnt = 250;

	if (en) {
		for (i = 0; i < max_wait_cnt; i++) {
			if (is_usb_rdy(sc->dev))
				break;
			if (!atomic_read(&sc->attach))
				return 0;
			msleep(100);
		}
	}
	return sc8950_chg_set_usbsw(sc, en ? SC8950_USBSW_CHG : SC8950_USBSW_USB);
}

static void sc8950_bc12_detect_work(struct work_struct *work)
{
	struct sc8950_chip *sc = container_of(work, struct sc8950_chip, bc12_dwork.work);
	bool attach;
	u8 reg0b = 0, reg11 = 0;
	int i, vbus_stat;
	bool reschedule = false;

	mutex_lock(&sc->attach_lock);
	attach = !!atomic_read(&sc->attach);
	if (!attach) {
		sc->psy_desc.type = POWER_SUPPLY_TYPE_USB;
		sc->psy_usb_type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
		sc->bc12_retry = 0;
		sc->bc12_done = true;
		goto out_unlock;
	}

	if (sc->otg_enable) {
		sc->psy_desc.type = POWER_SUPPLY_TYPE_UNKNOWN;
		sc->psy_usb_type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
		sc->bc12_done = true;
		goto out_unlock;
	}

	sc8950_chg_enable_bc12(sc, true);
	sc8950_update_bits(sc, SC8950_REG_00, SC8950_ENHIZ_MASK, 0);

	/* Wait up to 10 * 20ms for VBUS_GD */
	for (i = 0; i < 10; i++) {
		msleep(20);
		if (sc8950_read_byte(sc, SC8950_REG_11, &reg11) == 0 &&
		    (reg11 & SC8950_VBUS_GD_MASK))
			break;
	}
	msleep(100);

	/* Trigger FORCE_DPDM */
	sc8950_update_bits(sc, SC8950_REG_02, SC8950_FORCE_DPDM_MASK, SC8950_FORCE_DPDM_MASK);

	/* Poll PG_STAT / VBUS_GD / FORCE_DPDM completion up to 16 * 30ms */
	for (i = 0; i < 16; i++) {
		msleep(30);
		sc8950_read_byte(sc, SC8950_REG_0B, &reg0b);
		sc8950_read_byte(sc, SC8950_REG_11, &reg11);
		if (!(reg11 & SC8950_VBUS_GD_MASK))
			break;
		if (reg0b & SC8950_PG_STAT_MASK)
			break;
	}
	sc8950_read_byte(sc, SC8950_REG_0B, &reg0b);
	vbus_stat = (reg0b & SC8950_VBUS_STAT_MASK) >> SC8950_VBUS_STAT_SHIFT;
	dev_info(sc->dev, "bc12 detect reg0b=0x%02x vbus_stat=%d retry=%d\n",
		 reg0b, vbus_stat, sc->bc12_retry);

	switch (vbus_stat) {
	case SC8950_VBUS_USB_SDP:
		sc->psy_desc.type = POWER_SUPPLY_TYPE_USB;
		sc->psy_usb_type = POWER_SUPPLY_USB_TYPE_SDP;
		break;
	case SC8950_VBUS_USB_CDP:
		sc->psy_desc.type = POWER_SUPPLY_TYPE_USB_CDP;
		sc->psy_usb_type = POWER_SUPPLY_USB_TYPE_CDP;
		break;
	case SC8950_VBUS_USB_DCP:
	case SC8950_VBUS_HVDCP:
		sc->psy_desc.type = POWER_SUPPLY_TYPE_USB_DCP;
		sc->psy_usb_type = POWER_SUPPLY_USB_TYPE_DCP;
		break;
	case SC8950_VBUS_UNKNOWN:
		sc->psy_desc.type = POWER_SUPPLY_TYPE_USB;
		sc->psy_usb_type = POWER_SUPPLY_USB_TYPE_DCP;
		if (sc->bc12_retry < 3) {
			sc->bc12_retry++;
			reschedule = true;
		}
		break;
	case SC8950_VBUS_NONSTAND:
	default:
		sc->psy_desc.type = POWER_SUPPLY_TYPE_USB;
		sc->psy_usb_type = POWER_SUPPLY_USB_TYPE_DCP;
		break;
	}

	/* Restore VINDPM to 4600 mV after BC1.2 */
	sc8950_set_force_vindpm(sc, 4600);
	sc->bc12_done = !reschedule;

out_unlock:
	mutex_unlock(&sc->attach_lock);

	if (sc->psy_desc.type != POWER_SUPPLY_TYPE_USB_DCP)
		sc8950_chg_enable_bc12(sc, false);

	if (sc->psy && !sc->otg_enable)
		power_supply_changed(sc->psy);

	if (reschedule)
		schedule_delayed_work(&sc->bc12_dwork, msecs_to_jiffies(375));
}

static int sc8950_init_device(struct sc8950_chip *sc)
{
	/* Reset registers */
	sc8950_update_bits(sc, SC8950_REG_14, SC8950_RESET_MASK, SC8950_RESET_MASK);

	/* Disable ICO, HVDCP, auto DPDM */
	sc8950_update_bits(sc, SC8950_REG_02,
			   SC8950_ICOEN_MASK | SC8950_HVDCPEN_MASK | SC8950_AUTO_DPDM_EN_MASK,
			   0);

	/* Toggle HIZ then disable HIZ */
	sc8950_update_bits(sc, SC8950_REG_00, SC8950_ENHIZ_MASK, SC8950_ENHIZ_MASK);
	sc8950_update_bits(sc, SC8950_REG_00, SC8950_ENHIZ_MASK, 0);

	/* VINDPM 4500 mV + hidden key sequence */
	sc8950_set_force_vindpm(sc, 4500);
	sc8950_update_bits(sc, SC8950_REG_0D, SC8950_FORCE_VINDPM_MASK, 0);
	sc->mivr_uV = 4500000;

	/* Kick WDT, SYS_MIN = 3.5V (5), disable bat load */
	sc8950_update_bits(sc, SC8950_REG_03, SC8950_WDT_RESET_MASK, SC8950_WDT_RESET_MASK);
	sc8950_update_bits(sc, SC8950_REG_03, SC8950_SYS_MIN_MASK, 5 << SC8950_SYS_MIN_SHIFT);
	sc8950_update_bits(sc, SC8950_REG_03, SC8950_BAT_LOADEN_MASK, 0);

	/* IPRECHG = 480mA (7), ITERM = 150mA (2) */
	sc8950_update_bits(sc, SC8950_REG_05,
			   SC8950_IPRECHG_MASK | SC8950_ITERM_MASK,
			   (7 << SC8950_IPRECHG_SHIFT) | 2);

	/* VREG = 4400mV (0x2A), BATLOWV = 3.0V, VRECHG = 100mV */
	sc8950_update_bits(sc, SC8950_REG_06,
			   SC8950_VREG_MASK | SC8950_BATLOWV_MASK | SC8950_VRECHG_MASK,
			   (0x2A << SC8950_VREG_SHIFT));

	/* Enable termination, disable STAT pin, disable WDT, enable safety timer (12h) */
	sc8950_update_bits(sc, SC8950_REG_07,
			   SC8950_EN_TERM_MASK | SC8950_STAT_DIS_MASK |
			   SC8950_WDT_MASK | SC8950_EN_TIMER_MASK | SC8950_CHG_TIMER_MASK,
			   SC8950_EN_TERM_MASK | SC8950_EN_TIMER_MASK | (2 << SC8950_CHG_TIMER_SHIFT));

	/* Disable BATFET reset */
	sc8950_update_bits(sc, SC8950_REG_09, SC8950_BATFET_RST_EN_MASK, 0);

	/* Hidden key 0x83 |= 0x06 */
	sc8950_set_key(sc);
	sc8950_update_bits(sc, SC8950_REG_83, 0x06, 0x06);
	sc8950_set_key(sc);

	/* TREG = 120C (3) */
	sc8950_update_bits(sc, SC8950_REG_08, SC8950_TREG_MASK, 0x03);

	/* BOOSTV = 0x0E (5.15V), BOOST_LIM = 1.2A (2) */
	sc8950_update_bits(sc, SC8950_REG_0A,
			   SC8950_BOOSTV_MASK | SC8950_BOOST_LIM_MASK,
			   (0x0E << SC8950_BOOSTV_SHIFT) | 0x02);

	/* Enable charging */
	sc8950_update_bits(sc, SC8950_REG_03, SC8950_CHG_CONFIG_MASK, SC8950_CHG_CONFIG_MASK);
	sc->chg_enable = true;
	sc->pp_enable = true;
	sc->hiz_enable = false;
	sc->otg_enable = false;

	return 0;
}

/* Charger Class Ops */
static int sc8950_enable_charging(struct charger_device *chg_dev, bool en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	sc->chg_enable = en;
	if (en)
		sc8950_update_bits(sc, SC8950_REG_00, SC8950_ENHIZ_MASK, 0);
	return sc8950_update_bits(sc, SC8950_REG_03,
				  SC8950_CHG_CONFIG_MASK,
				  en ? SC8950_CHG_CONFIG_MASK : 0);
}

static int sc8950_is_charging_enabled(struct charger_device *chg_dev, bool *en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 val = 0;
	int ret;

	ret = sc8950_read_byte(sc, SC8950_REG_03, &val);
	if (ret < 0)
		return ret;
	*en = !!(val & SC8950_CHG_CONFIG_MASK);
	return 0;
}

static int sc8950_get_ichg(struct charger_device *chg_dev, u32 *uA)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 val = 0;
	int ret;

	ret = sc8950_read_byte(sc, SC8950_REG_04, &val);
	if (ret < 0)
		return ret;
	*uA = (val & SC8950_ICHG_MASK) * SC8950_ICHG_STEP * 1000;
	return 0;
}

static int sc8950_set_ichg(struct charger_device *chg_dev, u32 uA)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u32 ma = uA / 1000;
	u8 reg_val;

	if (ma > SC8950_ICHG_MAX)
		ma = SC8950_ICHG_MAX;
	reg_val = ma / SC8950_ICHG_STEP;
	return sc8950_update_bits(sc, SC8950_REG_04, SC8950_ICHG_MASK, reg_val);
}

static int sc8950_get_min_ichg(struct charger_device *chg_dev, u32 *uA)
{
	*uA = SC8950_ICHG_STEP * 1000;
	return 0;
}

static int sc8950_set_cv(struct charger_device *chg_dev, u32 uV)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u32 mv = uV / 1000;
	u8 reg_val;

	if (mv < SC8950_VREG_BASE)
		mv = SC8950_VREG_BASE;
	else if (mv > SC8950_VREG_MAX)
		mv = SC8950_VREG_MAX;
	reg_val = (mv - SC8950_VREG_BASE) / SC8950_VREG_STEP;
	return sc8950_update_bits(sc, SC8950_REG_06,
				  SC8950_VREG_MASK,
				  reg_val << SC8950_VREG_SHIFT);
}

static int sc8950_get_cv(struct charger_device *chg_dev, u32 *uV)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 val = 0;
	int ret;

	ret = sc8950_read_byte(sc, SC8950_REG_06, &val);
	if (ret < 0)
		return ret;
	*uV = (SC8950_VREG_BASE + ((val & SC8950_VREG_MASK) >> SC8950_VREG_SHIFT) *
	       SC8950_VREG_STEP) * 1000;
	return 0;
}

static int sc8950_get_icl(struct charger_device *chg_dev, u32 *uA)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 val = 0;
	int ret;

	ret = sc8950_read_byte(sc, SC8950_REG_00, &val);
	if (ret < 0)
		return ret;
	*uA = (SC8950_IINLIM_BASE + (val & SC8950_IINLIM_MASK) * SC8950_IINLIM_STEP) * 1000;
	return 0;
}

static int sc8950_set_icl(struct charger_device *chg_dev, u32 uA)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u32 ma = uA / 1000;
	u8 reg_val;

	if (ma < SC8950_IINLIM_MIN)
		ma = SC8950_IINLIM_MIN;
	else if (ma > SC8950_IINLIM_MAX)
		ma = SC8950_IINLIM_MAX;
	reg_val = (ma - SC8950_IINLIM_BASE) / SC8950_IINLIM_STEP;
	return sc8950_update_bits(sc, SC8950_REG_00, SC8950_IINLIM_MASK, reg_val);
}

static int sc8950_get_min_icl(struct charger_device *chg_dev, u32 *uA)
{
	*uA = SC8950_IINLIM_MIN * 1000;
	return 0;
}

static int sc8950_set_ieoc(struct charger_device *chg_dev, u32 uA)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u32 ma = uA / 1000;
	u8 reg_val;

	if (ma < SC8950_ITERM_BASE)
		ma = SC8950_ITERM_BASE;
	else if (ma > SC8950_ITERM_MAX)
		ma = SC8950_ITERM_MAX;
	reg_val = (ma - SC8950_ITERM_BASE) / SC8950_ITERM_STEP;
	return sc8950_update_bits(sc, SC8950_REG_05, SC8950_ITERM_MASK, reg_val);
}

static int sc8950_get_ieoc(struct charger_device *chg_dev, u32 *uA)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 val = 0;
	int ret;

	ret = sc8950_read_byte(sc, SC8950_REG_05, &val);
	if (ret < 0)
		return ret;
	*uA = (SC8950_ITERM_BASE + (val & SC8950_ITERM_MASK) * SC8950_ITERM_STEP) * 1000;
	return 0;
}

static int sc8950_enable_te(struct charger_device *chg_dev, bool en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	return sc8950_update_bits(sc, SC8950_REG_07,
				  SC8950_EN_TERM_MASK,
				  en ? SC8950_EN_TERM_MASK : 0);
}

static int sc8950_kick_wdt(struct charger_device *chg_dev)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	return sc8950_update_bits(sc, SC8950_REG_03,
				  SC8950_WDT_RESET_MASK,
				  SC8950_WDT_RESET_MASK);
}

static int sc8950_set_mivr(struct charger_device *chg_dev, u32 uV)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	sc->mivr_uV = uV;
	return sc8950_set_force_vindpm(sc, uV / 1000);
}

static int sc8950_get_mivr(struct charger_device *chg_dev, u32 *uV)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 val = 0;
	int ret;
	u32 mv;

	ret = sc8950_read_byte(sc, SC8950_REG_0D, &val);
	if (ret < 0)
		return ret;
	mv = SC8950_VINDPM_BASE + (val & SC8950_VINDPM_MASK) * SC8950_VINDPM_STEP;
	if (mv < SC8950_VINDPM_MIN)
		mv = 4200;
	*uV = mv * 1000;
	return 0;
}

static int sc8950_get_mivr_state(struct charger_device *chg_dev, bool *in_loop)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 val = 0;
	int ret;

	ret = sc8950_read_byte(sc, SC8950_REG_13, &val);
	if (ret < 0)
		return ret;
	*in_loop = !!(val & SC8950_VDPM_STAT_MASK);
	return 0;
}

static int sc8950_is_charging_done(struct charger_device *chg_dev, bool *done)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 val = 0;
	int ret;

	ret = sc8950_read_byte(sc, SC8950_REG_0B, &val);
	if (ret < 0)
		return ret;
	*done = (((val & SC8950_CHRG_STAT_MASK) >> SC8950_CHRG_STAT_SHIFT) == 0x03);
	return 0;
}

static int sc8950_enable_safety_timer(struct charger_device *chg_dev, bool en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	return sc8950_update_bits(sc, SC8950_REG_07,
				  SC8950_EN_TIMER_MASK,
				  en ? SC8950_EN_TIMER_MASK : 0);
}

static int sc8950_is_safety_timer_enabled(struct charger_device *chg_dev, bool *en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 val = 0;
	int ret;

	ret = sc8950_read_byte(sc, SC8950_REG_07, &val);
	if (ret < 0)
		return ret;
	*en = !!(val & SC8950_EN_TIMER_MASK);
	return 0;
}

static int sc8950_enable_hz(struct charger_device *chg_dev, bool en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	sc->hiz_enable = en;
	return sc8950_update_bits(sc, SC8950_REG_00,
				  SC8950_ENHIZ_MASK,
				  en ? SC8950_ENHIZ_MASK : 0);
}

static int sc8950_enable_powerpath(struct charger_device *chg_dev, bool en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	sc->pp_enable = en;
	if (en)
		return sc8950_set_force_vindpm(sc, sc->mivr_uV ? (sc->mivr_uV / 1000) : 4500);
	return sc8950_set_force_vindpm(sc, SC8950_VINDPM_MAX);
}

static int sc8950_is_powerpath_enabled(struct charger_device *chg_dev, bool *en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	*en = sc->pp_enable;
	return 0;
}

static int sc8950_enable_chg_type_det(struct charger_device *chg_dev, bool en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	atomic_set(&sc->attach, en ? 1 : 0);
	sc->bc12_retry = 0;
	schedule_delayed_work(&sc->bc12_dwork, 0);
	return 0;
}

static int __sc8950_enable_otg(struct sc8950_chip *sc, bool en)
{
	sc->otg_enable = en;
	if (en) {
		sc8950_update_bits(sc, SC8950_REG_00, SC8950_ENHIZ_MASK, 0);
		sc8950_update_bits(sc, SC8950_REG_03, SC8950_CHG_CONFIG_MASK, 0);
		sc8950_update_bits(sc, SC8950_REG_03, SC8950_OTG_CONFIG_MASK, SC8950_OTG_CONFIG_MASK);
		sc8950_update_bits(sc, SC8950_REG_07, SC8950_WDT_MASK, 0);
	} else {
		sc8950_update_bits(sc, SC8950_REG_03, SC8950_OTG_CONFIG_MASK, 0);
		sc8950_update_bits(sc, SC8950_REG_03, SC8950_CHG_CONFIG_MASK, SC8950_CHG_CONFIG_MASK);
	}
	return 0;
}

static int sc8950_enable_otg(struct charger_device *chg_dev, bool en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	return __sc8950_enable_otg(sc, en);
}

static int sc8950_set_boost_current_limit(struct charger_device *chg_dev, u32 uA)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 val = (uA >= 1200000) ? 0x02 : 0x01;

	return sc8950_update_bits(sc, SC8950_REG_0A, SC8950_BOOST_LIM_MASK, val);
}

static int sc8950_enable_discharge(struct charger_device *chg_dev, bool en)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	return sc8950_enable_hz(chg_dev, en && !sc->otg_enable);
}

static int sc8950_plug_in(struct charger_device *chg_dev)
{
	return sc8950_enable_charging(chg_dev, true);
}

static int sc8950_plug_out(struct charger_device *chg_dev)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	sc->bc12_done = false;
	sc->bc12_retry = 0;
	sc8950_enable_charging(chg_dev, false);
	return sc8950_enable_hz(chg_dev, false);
}

static int sc8950_dump_registers(struct charger_device *chg_dev)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u8 addr, val = 0;

	for (addr = 0; addr < SC8950_REG_NUM; addr++) {
		if (sc8950_read_byte(sc, addr, &val) == 0)
			dev_dbg(sc->dev, "reg[0x%02x]=0x%02x\n", addr, val);
	}
	return 0;
}

static int sc8950_do_event(struct charger_device *chg_dev, u32 event, u32 args)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	switch (event) {
	case EVENT_FULL:
	case EVENT_RECHARGE:
	case EVENT_DISCHARGE:
		if (sc->psy)
			power_supply_changed(sc->psy);
		break;
	default:
		break;
	}
	return 0;
}

static int sc8950_get_vbus_adc(struct charger_device *chg_dev, u32 *vbus)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	return sc8950_read_vbus_uv(sc, vbus);
}

static int sc8950_get_ibus_adc(struct charger_device *chg_dev, u32 *ibus)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	return sc8950_read_ibat_ua(sc, ibus);
}

static int sc8950_get_ibat_adc(struct charger_device *chg_dev, u32 *ibat)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);

	return sc8950_read_ibat_ua(sc, ibat);
}

static int sc8950_get_adc(struct charger_device *chg_dev, enum adc_channel chan,
			  int *min, int *max)
{
	struct sc8950_chip *sc = dev_get_drvdata(&chg_dev->dev);
	u32 val = 0;
	int ret = 0;

	switch (chan) {
	case ADC_CHANNEL_VBUS:
		ret = sc8950_read_vbus_uv(sc, &val);
		break;
	case ADC_CHANNEL_VBAT:
	case ADC_CHANNEL_VSYS:
		ret = sc8950_read_vbat_uv(sc, &val);
		break;
	case ADC_CHANNEL_IBUS:
	case ADC_CHANNEL_IBAT:
		ret = sc8950_read_ibat_ua(sc, &val);
		break;
	case ADC_CHANNEL_TEMP_JC:
		val = 25;
		break;
	default:
		return -ENOTSUPP;
	}
	if (min)
		*min = (int)val;
	if (max)
		*max = (int)val;
	return ret;
}

static struct charger_ops sc8950_chg_ops = {
	.plug_in = sc8950_plug_in,
	.plug_out = sc8950_plug_out,
	.enable = sc8950_enable_charging,
	.is_enabled = sc8950_is_charging_enabled,
	.get_charging_current = sc8950_get_ichg,
	.set_charging_current = sc8950_set_ichg,
	.get_min_charging_current = sc8950_get_min_ichg,
	.set_constant_voltage = sc8950_set_cv,
	.get_constant_voltage = sc8950_get_cv,
	.get_input_current = sc8950_get_icl,
	.set_input_current = sc8950_set_icl,
	.get_min_input_current = sc8950_get_min_icl,
	.set_eoc_current = sc8950_set_ieoc,
	.get_eoc_current = sc8950_get_ieoc,
	.enable_termination = sc8950_enable_te,
	.kick_wdt = sc8950_kick_wdt,
	.set_mivr = sc8950_set_mivr,
	.get_mivr = sc8950_get_mivr,
	.get_mivr_state = sc8950_get_mivr_state,
	.is_charging_done = sc8950_is_charging_done,
	.enable_safety_timer = sc8950_enable_safety_timer,
	.is_safety_timer_enabled = sc8950_is_safety_timer_enabled,
	.enable_powerpath = sc8950_enable_powerpath,
	.is_powerpath_enabled = sc8950_is_powerpath_enabled,
	.enable_chg_type_det = sc8950_enable_chg_type_det,
	.enable_otg = sc8950_enable_otg,
	.set_boost_current_limit = sc8950_set_boost_current_limit,
	.enable_discharge = sc8950_enable_discharge,
	.enable_hz = sc8950_enable_hz,
	.dump_registers = sc8950_dump_registers,
	.event = sc8950_do_event,
	.get_vbus_adc = sc8950_get_vbus_adc,
	.get_ibus_adc = sc8950_get_ibus_adc,
	.get_ibat_adc = sc8950_get_ibat_adc,
	.get_adc = sc8950_get_adc,
};

/* OTG Regulator */
static int sc8950_otg_enable(struct regulator_dev *rdev)
{
	struct sc8950_chip *sc = rdev_get_drvdata(rdev);

	return __sc8950_enable_otg(sc, true);
}

static int sc8950_otg_disable(struct regulator_dev *rdev)
{
	struct sc8950_chip *sc = rdev_get_drvdata(rdev);

	return __sc8950_enable_otg(sc, false);
}

static int sc8950_otg_is_enabled(struct regulator_dev *rdev)
{
	struct sc8950_chip *sc = rdev_get_drvdata(rdev);

	return sc->otg_enable ? 1 : 0;
}

static const struct regulator_ops sc8950_otg_ops = {
	.enable = sc8950_otg_enable,
	.disable = sc8950_otg_disable,
	.is_enabled = sc8950_otg_is_enabled,
};

static const struct regulator_desc sc8950_otg_rdesc = {
	.of_match = "usb-otg-vbus",
	.name = "usb-otg-vbus",
	.ops = &sc8950_otg_ops,
	.owner = THIS_MODULE,
	.type = REGULATOR_VOLTAGE,
	.fixed_uV = 5150000,
	.n_voltages = 1,
};

static const struct regulator_init_data sc8950_vbus_init_data = {
	.constraints = {
		.valid_ops_mask = REGULATOR_CHANGE_STATUS,
	},
};

/* Power Supply Ops */
static enum power_supply_property sc8950_charger_props[] = {
	POWER_SUPPLY_PROP_MANUFACTURER,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT,
	POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT,
	POWER_SUPPLY_PROP_TYPE,
	POWER_SUPPLY_PROP_USB_TYPE,
	POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_ENERGY_EMPTY,
};

static int sc8950_psy_get_property(struct power_supply *psy,
				   enum power_supply_property psp,
				   union power_supply_propval *val)
{
	struct sc8950_chip *sc = power_supply_get_drvdata(psy);
	u8 reg0b = 0, chg_stat;
	u32 tmp = 0;
	int ret = 0;

	switch (psp) {
	case POWER_SUPPLY_PROP_MANUFACTURER:
		val->strval = "SouthChip";
		break;
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = atomic_read(&sc->attach);
		break;
	case POWER_SUPPLY_PROP_STATUS:
		if (!atomic_read(&sc->attach)) {
			val->intval = POWER_SUPPLY_STATUS_DISCHARGING;
			break;
		}
		ret = sc8950_read_byte(sc, SC8950_REG_0B, &reg0b);
		if (ret < 0)
			return ret;
		chg_stat = (reg0b & SC8950_CHRG_STAT_MASK) >> SC8950_CHRG_STAT_SHIFT;
		switch (chg_stat) {
		case 1:
		case 2:
			val->intval = POWER_SUPPLY_STATUS_CHARGING;
			break;
		case 3:
			val->intval = POWER_SUPPLY_STATUS_FULL;
			break;
		default:
			val->intval = sc->chg_enable ?
				POWER_SUPPLY_STATUS_CHARGING :
				POWER_SUPPLY_STATUS_NOT_CHARGING;
			break;
		}
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		ret = sc8950_get_ichg(sc->chg_dev, &tmp);
		val->intval = (int)tmp;
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
		ret = sc8950_get_cv(sc->chg_dev, &tmp);
		val->intval = (int)tmp;
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		ret = sc8950_get_icl(sc->chg_dev, &tmp);
		val->intval = (int)tmp;
		break;
	case POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT:
		ret = sc8950_get_mivr(sc->chg_dev, &tmp);
		val->intval = (int)tmp;
		break;
	case POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT:
		ret = sc8950_get_ieoc(sc->chg_dev, &tmp);
		val->intval = (int)tmp;
		break;
	case POWER_SUPPLY_PROP_TYPE:
		val->intval = sc->psy_desc.type;
		break;
	case POWER_SUPPLY_PROP_USB_TYPE:
		val->intval = sc->psy_usb_type;
		break;
	case POWER_SUPPLY_PROP_CURRENT_MAX:
		if (sc->psy_desc.type == POWER_SUPPLY_TYPE_USB)
			val->intval = 500000;
		else if (sc->psy_desc.type == POWER_SUPPLY_TYPE_USB_CDP)
			val->intval = 1500000;
		else
			val->intval = 2000000;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		val->intval = 5000000;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		ret = sc8950_read_vbus_uv(sc, &tmp);
		val->intval = (int)(tmp / 1000);
		break;
	case POWER_SUPPLY_PROP_ENERGY_EMPTY:
		val->intval = 0;
		break;
	default:
		return -ENODATA;
	}
	return ret;
}

static int sc8950_psy_set_property(struct power_supply *psy,
				   enum power_supply_property psp,
				   const union power_supply_propval *val)
{
	struct sc8950_chip *sc = power_supply_get_drvdata(psy);

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		atomic_set(&sc->attach, !!val->intval);
		sc->bc12_retry = 0;
		schedule_delayed_work(&sc->bc12_dwork, 0);
		return 0;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		return sc8950_set_ichg(sc->chg_dev, val->intval);
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
		return sc8950_set_cv(sc->chg_dev, val->intval);
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		return sc8950_set_icl(sc->chg_dev, val->intval);
	case POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT:
		return sc8950_set_mivr(sc->chg_dev, val->intval);
	case POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT:
		return sc8950_set_ieoc(sc->chg_dev, val->intval);
	default:
		return -EINVAL;
	}
}

static int sc8950_psy_prop_is_writeable(struct power_supply *psy,
					enum power_supply_property psp)
{
	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
	case POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT:
	case POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT:
		return 1;
	default:
		return 0;
	}
}

static char *sc8950_supplied_to[] = {
	"battery",
	"mtk-master-charger",
};

static const struct power_supply_desc sc8950_psy_desc_def = {
	.name = "primary_chg",
	.type = POWER_SUPPLY_TYPE_UNKNOWN,
	.usb_types = BIT(POWER_SUPPLY_USB_TYPE_UNKNOWN) |
		     BIT(POWER_SUPPLY_USB_TYPE_SDP) |
		     BIT(POWER_SUPPLY_USB_TYPE_CDP) |
		     BIT(POWER_SUPPLY_USB_TYPE_DCP),
	.properties = sc8950_charger_props,
	.num_properties = ARRAY_SIZE(sc8950_charger_props),
	.get_property = sc8950_psy_get_property,
	.set_property = sc8950_psy_set_property,
	.property_is_writeable = sc8950_psy_prop_is_writeable,
};

static int sc8950_charger_probe(struct i2c_client *client)
{
	struct sc8950_chip *sc;
	struct device_node *np = client->dev.of_node;
	struct power_supply_config psy_cfg = {};
	struct regulator_config rcfg = {};
	u8 reg14 = 0, pn;
	u32 vbus_uv = 0;
	int ret;

	sc = devm_kzalloc(&client->dev, sizeof(*sc), GFP_KERNEL);
	if (!sc)
		return -ENOMEM;

	sc->dev = &client->dev;
	sc->client = client;
	i2c_set_clientdata(client, sc);
	mutex_init(&sc->i2c_rw_lock);
	mutex_init(&sc->attach_lock);
	atomic_set(&sc->attach, 0);
	INIT_DELAYED_WORK(&sc->bc12_dwork, sc8950_bc12_detect_work);

	ret = sc8950_read_byte(sc, SC8950_REG_14, &reg14);
	if (ret < 0) {
		dev_err(sc->dev, "failed to read REG14: %d\n", ret);
		return -ENODEV;
	}
	pn = (reg14 & SC8950_PN_MASK) >> SC8950_PN_SHIFT;
	if (pn != SC8950_PN_ID) {
		dev_err(sc->dev, "unexpected part number 0x%02x (reg14=0x%02x)\n", pn, reg14);
		return -ENODEV;
	}
	dev_info(sc->dev, "detected SouthChip SC8950 (reg14=0x%02x)\n", reg14);

	if (!np || (of_property_read_string(np, "chg_name", &sc->chg_dev_name) < 0 &&
		    of_property_read_string(np, "charger_name", &sc->chg_dev_name) < 0))
		sc->chg_dev_name = "primary_chg";
	if (!np || (of_property_read_string(np, "chg_alias_name", &sc->chg_props.alias_name) < 0 &&
		    of_property_read_string(np, "alias_name", &sc->chg_props.alias_name) < 0))
		sc->chg_props.alias_name = "sc8950_chg";

	sc8950_init_device(sc);

	/* Try initializing PMIC VCDT IIO channel early */
	sc8950_read_vbus_uv(sc, &vbus_uv);
	dev_info(sc->dev, "initial VBUS = %u uV\n", vbus_uv);

	/* Register charger_device */
	sc->chg_dev = charger_device_register(sc->chg_dev_name, sc->dev, sc,
					      &sc8950_chg_ops, &sc->chg_props);
	if (IS_ERR_OR_NULL(sc->chg_dev)) {
		ret = IS_ERR(sc->chg_dev) ? PTR_ERR(sc->chg_dev) : -EINVAL;
		dev_err(sc->dev, "failed to register charger_device: %d\n", ret);
		return ret;
	}

	/* Register OTG regulator */
	rcfg.dev = sc->dev;
	rcfg.driver_data = sc;
	rcfg.init_data = &sc8950_vbus_init_data;
	sc->otg_rdev = devm_regulator_register(sc->dev, &sc8950_otg_rdesc, &rcfg);
	if (IS_ERR(sc->otg_rdev))
		dev_warn(sc->dev, "failed to register usb-otg-vbus regulator: %ld\n",
			 PTR_ERR(sc->otg_rdev));

	/* Register power_supply "primary_chg" */
	memcpy(&sc->psy_desc, &sc8950_psy_desc_def, sizeof(sc->psy_desc));
	sc->psy_usb_type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
	psy_cfg.drv_data = sc;
	psy_cfg.of_node = np;
	psy_cfg.supplied_to = sc8950_supplied_to;
	psy_cfg.num_supplicants = ARRAY_SIZE(sc8950_supplied_to);
	sc->psy = devm_power_supply_register(sc->dev, &sc->psy_desc, &psy_cfg);
	if (IS_ERR_OR_NULL(sc->psy)) {
		ret = IS_ERR(sc->psy) ? PTR_ERR(sc->psy) : -EINVAL;
		dev_err(sc->dev, "failed to register power_supply: %d\n", ret);
		charger_device_unregister(sc->chg_dev);
		return ret;
	}

	dev_info(sc->dev, "sc8950 probe success (%s)\n", sc->chg_dev_name);
	return 0;
}

static void sc8950_charger_remove(struct i2c_client *client)
{
	struct sc8950_chip *sc = i2c_get_clientdata(client);

	if (!sc)
		return;
	cancel_delayed_work_sync(&sc->bc12_dwork);
	if (!IS_ERR_OR_NULL(sc->vcdt_chan))
		iio_channel_release(sc->vcdt_chan);
	if (sc->vcdt_map_registered && sc->auxadc_indio)
		iio_map_array_unregister(sc->auxadc_indio);
	if (!IS_ERR_OR_NULL(sc->chg_dev))
		charger_device_unregister(sc->chg_dev);
}

static void sc8950_charger_shutdown(struct i2c_client *client)
{
	struct sc8950_chip *sc = i2c_get_clientdata(client);

	if (!sc)
		return;
	cancel_delayed_work_sync(&sc->bc12_dwork);
	__sc8950_enable_otg(sc, false);
	sc8950_update_bits(sc, SC8950_REG_02, SC8950_CONV_RATE_MASK, 0);
}

static const struct of_device_id sc8950_of_match[] = {
	{ .compatible = "southchip,sc8950" },
	{ .compatible = "mediatek,sgm41516d" },
	{ },
};
MODULE_DEVICE_TABLE(of, sc8950_of_match);

static const struct i2c_device_id sc8950_i2c_id[] = {
	{ "sc8950", 0 },
	{ },
};
MODULE_DEVICE_TABLE(i2c, sc8950_i2c_id);

static struct i2c_driver sc8950_charger_driver = {
	.driver = {
		.name = "sc8950_charger",
		.owner = THIS_MODULE,
		.of_match_table = sc8950_of_match,
	},
	.probe = sc8950_charger_probe,
	.remove = sc8950_charger_remove,
	.shutdown = sc8950_charger_shutdown,
	.id_table = sc8950_i2c_id,
};
module_i2c_driver(sc8950_charger_driver);

MODULE_DESCRIPTION("SouthChip SC8950 Switching Charger Driver");
MODULE_LICENSE("GPL");
