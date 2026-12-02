/* SPDX-License-Identifier: GPL-2.0 */
/*
 * itel RS4 (S666LN) port of the FocalTech zero-flash driver: FT8057S TDDI over SPI, kernel 6.12.
 * Values read from the RS4's stock 5.10 driver (Transsion focaltech_ft8057s_spi, "FocalTech V4.0 20221121")
 * and its device tree (spi0@1100a000/touch@0, /touch supplier-resolution-0 = <8>).
 */
#ifndef __FOCALTECH_RS4_H__
#define __FOCALTECH_RS4_H__

#include <linux/pm_wakeup.h>

/* Motorola's <linux/mmi_wake_lock.h>, with the kernel's own wakeup-source API */
#define PM_WAKEUP_REGISTER(dev, ws, name)	((ws) = wakeup_source_register((dev), (name)))
#define PM_WAKEUP_UNREGISTER(ws)		wakeup_source_unregister(ws)
#define PM_WAKEUP_EVENT(ws, ms)			__pm_wakeup_event((ws), (ms))

#ifdef FTS_RS4
/* firmware: "" + FTS_MODULE_NAME ("ft8057s_dpt_fw") + ".bin" = the stock /vendor/firmware/ft8057s_dpt_fw.bin */
/* stock input device name (Transsion created it as "mtk-tpd") */
#define FTS_RS4_INPUT_NAME	"mtk-tpd"
/*
 * Coordinates in 1/8 pixel (stock: display-coords 5759 x 12895 = 720*8-1 x 1612*8-1). For a touch packet
 * (buf[1] <= 0x0F) the stock decoder takes 3 fractional bits per axis from the pressure byte:
 *   x = ((XH & 0x0F) << 11) | (XL << 3) | ((PRE >> 4) & 7)
 *   y = ((YH & 0x0F) << 11) | (YL << 3) | (PRE & 7)
 * and reports pressure as a constant 0x3F.
 */
#define FTS_RS4_HIRES_SHIFT	3
#endif

#endif /* __FOCALTECH_RS4_H__ */
