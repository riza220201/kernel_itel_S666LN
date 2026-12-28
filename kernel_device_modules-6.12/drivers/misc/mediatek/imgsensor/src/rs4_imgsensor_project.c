// SPDX-License-Identifier: GPL-2.0
/*
 * itel RS4 (S666LN) 6.12-lts imgsensor board configuration: power topology, power sequences and the sensor list
 * (HI5022Q_MIPI_RAW, rear, 0x5022; GC08A8_MIPI_RAW, front, 0x08a8). The sensor drivers are in rs4/.
 */

#include <linux/kernel.h>
#include <linux/module.h>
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
