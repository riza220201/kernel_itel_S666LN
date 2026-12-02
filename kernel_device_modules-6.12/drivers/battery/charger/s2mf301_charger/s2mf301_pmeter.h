/*
 * s2mf301_pmeter.h - Header of S2MF301 Powermeter Driver
 *
 * Copyright (C) 2022 Samsung Electronics Co.Ltd
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

#ifndef S2MF301_PMETER_H
#define S2MF301_PMETER_H
#include <linux/mfd/slsi/s2mf301/s2mf301.h>
#include <linux/platform_device.h>
#include <linux/irq.h>
#include <linux/interrupt.h>
#include <linux/power_supply.h>
#include <linux/version.h>
#include <linux/pm_wakeup.h>
#include <linux/time64.h>
#include "../../common/sec_charging_common.h"
#include <linux/muic/slsi/s2mf301/s2mf301-muic.h>

#define IS_INVALID_CODE(x)	(x > 2450)

#define IS_VCHGIN_IN(x)		(x >= 2000)
#define IS_VBUS_LOW(x)		(x < 4000)


/* GPADC Table */
/* Vadc table */
#define PM_VWATER		(100)
#define IS_VGPADC_OPEN(x)	(x >= 0 && x < PM_VWATER)
#define IS_VGPADC_WATER(x)	(x >= PM_VWATER)
#define IS_VGPADC_VBUS_SHORT(x)	(x >= 500)
#define IS_VGPADC_GND(x)	(x < 100)

/* Radc table */
#define PM_RWATER		(1500)
#define IS_RGPADC_WATER(x)	((x >= 1) && (x <= PM_RWATER))
#define IS_RGPADC_OPEN(x)	(x > 5000)
#define IS_RGPADC_GND(x)	(x <= 50)
/* pull-down
 * uct100 : 0 ohm
 * uct300 : 200 kohm
 */
#define IS_RGPADC_FACWATER(x)	(x <= 200)

/* Water Detection Sensitivity */
#define PM_WATER_DET_CNT_LOOP		(5)
#define PM_SOURCE_WATER_DET_CNT_LOOP		(3)
#define PM_WATER_DET_CNT_SEN_LOW	(2)
#define PM_WATER_DET_CNT_SEN_MIDDLE	(3)
#define PM_WATER_DET_CNT_SEN_HIGH	(5)
#define PM_SOURCE_WATER_CNT		(1)

#define PM_WATER_WORK_RESUME_ITV	(3000)	/* 3sec */

#define DEV_DRV_VERSION			(0x33)

#define MAX_BUF_SIZE					(256) /* For qc solution build */

#define S2MF301_PM_ADC_ENABLE_MASK	(0x01)
#define S2MF301_PM_RID_ATTACH_MASK (1 << 5)
#define S2MF301_PM_RID_DETACH_MASK (1 << 4)
#define S2MF301_PM_RID_ATTACH_DETACH_MASK (S2MF301_PM_RID_ATTACH_MASK | S2MF301_PM_RID_DETACH_MASK)

#define S2MF301_PM_RID_STATUS_MASK	(S2MF301_PM_RID_STATUS_255K |\
		S2MF301_PM_RID_STATUS_56K |\
		S2MF301_PM_RID_STATUS_301K |\
		S2MF301_PM_RID_STATUS_523K |\
		S2MF301_PM_RID_STATUS_619K)
#define S2MF301_PM_RID_STATUS_0K	(0x01 << 7)
#define S2MF301_PM_RID_STATUS_56K	(0x01 << 6)
#define S2MF301_PM_RID_STATUS_255K	(0x01 << 5)
#define S2MF301_PM_RID_STATUS_301K	(0x01 << 4)
#define S2MF301_PM_RID_STATUS_523K	(0x01 << 3)
#define S2MF301_PM_RID_STATUS_619K	(0x01 << 2)
#define S2MF301_PM_RID_STATUS_1M	(0x01 << 1)
#define S2MF301_PM_RID_STATUS_WAKEUP	(0x01 << 0)

#define S2MF301_REG_PM_WET_EN1_GPADC1		(0x1 << 3)
#define S2MF301_REG_PM_WET_EN2_GPADC2		(0x1 << 7)

struct s2mf301_pmeter_data {
	struct i2c_client *i2c;
	struct device *dev;
	struct s2mf301_platform_data *s2mf301_pdata;

	int irq_vchgin;
	int irq_comp1;
	int irq_comp2;
	int irq_water_status1;
	int irq_water_status2;
	int irq_gpadc1up;
	int irq_gpadc2up;
	int irq_vcc1up;
	int irq_vcc2up;
	int irq_rid_attach;
	int irq_rid_detach;
	int irq_ichgin_th;

	int water_adc_mode;
	int cc_hiccup;

	struct power_supply	*psy_pm;
	struct power_supply_desc psy_pm_desc;

	struct mutex		pmeter_mutex;
	struct s2mf301_muic_data *muic_data;
#if IS_ENABLED(CONFIG_S2MF301_TYPEC_WATER)
	struct s2mf301_water_data *water;
	struct s2mf301_dev *s2mf301;
#endif
};

#if IS_ENABLED(CONFIG_S2MF301_TYPEC_WATER)
extern void *s2mf301_pm_water_init(struct s2mf301_water_data *water);
extern void s2mf301_pm_water_irq_init(struct s2mf301_water_data *water);
#endif
#endif /*S2MF301_PMETER_H*/
