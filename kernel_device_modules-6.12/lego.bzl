
# SPDX-License-Identifier: GPL-2.0
# COPYRIGHT(C) 2025 Samsung Electronics Co., Ltd. All Right Reserved.

_samsung_a17_lego_module_list_first = [

]

_samsung_a17_lego_module_list_second = [
"drivers/input/input_boost/input_booster_lkm.ko"
]

_samsung_a17_lego_module_list = [
"drivers/battery/battery_auth/ds28e30/sec-auth-ds28e30.ko",
"drivers/battery/battery_auth/sle956681/sec-auth-sle956681.ko",
"drivers/battery/charger/s2mf301_charger/s2mf301_charger.ko",
"drivers/battery/charger/s2mf301_charger/s2mf301_pmeter.ko",
"drivers/battery/charger/sm5461_charger/sm5461-charger.ko",
"drivers/battery/common/sb_wireless.ko",
"drivers/battery/common/sec-battery.ko",
"drivers/battery/common/sec-direct-charger.ko",
"drivers/battery/common/sec-pd.ko",
"drivers/battery/core/sb-core.ko",
"drivers/battery/fuelgauge/s2mf301_fuelgauge/s2mf301_fuelgauge.ko",
"drivers/gpu/drm/samsung/panel/mcd-panel.ko",
"drivers/gpu/drm/samsung/panel/oled_common/usdm-panel-oled-common.ko",
"drivers/input/sec_input/sec_common_fn.ko",
"drivers/input/sec_input/sec_input_notifier.ko",
"drivers/input/touchscreen/focaltech/ft3519/focaltech_ts_ft3519.ko",
"drivers/input/touchscreen/zinitix/zt7650m/zt7650m_ts.ko",
"drivers/knox/hdm/hdm.ko",
"drivers/knox/kg/kg_drv.ko",
"drivers/knox/kzt/kzt.ko",
"drivers/knox/ngksm/ngksm.ko",
"drivers/mfd/slsi/s2mf301/mfd_s2mf301.ko",
"drivers/misc/mediatek/cam_buckboost/cam_bb_max77816.ko",
"drivers/mstdrv/mstdrv.ko",
"drivers/muic/common/common_muic.ko",
"drivers/muic/slsi/platform/muic_platform.ko",
"drivers/muic/slsi/s2mf301/muic_s2mf301.ko",
"drivers/muic/slsi/s2mf301/top_s2mf301.ko",
"drivers/nfc/lsi/nfc_slsi_sec.ko",
"drivers/nfc/snvm/snvm.ko",
"drivers/regulator/s2mpb03/s2mpb03.ko",
"drivers/samsung/pm/sec_thermistor/sec_thermistor.ko",
"drivers/sec_panel_notifier_v2/sec_panel_notifier_v2.ko",
"drivers/sensorhub/shub.ko",
"drivers/sensorhub/utility/sensor_core.ko",
"drivers/sensors/sx9385/sx9385.ko",
"drivers/staging/android/switch/sec_switch_class.ko",
"drivers/sti/abc/abc.ko",
"drivers/sti/abc/abc_hub.ko",
"drivers/usb/common/vbus_notifier/vbus_notifier.ko",
"drivers/usb/typec/common/pdic_notifier_module.ko",
"drivers/usb/typec/manager/if_cb_manager.ko",
"drivers/usb/typec/manager/usb_typec_manager.ko",
"drivers/usb/typec/slsi/common/s2m_pdic_notifier_module.ko",
"drivers/usb/typec/slsi/s2mf301/pdic_s2mf301.ko",
"drivers/vibrator/common/sec_vibrator.ko",
"drivers/vibrator/common/vib_info/vibrator_vib_info.ko",
"drivers/vibrator/dc/dc_vibrator.ko"
]

_samsung_a17_lego_dtbo_list = [
"a17_eur_open_beni_6.12_w00_r03.dtbo",
"a17_eur_open_beni_6.12_w00_r02.dtbo",
"a17_eur_open_beni_6.12_w00_r01.dtbo",
"a17_eur_open_beni_6.12_w00_r00.dtbo"
]
lego_model = 'a17'
# itel RS4: empty lego lists (Samsung A17 device layer not used)
lego_module_list_first = []
lego_module_list_second = []
lego_module_list = []
lego_dtbo_list = []
