// SPDX-License-Identifier: GPL-2.0
/*
 * itel RS4 (S666LN) 6.12-lts imgsensor board configuration & host slots
 * for HI5022Q_MIPI_RAW (rear 0x5022) and GC08A8_MIPI_RAW (front 0x08a8).
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/delay.h>
#include <linux/string.h>
#include <linux/i2c.h>

#include "kd_imgsensor.h"
#include "kd_imgsensor_define.h"
#include "kd_imgsensor_errcode.h"
#include "mclk.h"
#include "regulator.h"
#include "gpio.h"
#include "imgsensor_hw.h"
#include "imgsensor_cfg_table.h"
#include "imgsensor_sensor_list.h"
#include "imgsensor_i2c.h"

#ifndef GC08A8_SENSOR_ID
#define GC08A8_SENSOR_ID 0x08A8
#endif
#ifndef SENSOR_DRVNAME_GC08A8_MIPI_RAW
#define SENSOR_DRVNAME_GC08A8_MIPI_RAW "gc08a8_mipi_raw"
#endif

UINT32 HI5022Q_MIPI_RAW_SensorInit(struct SENSOR_FUNCTION_STRUCT **pfFunc);
UINT32 GC08A8_MIPI_RAW_SensorInit(struct SENSOR_FUNCTION_STRUCT **pfFunc);

enum IMGSENSOR_RETURN (*hw_open[IMGSENSOR_HW_ID_MAX_NUM])
	(struct IMGSENSOR_HW_DEVICE **) = {
	imgsensor_hw_mclk_open,
	imgsensor_hw_regulator_open,
	imgsensor_hw_gpio_open
};

/*
 * RS4 camera power topology (from stock S666LN DTBO fragment@1):
 *   cam0 (MAIN, I2C0): vcama/vcamd/vcamio/rst = GPIO pinctrl, mclk = MCLK, vcamaf = optional regulator
 *   cam1 (SUB,  I2C1): vcama/vcamd/vcamio/rst = GPIO pinctrl, mclk = MCLK
 *   cam2 (MAIN2,I2C2): vcama/rst = GPIO pinctrl, mclk = MCLK
 */
struct IMGSENSOR_HW_CFG imgsensor_custom_config[] = {
	{
		IMGSENSOR_SENSOR_IDX_MAIN,
		IMGSENSOR_I2C_DEV_0,
		{
			{IMGSENSOR_HW_PIN_MCLK,  IMGSENSOR_HW_ID_MCLK},
			{IMGSENSOR_HW_PIN_AVDD,  IMGSENSOR_HW_ID_GPIO},
			{IMGSENSOR_HW_PIN_DOVDD, IMGSENSOR_HW_ID_GPIO},
			{IMGSENSOR_HW_PIN_DVDD,  IMGSENSOR_HW_ID_GPIO},
			{IMGSENSOR_HW_PIN_AFVDD, IMGSENSOR_HW_ID_REGULATOR},
			{IMGSENSOR_HW_PIN_RST,   IMGSENSOR_HW_ID_GPIO},
			{IMGSENSOR_HW_PIN_NONE,  IMGSENSOR_HW_ID_NONE},
		},
	},
	{
		IMGSENSOR_SENSOR_IDX_SUB,
		IMGSENSOR_I2C_DEV_1,
		{
			{IMGSENSOR_HW_PIN_MCLK,  IMGSENSOR_HW_ID_MCLK},
			{IMGSENSOR_HW_PIN_AVDD,  IMGSENSOR_HW_ID_GPIO},
			{IMGSENSOR_HW_PIN_DOVDD, IMGSENSOR_HW_ID_GPIO},
			{IMGSENSOR_HW_PIN_DVDD,  IMGSENSOR_HW_ID_GPIO},
			{IMGSENSOR_HW_PIN_RST,   IMGSENSOR_HW_ID_GPIO},
			{IMGSENSOR_HW_PIN_NONE,  IMGSENSOR_HW_ID_NONE},
		},
	},
	{
		IMGSENSOR_SENSOR_IDX_MAIN2,
		IMGSENSOR_I2C_DEV_2,
		{
			{IMGSENSOR_HW_PIN_MCLK,  IMGSENSOR_HW_ID_MCLK},
			{IMGSENSOR_HW_PIN_AVDD,  IMGSENSOR_HW_ID_GPIO},
			{IMGSENSOR_HW_PIN_RST,   IMGSENSOR_HW_ID_GPIO},
			{IMGSENSOR_HW_PIN_NONE,  IMGSENSOR_HW_ID_NONE},
		},
	},
	{IMGSENSOR_SENSOR_IDX_NONE}
};

struct IMGSENSOR_HW_POWER_SEQ platform_power_sequence[] = {
	{NULL}
};

struct IMGSENSOR_HW_POWER_SEQ sensor_power_sequence[] = {
	{
		SENSOR_DRVNAME_HI5022Q_MIPI_RAW,
		{
			{RST, Vol_Low, 10},
			{DOVDD, Vol_1800, 1},
			{AVDD, Vol_2800, 1},
			{DVDD, Vol_1100, 5},
			{AFVDD, Vol_2800, 1},
			{SensorMCLK, Vol_High, 1},
			{RST, Vol_High, 1},
		},
	},
	{
		SENSOR_DRVNAME_GC08A8_MIPI_RAW,
		{
			{RST, Vol_Low, 0},
			{DOVDD, Vol_1800, 1},
			{DVDD, Vol_1200, 1},
			{AVDD, Vol_2800, 1},
			{RST, Vol_High, 1},
			{SensorMCLK, Vol_High, 3},
		},
	},
	{NULL}
};

struct IMGSENSOR_SENSOR_LIST gimgsensor_sensor_list[MAX_NUM_OF_SUPPORT_SENSOR] = {
	{HI5022Q_SENSOR_ID, SENSOR_DRVNAME_HI5022Q_MIPI_RAW, HI5022Q_MIPI_RAW_SensorInit},
	{GC08A8_SENSOR_ID,  SENSOR_DRVNAME_GC08A8_MIPI_RAW,  GC08A8_MIPI_RAW_SensorInit},
	{0, {0}, NULL},
};

/* Dedicated host sections for patch-lts-camera.py (non-zero initialized -> .data) */
u8 rs4_sensor_rodata_slot[0xe000] __aligned(16) = { 1 };
u8 rs4_sensor_data_slot[0x6000] __aligned(16) = { 1 };
u64 rs4_sensor_guard_slot __aligned(8) = 0xdeadbeefcafebabeULL;
u8 rs4_sensor_bss_slot[0x8800] __aligned(16);

static DEFINE_SPINLOCK(rs4_keepalive_lock);
static volatile size_t rs4_keepalive_sz = 0x1482;

/* Keep all kernel symbols imported by RS4 5.10 HI5022Q/GC08A8 present in .symtab & __versions */
noinline __used void rs4_sensor_deps_keepalive(const void *src)
{
	unsigned long flags;
	char stk[64];
	void *p;

	if (likely(rs4_sensor_guard_slot != 0))
		return;

	spin_lock(&rs4_keepalive_lock);
	spin_unlock(&rs4_keepalive_lock);
	spin_lock_irqsave(&rs4_keepalive_lock, flags);
	spin_unlock_irqrestore(&rs4_keepalive_lock, flags);
	udelay(1);
	p = kmalloc(rs4_keepalive_sz, GFP_KERNEL);
	if (p) {
		memcpy(stk, src, rs4_keepalive_sz & 31);
		memset(p, stk[0], rs4_keepalive_sz);
		printk(KERN_INFO "rs4_cam_keepalive %p %p %d %d\n",
			p, imgsensor_i2c_get_device(),
			imgsensor_i2c_read(NULL, NULL, 0, NULL, 0, 0, 0),
			imgsensor_i2c_write(NULL, NULL, 0, 0, 0, 0));
		kfree(p);
	}
}

/* 34,400-byte .text pad with 1,600 pre-allocated .rela.text slots */
noinline __used __aligned(16) void rs4_sensor_graft_area(void)
{
	asm volatile(
		".rept 1600\n\t"
		"bl _printk\n\t"
		".endr\n\t"
		".rept 7000\n\t"
		"nop\n\t"
		".endr\n\t"
		::: "memory"
	);
}

#define RS4_TRAMP_BODY() \
	asm volatile("bl _printk\n\tnop\n\tnop\n\t" ::: "memory")

noinline __used MUINT32 rs4_tramp_hi5022q_open(void) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_hi5022q_get_info(enum MSDK_SCENARIO_ID_ENUM s, MSDK_SENSOR_INFO_STRUCT *i, MSDK_SENSOR_CONFIG_STRUCT *c) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_hi5022q_get_resolution(MSDK_SENSOR_RESOLUTION_INFO_STRUCT *r) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_hi5022q_feature_control(MSDK_SENSOR_FEATURE_ENUM f, MUINT8 *p, MUINT32 *l) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_hi5022q_control(enum MSDK_SCENARIO_ID_ENUM s, MSDK_SENSOR_EXPOSURE_WINDOW_STRUCT *w, MSDK_SENSOR_CONFIG_STRUCT *c) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_hi5022q_close(void) { RS4_TRAMP_BODY(); return 0; }

noinline __used unsigned int rs4_tramp_gc08a8_read_region(struct i2c_client *cl, unsigned int a, unsigned char *d, unsigned int sz) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_gc08a8_open(void) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_gc08a8_get_info(enum MSDK_SCENARIO_ID_ENUM s, MSDK_SENSOR_INFO_STRUCT *i, MSDK_SENSOR_CONFIG_STRUCT *c) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_gc08a8_get_resolution(MSDK_SENSOR_RESOLUTION_INFO_STRUCT *r) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_gc08a8_feature_control(MSDK_SENSOR_FEATURE_ENUM f, MUINT8 *p, MUINT32 *l) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_gc08a8_control(enum MSDK_SCENARIO_ID_ENUM s, MSDK_SENSOR_EXPOSURE_WINDOW_STRUCT *w, MSDK_SENSOR_CONFIG_STRUCT *c) { RS4_TRAMP_BODY(); return 0; }
noinline __used MUINT32 rs4_tramp_gc08a8_close(void) { RS4_TRAMP_BODY(); return 0; }

/* kCFI-typed C entry wrappers registered in SENSOR_FUNCTION_STRUCT & exported to camera_eeprom */
static MUINT32 rs4_hi5022q_open(void) { rs4_sensor_deps_keepalive(NULL); return rs4_tramp_hi5022q_open(); }
static MUINT32 rs4_hi5022q_get_info(enum MSDK_SCENARIO_ID_ENUM s, MSDK_SENSOR_INFO_STRUCT *i, MSDK_SENSOR_CONFIG_STRUCT *c) { return rs4_tramp_hi5022q_get_info(s, i, c); }
static MUINT32 rs4_hi5022q_get_resolution(MSDK_SENSOR_RESOLUTION_INFO_STRUCT *r) { return rs4_tramp_hi5022q_get_resolution(r); }
static MUINT32 rs4_hi5022q_feature_control(MSDK_SENSOR_FEATURE_ENUM f, MUINT8 *p, MUINT32 *l) { return rs4_tramp_hi5022q_feature_control(f, p, l); }
static MUINT32 rs4_hi5022q_control(enum MSDK_SCENARIO_ID_ENUM s, MSDK_SENSOR_EXPOSURE_WINDOW_STRUCT *w, MSDK_SENSOR_CONFIG_STRUCT *c) { return rs4_tramp_hi5022q_control(s, w, c); }
static MUINT32 rs4_hi5022q_close(void) { return rs4_tramp_hi5022q_close(); }

static MUINT32 rs4_gc08a8_open(void) { rs4_sensor_deps_keepalive(NULL); return rs4_tramp_gc08a8_open(); }
static MUINT32 rs4_gc08a8_get_info(enum MSDK_SCENARIO_ID_ENUM s, MSDK_SENSOR_INFO_STRUCT *i, MSDK_SENSOR_CONFIG_STRUCT *c) { return rs4_tramp_gc08a8_get_info(s, i, c); }
static MUINT32 rs4_gc08a8_get_resolution(MSDK_SENSOR_RESOLUTION_INFO_STRUCT *r) { return rs4_tramp_gc08a8_get_resolution(r); }
static MUINT32 rs4_gc08a8_feature_control(MSDK_SENSOR_FEATURE_ENUM f, MUINT8 *p, MUINT32 *l) { return rs4_tramp_gc08a8_feature_control(f, p, l); }
static MUINT32 rs4_gc08a8_control(enum MSDK_SCENARIO_ID_ENUM s, MSDK_SENSOR_EXPOSURE_WINDOW_STRUCT *w, MSDK_SENSOR_CONFIG_STRUCT *c) { return rs4_tramp_gc08a8_control(s, w, c); }
static MUINT32 rs4_gc08a8_close(void) { return rs4_tramp_gc08a8_close(); }

unsigned int gc08a8_read_region(struct i2c_client *client, unsigned int addr,
	unsigned char *data, unsigned int size)
{
	return rs4_tramp_gc08a8_read_region(client, addr, data, size);
}
EXPORT_SYMBOL(gc08a8_read_region);

static struct SENSOR_FUNCTION_STRUCT sensor_func_hi5022q = {
	.SensorOpen = rs4_hi5022q_open,
	.SensorGetInfo = rs4_hi5022q_get_info,
	.SensorGetResolution = rs4_hi5022q_get_resolution,
	.SensorFeatureControl = rs4_hi5022q_feature_control,
	.SensorControl = rs4_hi5022q_control,
	.SensorClose = rs4_hi5022q_close,
};

static struct SENSOR_FUNCTION_STRUCT sensor_func_gc08a8 = {
	.SensorOpen = rs4_gc08a8_open,
	.SensorGetInfo = rs4_gc08a8_get_info,
	.SensorGetResolution = rs4_gc08a8_get_resolution,
	.SensorFeatureControl = rs4_gc08a8_feature_control,
	.SensorControl = rs4_gc08a8_control,
	.SensorClose = rs4_gc08a8_close,
};

UINT32 HI5022Q_MIPI_RAW_SensorInit(struct SENSOR_FUNCTION_STRUCT **pfFunc)
{
	if (pfFunc != NULL)
		*pfFunc = &sensor_func_hi5022q;
	return ERROR_NONE;
}

UINT32 GC08A8_MIPI_RAW_SensorInit(struct SENSOR_FUNCTION_STRUCT **pfFunc)
{
	if (pfFunc != NULL)
		*pfFunc = &sensor_func_gc08a8;
	return ERROR_NONE;
}
