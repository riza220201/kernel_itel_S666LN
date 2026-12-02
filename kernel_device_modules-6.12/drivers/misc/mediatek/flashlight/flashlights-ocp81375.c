// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2022 MediaTek Inc.
 * Adapted for itel RS4 (S666LN) kernel 6.12 bringup:
 * - Physical IC: OCP81375 on I2C5 (5-0063, compatible = "mediatek,strobe_main", DEVICE_ID = 0x3a)
 * - Platform pinctrl: compatible = "mediatek,flashlights_ocp81375" (ocp81375hwen_high / ocp81375hwen_low)
 * - Exact RS4 5.10 channel wiring & duty tables:
 *   - Rear flashlight  (type=0, ct=0, part=0): channel 1 -> OCP81375 LED2 (30 levels, max torch duty 6)
 *   - Front flashlight (type=1, ct=0, part=0): channel 0 -> OCP81375 LED1 (2 levels: 200mA torch, 600mA flash)
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/types.h>
#include <linux/wait.h>
#include <linux/slab.h>
#include <linux/fs.h>
#include <linux/sched.h>
#include <linux/poll.h>
#include <linux/device.h>
#include <linux/interrupt.h>
#include <linux/delay.h>
#include <linux/platform_device.h>
#include <linux/cdev.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/time.h>
#include <linux/io.h>
#include <linux/uaccess.h>
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/version.h>
#include <linux/mutex.h>
#include <linux/i2c.h>
#include <linux/leds.h>
#include <linux/pinctrl/consumer.h>
#include "flashlight-core.h"
#include "flashlight-dt.h"

#define OCP81375_DTNAME_I2C "mediatek,strobe_main"
#define OCP81375_DTNAME     "mediatek,flashlights_ocp81375"
#define OCP81375_NAME       "flashlights-ocp81375"

/* OCP81375 registers */
#define OCP81375_REG_ENABLE           0x01
#define OCP81375_REG_IVFM             0x02
#define OCP81375_REG_FLASH_LEVEL_LED1 0x03
#define OCP81375_REG_FLASH_LEVEL_LED2 0x04
#define OCP81375_REG_TORCH_LEVEL_LED1 0x05
#define OCP81375_REG_TORCH_LEVEL_LED2 0x06
#define OCP81375_REG_BOOST_CONFIG     0x07
#define OCP81375_REG_TIMING_CONFIG    0x08
#define OCP81375_REG_TEMP             0x09
#define OCP81375_REG_FLAG1            0x0A
#define OCP81375_REG_FLAG2            0x0B
#define OCP81375_REG_DEVICE_ID        0x0C

#define OCP81375_PINCTRL_PIN_HWEN        0
#define OCP81375_PINCTRL_PINSTATE_LOW    0
#define OCP81375_PINCTRL_PINSTATE_HIGH   1
#define OCP81375_PINCTRL_STATE_HWEN_HIGH "ocp81375hwen_high"
#define OCP81375_PINCTRL_STATE_HWEN_LOW  "ocp81375hwen_low"

#define OCP81375_CHANNEL_NUM 2
#define OCP81375_CHANNEL_CH1 0
#define OCP81375_CHANNEL_CH2 1

#define OCP81375_LEVEL_NUM     30
#define OCP81375_LEVEL_TORCH   7
#define OCP81375_LEVEL_NUM_SUB 2

#define OCP81375_HW_TIMEOUT 400

static struct pinctrl *ocp81375_pinctrl;
static struct pinctrl_state *ocp81375_hwen_high;
static struct pinctrl_state *ocp81375_hwen_low;

static DEFINE_MUTEX(ocp81375_mutex);
static struct work_struct ocp81375_work_ch1;
static struct work_struct ocp81375_work_ch2;
static struct hrtimer ocp81375_timer_ch1;
static struct hrtimer ocp81375_timer_ch2;
static unsigned int ocp81375_timeout_ms[OCP81375_CHANNEL_NUM];

static int use_count;
static int ocp81375_decouple_mode;
static int ocp81375_keepstate_decouple_mode;
static u8 ocp81375_reg_enable;
static int ocp81375_level_ch1 = -1;
static int ocp81375_level_ch2 = -1;
static int g_sysfs_torch_level;
static int g_sysfs_sub_torch_level;
static struct class *torch_class;
static struct device *torch_dev;
static struct class *sub_torch_class;
static struct device *sub_torch_dev;

static struct i2c_client *OCP81375_i2c_client;

struct ocp81375_platform_data {
	int channel_num;
	struct flashlight_device_id *dev_id;
};

struct ocp81375_chip_data {
	struct i2c_client *client;
	struct ocp81375_platform_data *pdata;
	struct mutex lock;
};

/* RS4 flashlight device table (from RS4 5.10 flashlight.ko) */
static struct flashlight_device_id ocp81375_default_dev_id[] = {
	{0, 0, 0, OCP81375_NAME, 1, 1}, /* Rear:  type=0, ct=0, part=0, channel=1, decouple=1 */
	{1, 0, 0, OCP81375_NAME, 0, 1}, /* Front: type=1, ct=0, part=0, channel=0, decouple=1 */
};

/* Exact RS4 5.10 duty tables */
static const int ocp81375_current[OCP81375_LEVEL_NUM] = {
	  32,   97,  162,  227,  292,  357,  422,  487,  552,  617,
	 682,  747,  812,  877,  942, 1007, 1072, 1137, 1202, 1267,
	1332, 1397, 1462, 1527, 1592, 1657, 1722, 1787, 1852, 1917
};

static const unsigned char ocp81375_torch_level[OCP81375_LEVEL_NUM] = {
	0x07, 0x17, 0x28, 0x39, 0x49, 0x5a, 0x6b, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

static const unsigned char ocp81375_flash_level[OCP81375_LEVEL_NUM] = {
	0x01, 0x05, 0x09, 0x0d, 0x11, 0x15, 0x19, 0x1e, 0x22, 0x26,
	0x2a, 0x2e, 0x32, 0x37, 0x3b, 0x3f, 0x43, 0x47, 0x4b, 0x50,
	0x54, 0x58, 0x5c, 0x60, 0x64, 0x69, 0x6d, 0x71, 0x75, 0x79
};

static const int ocp81375_current_sub[OCP81375_LEVEL_NUM_SUB] = {
	200, 600
};

static const unsigned char ocp81375_torch_level_sub[OCP81375_LEVEL_NUM_SUB] = {
	0x32, 0x3f
};

static const unsigned char ocp81375_flash_level_sub[OCP81375_LEVEL_NUM_SUB] = {
	0x0c, 0x25
};

static int ocp81375_read_reg(struct i2c_client *client, u8 reg)
{
	int val;
	struct ocp81375_chip_data *chip;

	if (!client)
		return -EINVAL;
	chip = i2c_get_clientdata(client);
	if (!chip)
		return -EINVAL;

	mutex_lock(&chip->lock);
	val = i2c_smbus_read_byte_data(client, reg);
	mutex_unlock(&chip->lock);

	pr_info("%s reg:0x%x val:0x%x\n", __func__, reg, val);
	return val;
}

static int ocp81375_write_reg(struct i2c_client *client, u8 reg, u8 val)
{
	int ret;
	struct ocp81375_chip_data *chip;

	if (!client)
		return -EINVAL;
	chip = i2c_get_clientdata(client);
	if (!chip)
		return -EINVAL;

	mutex_lock(&chip->lock);
	ret = i2c_smbus_write_byte_data(client, reg, val);
	mutex_unlock(&chip->lock);

	if (ret < 0)
		pr_info("failed writing at 0x%02x\n", reg);

	return ret;
}

static int ocp81375_pinctrl_init(struct platform_device *pdev)
{
	int ret = 0;

	ocp81375_pinctrl = devm_pinctrl_get(&pdev->dev);
	if (IS_ERR(ocp81375_pinctrl)) {
		pr_info("Failed to get flashlight pinctrl.\n");
		return PTR_ERR(ocp81375_pinctrl);
	}

	ocp81375_hwen_high = pinctrl_lookup_state(ocp81375_pinctrl,
		OCP81375_PINCTRL_STATE_HWEN_HIGH);
	if (IS_ERR(ocp81375_hwen_high)) {
		pr_info("Failed to init (%s)\n", OCP81375_PINCTRL_STATE_HWEN_HIGH);
		ret = PTR_ERR(ocp81375_hwen_high);
	}

	ocp81375_hwen_low = pinctrl_lookup_state(ocp81375_pinctrl,
		OCP81375_PINCTRL_STATE_HWEN_LOW);
	if (IS_ERR(ocp81375_hwen_low)) {
		pr_info("Failed to init (%s)\n", OCP81375_PINCTRL_STATE_HWEN_LOW);
		ret = PTR_ERR(ocp81375_hwen_low);
	}

	return ret;
}

static int ocp81375_pinctrl_set(int pin, int state)
{
	if (IS_ERR_OR_NULL(ocp81375_pinctrl)) {
		pr_info("pinctrl is not available\n");
		return -1;
	}

	switch (pin) {
	case OCP81375_PINCTRL_PIN_HWEN:
		if (state == OCP81375_PINCTRL_PINSTATE_LOW &&
				!IS_ERR_OR_NULL(ocp81375_hwen_low))
			pinctrl_select_state(ocp81375_pinctrl, ocp81375_hwen_low);
		else if (state == OCP81375_PINCTRL_PINSTATE_HIGH &&
				!IS_ERR_OR_NULL(ocp81375_hwen_high))
			pinctrl_select_state(ocp81375_pinctrl, ocp81375_hwen_high);
		else
			pr_info("set err, pin(%d) state(%d)\n", pin, state);
		break;
	default:
		pr_info("set err, pin(%d) state(%d)\n", pin, state);
		break;
	}

	return 0;
}

static int ocp81375_verify_level(int channel, int level)
{
	if (level < 0)
		level = 0;

	if (channel == OCP81375_CHANNEL_CH1) {
		if (level >= OCP81375_LEVEL_NUM_SUB)
			level = OCP81375_LEVEL_NUM_SUB - 1;
	} else {
		if (level >= OCP81375_LEVEL_NUM)
			level = OCP81375_LEVEL_NUM - 1;
	}

	return level;
}

static int ocp81375_set_level(int channel, int level)
{
	int val;

	level = ocp81375_verify_level(channel, level);

	if (channel == OCP81375_CHANNEL_CH1) {
		/* Front LED -> LED1 */
		ocp81375_level_ch1 = level;
		ocp81375_write_reg(OCP81375_i2c_client,
			OCP81375_REG_TORCH_LEVEL_LED1,
			ocp81375_torch_level_sub[level]);
		ocp81375_write_reg(OCP81375_i2c_client,
			OCP81375_REG_FLASH_LEVEL_LED1,
			ocp81375_flash_level_sub[level]);
	} else if (channel == OCP81375_CHANNEL_CH2) {
		/* Rear LED -> LED2 (must clear bit 7 of LED1 registers first) */
		ocp81375_level_ch2 = level;
		val = ocp81375_read_reg(OCP81375_i2c_client,
			OCP81375_REG_TORCH_LEVEL_LED1);
		if (val >= 0)
			ocp81375_write_reg(OCP81375_i2c_client,
				OCP81375_REG_TORCH_LEVEL_LED1, val & 0x7f);

		val = ocp81375_read_reg(OCP81375_i2c_client,
			OCP81375_REG_FLASH_LEVEL_LED1);
		if (val >= 0)
			ocp81375_write_reg(OCP81375_i2c_client,
				OCP81375_REG_FLASH_LEVEL_LED1, val & 0x7f);

		ocp81375_write_reg(OCP81375_i2c_client,
			OCP81375_REG_TORCH_LEVEL_LED2,
			ocp81375_torch_level[level]);
		ocp81375_write_reg(OCP81375_i2c_client,
			OCP81375_REG_FLASH_LEVEL_LED2,
			ocp81375_flash_level[level]);
	} else {
		pr_info("Error channel\n");
		return -1;
	}

	return 0;
}

static int ocp81375_enable(int channel)
{
	u8 val;

	if (channel == OCP81375_CHANNEL_CH1) {
		if (ocp81375_level_ch1 > 0)
			ocp81375_reg_enable |= 0x0D;
		else
			ocp81375_reg_enable |= 0x09;

		val = ocp81375_reg_enable;
		if (ocp81375_keepstate_decouple_mode == 1)
			val |= 0x0A;
	} else if (channel == OCP81375_CHANNEL_CH2) {
		if (ocp81375_level_ch2 > 6)
			ocp81375_reg_enable |= 0x0E;
		else
			ocp81375_reg_enable |= 0x0A;

		val = ocp81375_reg_enable;
		if (ocp81375_keepstate_decouple_mode == 1)
			val |= 0x09;
	} else {
		pr_info("Error channel\n");
		return -1;
	}

	ocp81375_write_reg(OCP81375_i2c_client, OCP81375_REG_ENABLE, val);
	return 0;
}

static int ocp81375_disable(int channel)
{
	if (channel == OCP81375_CHANNEL_CH1) {
		if (ocp81375_reg_enable & 0x02)
			ocp81375_reg_enable &= (~0x01);
		else
			ocp81375_reg_enable &= (~0x0D);
	} else if (channel == OCP81375_CHANNEL_CH2) {
		if (ocp81375_reg_enable & 0x01)
			ocp81375_reg_enable &= (~0x02);
		else
			ocp81375_reg_enable &= (~0x0E);
	} else {
		pr_info("Error channel\n");
		return -1;
	}

	ocp81375_write_reg(OCP81375_i2c_client,
		OCP81375_REG_ENABLE, ocp81375_reg_enable);
	return 0;
}

static int ocp81375_init(void)
{
	ocp81375_pinctrl_set(OCP81375_PINCTRL_PIN_HWEN,
		OCP81375_PINCTRL_PINSTATE_HIGH);
	msleep(5);

	ocp81375_reg_enable = 0;
	ocp81375_decouple_mode = 0;
	ocp81375_keepstate_decouple_mode = 0;

	ocp81375_write_reg(OCP81375_i2c_client, OCP81375_REG_ENABLE, 0x00);
	ocp81375_write_reg(OCP81375_i2c_client, OCP81375_REG_TIMING_CONFIG, 0x0F);

	return 0;
}

static int ocp81375_uninit(void)
{
	ocp81375_disable(OCP81375_CHANNEL_CH1);
	ocp81375_disable(OCP81375_CHANNEL_CH2);
	ocp81375_level_ch1 = -1;
	ocp81375_level_ch2 = -1;
	ocp81375_decouple_mode = 0;
	ocp81375_keepstate_decouple_mode = 0;
	ocp81375_pinctrl_set(OCP81375_PINCTRL_PIN_HWEN,
		OCP81375_PINCTRL_PINSTATE_LOW);

	return 0;
}

static void ocp81375_work_disable_ch1(struct work_struct *data)
{
	ocp81375_disable(OCP81375_CHANNEL_CH1);
}

static void ocp81375_work_disable_ch2(struct work_struct *data)
{
	ocp81375_disable(OCP81375_CHANNEL_CH2);
}

static enum hrtimer_restart ocp81375_timer_func_ch1(struct hrtimer *timer)
{
	schedule_work(&ocp81375_work_ch1);
	return HRTIMER_NORESTART;
}

static enum hrtimer_restart ocp81375_timer_func_ch2(struct hrtimer *timer)
{
	schedule_work(&ocp81375_work_ch2);
	return HRTIMER_NORESTART;
}

static int ocp81375_timer_start(int channel, ktime_t ktime)
{
	if (channel == OCP81375_CHANNEL_CH1)
		hrtimer_start(&ocp81375_timer_ch1, ktime, HRTIMER_MODE_REL);
	else if (channel == OCP81375_CHANNEL_CH2)
		hrtimer_start(&ocp81375_timer_ch2, ktime, HRTIMER_MODE_REL);
	else
		return -1;

	return 0;
}

static int ocp81375_timer_cancel(int channel)
{
	if (channel == OCP81375_CHANNEL_CH1)
		hrtimer_cancel(&ocp81375_timer_ch1);
	else if (channel == OCP81375_CHANNEL_CH2)
		hrtimer_cancel(&ocp81375_timer_ch2);
	else
		return -1;

	return 0;
}

static int ocp81375_ioctl(unsigned int cmd, unsigned long arg)
{
	struct flashlight_dev_arg *fl_arg;
	int channel;
	ktime_t ktime;
	unsigned int s, ns;

	fl_arg = (struct flashlight_dev_arg *)arg;
	channel = fl_arg->channel;

	if (channel < 0 || channel >= OCP81375_CHANNEL_NUM) {
		pr_info("Failed with error channel\n");
		return -EINVAL;
	}

	switch (cmd) {
	case FLASH_IOC_SET_TIME_OUT_TIME_MS:
		ocp81375_timeout_ms[channel] = fl_arg->arg;
		break;

	case FLASH_IOC_SET_DUTY:
		ocp81375_set_level(channel, fl_arg->arg);
		break;

	case FLASH_IOC_SET_SCENARIO:
		ocp81375_decouple_mode =
			fl_arg->arg & FLASHLIGHT_SCENARIO_DECOUPLE_MASK;
		ocp81375_keepstate_decouple_mode =
			fl_arg->arg & FLASHLIGHT_SCENARIO_KEEPSTATE_DECOUPLE_MASK;
		break;

	case FLASH_IOC_SET_ONOFF:
		if (ocp81375_decouple_mode) {
			if (channel == OCP81375_CHANNEL_CH1)
				ocp81375_timeout_ms[OCP81375_CHANNEL_CH2] = 0;
			else
				ocp81375_timeout_ms[OCP81375_CHANNEL_CH1] = 0;
		}
		if (fl_arg->arg == 1) {
			if (ocp81375_timeout_ms[channel]) {
				s = ocp81375_timeout_ms[channel] / 1000;
				ns = ocp81375_timeout_ms[channel] % 1000 * 1000000;
				ktime = ktime_set(s, ns);
				ocp81375_timer_start(channel, ktime);
			}
			ocp81375_enable(channel);
		} else {
			ocp81375_disable(channel);
			ocp81375_timer_cancel(channel);
			ocp81375_decouple_mode = 0;
			ocp81375_keepstate_decouple_mode = 0;
			if (channel == OCP81375_CHANNEL_CH1)
				ocp81375_level_ch1 = -1;
			else
				ocp81375_level_ch2 = -1;
		}
		break;

	case FLASH_IOC_GET_DUTY_NUMBER:
		fl_arg->arg = OCP81375_LEVEL_NUM;
		break;

	case FLASH_IOC_GET_MAX_TORCH_DUTY:
		fl_arg->arg = OCP81375_LEVEL_TORCH - 1;
		break;

	case FLASH_IOC_GET_DUTY_CURRENT:
		fl_arg->arg = ocp81375_verify_level(channel, fl_arg->arg);
		if (channel == OCP81375_CHANNEL_CH1)
			fl_arg->arg = ocp81375_current_sub[fl_arg->arg];
		else
			fl_arg->arg = ocp81375_current[fl_arg->arg];
		break;

	case FLASH_IOC_GET_HW_TIMEOUT:
		fl_arg->arg = OCP81375_HW_TIMEOUT;
		break;

	case FLASH_IOC_GET_HW_FAULT:
		fl_arg->arg = ocp81375_read_reg(OCP81375_i2c_client,
			OCP81375_REG_FLAG1);
		break;

	case FLASH_IOC_GET_HW_FAULT2:
		fl_arg->arg = ocp81375_read_reg(OCP81375_i2c_client,
			OCP81375_REG_FLAG2);
		break;

	default:
		pr_info("No such command and arg(%d): (%d, %d)\n",
			channel, _IOC_NR(cmd), (int)fl_arg->arg);
		return -ENOTTY;
	}

	return 0;
}

static int ocp81375_open(void)
{
	return 0;
}

static int ocp81375_release(void)
{
	pr_info("Release: %d\n", use_count);
	return 0;
}

static int ocp81375_set_driver(int set)
{
	int ret = 0;

	mutex_lock(&ocp81375_mutex);
	if (set) {
		if (!use_count)
			ret = ocp81375_init();
		use_count++;
	} else {
		use_count--;
		if (!use_count)
			ret = ocp81375_uninit();
		if (use_count < 0)
			use_count = 0;
	}
	mutex_unlock(&ocp81375_mutex);

	return ret;
}

static ssize_t ocp81375_strobe_store(struct flashlight_arg arg)
{
	ocp81375_set_driver(1);
	ocp81375_set_level(arg.channel, arg.level);
	ocp81375_timeout_ms[arg.channel] = 0;
	ocp81375_enable(arg.channel);
	msleep(arg.dur);
	ocp81375_disable(arg.channel);
	ocp81375_set_driver(0);

	return 0;
}

static struct flashlight_operations ocp81375_ops = {
	ocp81375_open,
	ocp81375_release,
	ocp81375_ioctl,
	ocp81375_strobe_store,
	ocp81375_set_driver
};

static ssize_t torch_level_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", g_sysfs_torch_level);
}

static ssize_t torch_level_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t size)
{
	int level = 0;

	if (kstrtoint(buf, 10, &level))
		return -EINVAL;

	if (level > 0) {
		g_sysfs_torch_level = level;
		ocp81375_set_driver(1);
		ocp81375_set_level(OCP81375_CHANNEL_CH2,
			level > 6 ? 6 : (level - 1));
		ocp81375_enable(OCP81375_CHANNEL_CH2);
	} else {
		g_sysfs_torch_level = 0;
		ocp81375_disable(OCP81375_CHANNEL_CH2);
		ocp81375_set_driver(0);
	}

	return size;
}
static DEVICE_ATTR_RW(torch_level);

static ssize_t sub_torch_level_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", g_sysfs_sub_torch_level);
}

static ssize_t sub_torch_level_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t size)
{
	int level = 0;

	if (kstrtoint(buf, 10, &level))
		return -EINVAL;

	if (level > 0) {
		g_sysfs_sub_torch_level = level;
		ocp81375_set_driver(1);
		ocp81375_set_level(OCP81375_CHANNEL_CH1, 0);
		ocp81375_enable(OCP81375_CHANNEL_CH1);
	} else {
		g_sysfs_sub_torch_level = 0;
		ocp81375_disable(OCP81375_CHANNEL_CH1);
		ocp81375_set_driver(0);
	}

	return size;
}
static DEVICE_ATTR_RW(sub_torch_level);

static void ocp81375_torch_sysfs_init(void)
{
	torch_class = class_create("torch");
	if (!IS_ERR(torch_class)) {
		torch_dev = device_create(torch_class, NULL, 0, NULL, "torch");
		if (!IS_ERR(torch_dev))
			device_create_file(torch_dev, &dev_attr_torch_level);
	}
	sub_torch_class = class_create("sub_torch");
	if (!IS_ERR(sub_torch_class)) {
		sub_torch_dev = device_create(sub_torch_class, NULL, 0, NULL, "sub_torch");
		if (!IS_ERR(sub_torch_dev))
			device_create_file(sub_torch_dev, &dev_attr_sub_torch_level);
	}
}

static void ocp81375_torch_sysfs_exit(void)
{
	if (!IS_ERR_OR_NULL(sub_torch_dev)) {
		device_remove_file(sub_torch_dev, &dev_attr_sub_torch_level);
		device_destroy(sub_torch_class, 0);
		sub_torch_dev = NULL;
	}
	if (!IS_ERR_OR_NULL(sub_torch_class)) {
		class_destroy(sub_torch_class);
		sub_torch_class = NULL;
	}
	if (!IS_ERR_OR_NULL(torch_dev)) {
		device_remove_file(torch_dev, &dev_attr_torch_level);
		device_destroy(torch_class, 0);
		torch_dev = NULL;
	}
	if (!IS_ERR_OR_NULL(torch_class)) {
		class_destroy(torch_class);
		torch_class = NULL;
	}
}

static int ocp81375_i2c_probe(struct i2c_client *client)
{
	struct ocp81375_chip_data *chip;
	int err;
	int id;
	int i;

	pr_info("%s start.\n", __func__);

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C)) {
		pr_info("Failed to check i2c functionality.\n");
		return -ENODEV;
	}

	chip = kzalloc(sizeof(struct ocp81375_chip_data), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;

	chip->client = client;
	mutex_init(&chip->lock);
	i2c_set_clientdata(client, chip);
	OCP81375_i2c_client = client;

	/* Pull HWEN high and verify OCP81375 DEVICE_ID (0x3a) */
	ocp81375_pinctrl_set(OCP81375_PINCTRL_PIN_HWEN,
		OCP81375_PINCTRL_PINSTATE_HIGH);
	mdelay(2);

	id = ocp81375_read_reg(OCP81375_i2c_client, OCP81375_REG_DEVICE_ID);
	pr_info("%s: ocp81375 read DEVICE_ID = 0x%x\n", __func__, id);
	if (id < 0 || ((id & 0x38) != 0x38)) {
		pr_info("%s: ocp81375 DEVICE_ID check failed (0x%x)\n", __func__, id);
		err = -EFAULT;
		goto err_free;
	}

	/* Register both RS4 flashlight devices (Rear channel 1 + Front channel 0) */
	for (i = 0; i < ARRAY_SIZE(ocp81375_default_dev_id); i++) {
		err = flashlight_dev_register_by_device_id(
			&ocp81375_default_dev_id[i], &ocp81375_ops);
		if (err) {
			pr_info("Failed to register flashlight dev %d (err=%d)\n", i, err);
			goto err_free;
		}
	}

	ocp81375_torch_sysfs_init();
	pr_info("%s Probe done.\n", __func__);
	return 0;

err_free:
	i2c_set_clientdata(client, NULL);
	kfree(chip);
	return err;
}

static void ocp81375_i2c_remove(struct i2c_client *client)
{
	struct ocp81375_chip_data *chip = i2c_get_clientdata(client);
	int i;

	ocp81375_torch_sysfs_exit();
	for (i = 0; i < ARRAY_SIZE(ocp81375_default_dev_id); i++)
		flashlight_dev_unregister_by_device_id(&ocp81375_default_dev_id[i]);

	i2c_set_clientdata(client, NULL);
	kfree(chip);
}

static const struct i2c_device_id ocp81375_i2c_id[] = {
	{OCP81375_NAME, 0},
	{}
};
MODULE_DEVICE_TABLE(i2c, ocp81375_i2c_id);

static const struct of_device_id ocp81375_i2c_of_match[] = {
	{.compatible = OCP81375_DTNAME_I2C},
	{},
};
MODULE_DEVICE_TABLE(of, ocp81375_i2c_of_match);

static struct i2c_driver ocp81375_i2c_driver = {
	.driver = {
		.name = OCP81375_NAME,
		.of_match_table = ocp81375_i2c_of_match,
	},
	.probe = ocp81375_i2c_probe,
	.remove = ocp81375_i2c_remove,
	.id_table = ocp81375_i2c_id,
};

static int ocp81375_probe(struct platform_device *dev)
{
	pr_info("ocp81375_platform_probe start.\n");

	if (ocp81375_pinctrl_init(dev)) {
		pr_info("Failed to init pinctrl.\n");
		return -1;
	}

	if (i2c_add_driver(&ocp81375_i2c_driver)) {
		pr_info("Failed to add i2c driver.\n");
		return -1;
	}

	INIT_WORK(&ocp81375_work_ch1, ocp81375_work_disable_ch1);
	INIT_WORK(&ocp81375_work_ch2, ocp81375_work_disable_ch2);

	hrtimer_init(&ocp81375_timer_ch1, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	ocp81375_timer_ch1.function = ocp81375_timer_func_ch1;
	hrtimer_init(&ocp81375_timer_ch2, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	ocp81375_timer_ch2.function = ocp81375_timer_func_ch2;
	ocp81375_timeout_ms[OCP81375_CHANNEL_CH1] = 100;
	ocp81375_timeout_ms[OCP81375_CHANNEL_CH2] = 100;

	use_count = 0;
	pr_info("%s done.\n", __func__);
	return 0;
}

static void ocp81375_remove(struct platform_device *dev)
{
	i2c_del_driver(&ocp81375_i2c_driver);
	flush_work(&ocp81375_work_ch1);
	flush_work(&ocp81375_work_ch2);
}

static const struct of_device_id ocp81375_of_match[] = {
	{.compatible = OCP81375_DTNAME},
	{},
};
MODULE_DEVICE_TABLE(of, ocp81375_of_match);

static struct platform_driver ocp81375_platform_driver = {
	.probe = ocp81375_probe,
	.remove = ocp81375_remove,
	.driver = {
		.name = OCP81375_NAME,
		.owner = THIS_MODULE,
		.of_match_table = ocp81375_of_match,
	},
};

static int __init flashlight_ocp81375_init(void)
{
	return platform_driver_register(&ocp81375_platform_driver);
}

static void __exit flashlight_ocp81375_exit(void)
{
	platform_driver_unregister(&ocp81375_platform_driver);
}

module_init(flashlight_ocp81375_init);
module_exit(flashlight_ocp81375_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Simon Wang <Simon-TCH.Wang@mediatek.com>");
MODULE_DESCRIPTION("MTK Flashlight OCP81375 Driver for itel RS4");
