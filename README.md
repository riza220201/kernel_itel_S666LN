# kernel_itel_S666LN

Linux **6.12.119 LTS** (`android16-6.12-lts`, `KMI_GENERATION=7`) kernel and MediaTek/device
module sources for the **itel RS4 (`S666LN`, MediaTek Helio G99 / `MT6789`)**, branch
**`seventeen`** (Android 17 / PixelOS 17).

- **Default branch (`seventeen`):** `6.12.119-Ujang-X-Hinojoburi` vanilla GKI kernel tree
  plus the complete MediaTek and RS4 6.12 out-of-tree module sources.
- **Legacy branch (`lineage-20.0`):** `5.10.260` GKI source retained untouched for Android 16
  ROM trees.

This repository carries the **vanilla** kernel and GPL module sources only (no KernelSU / SusFS
modifications).

## Base Kernel & In-Tree Patches

- **Upstream base:** Android Common Kernel `android16-6.12-lts` commit `2b5d34ceceb6`
  (`Linux 6.12.119`, `KMI_GENERATION=7`).
- **Config:** `arch/arm64/configs/s666ln_defconfig` (`gki_defconfig` + `rs4_vanilla_defconfig`
  + `CONFIG_LOCALVERSION="-Ujang-X-Hinojoburi"`, non-LTO `CONFIG_LTO_NONE=y`).
- **KMI-preserving in-tree patch set (10 patches):**
  - GKI module export protection adjustment for vendor modules and Clang DWARF CRC fix for
    `net_ns_type_operations`.
  - **BORE 7.0.1r2** burst-oriented EEVDF scheduler (per-task state packed in `task_struct`
    `ANDROID_KABI_RESERVE` slots).
  - Mainline **`ntsync`** (`/dev/ntsync`).
  - **Reflex 0.4.0** cpufreq governor (`CONFIG_CPU_FREQ_GOV_REFLEX=y`, selectable at runtime).
  - **`s666ln_balance`** boot boost, touch floor, and screen-off cap via `freq_qos`.
  - **ADIOS 4.0.0-rc1** I/O scheduler (compiled in; default stays `mq-deadline`).
  - **Kcompressd 0.5** (`CONFIG_KCOMPRESSD=y`) and **le9uo 1.15** (compiled in dormant).
  - **BBRv3** TCP congestion control (`CONFIG_DEFAULT_BBR=y`, default qdisc `fq`, CAKE and
    TTL/HL netfilter targets enabled).

## Out-of-Tree MediaTek & RS4 Module Sources

Alongside the Linux 6.12.119 root tree, this branch includes the MediaTek `MT6789` and itel RS4
6.12 module sources built via Kleaf (`mgk_64_k612`, `MODE=ack`):

| Path | Contents |
|---|---|
| `kernel_device_modules-6.12/` | MediaTek `MT6789` 6.12 device modules and RS4 hardware ports |
| `kernel_device_modules-6.12/kernel/configs/rs4_mt6789_overlay.config` | RS4 `MT6789` Kconfig overlay |
| `vendor/mediatek/kernel_modules/` | MediaTek connectivity (WMT/WLAN/BT/GPS/FM), Mali GPU (`a16w_jm`), `mtkcam`, and `met_drv_v3` |
| `build/bazel_mgk_rules/` | MediaTek Kleaf Bazel rules shimmed for ACK 6.12.119 (`ack` mode) |

Key RS4 hardware ports included in `kernel_device_modules-6.12/` and
`vendor/mediatek/kernel_modules/`:

- **Display & Touch:** `panel-itel-ft8057s-dpt-ctc-vdo-120hz` DSI panel driver and FocalTech
  `FT8057S` SPI zero-flash touchscreen driver (`focaltech_ft8057s_rs4`, DT2W `KEY_WAKEUP`).
- **Audio:** `mt6789-mt6366` + `mt6358-accdet` wired to the FourSemi `FS1599` v4.1.2.1 stereo
  speaker amplifier (`snd-soc-fs1599`).
- **Biometrics & TEE:** Trustonic Kinibi 510a (`drivers/tee/gud/510`) ported to Linux 6.12,
  `rs4_tee_sched` worker-thread scheduling helper, and Transsion `tran_fp_v2` fingerprint driver.
- **Power, Battery & Charging:** Southchip `sc8950` and `sc8548_charger` drivers, RS4 4947 mAh
  GM3.0 fuel-gauge tables, and `mtk_battery` / `mtk-battery-manager` adjustments.
- **Modem & Storage:** Pre-LK2 `ccci_util` 24-byte `hdr_tbl_inf` and 5-slot `kcfg_setting`
  formatting (`ccmni` netdevs), `log_store` pre-LK2 guard, and MediaTek `mtk-mmc`.
- **Graphics, Video & Camera:** `MT6789` 45-OPP GPU frequency table (up to 1100 MHz with AVS),
  Mali `a16w_jm` `kbdev->v1` null guard, `mtk-vcodec` encoder VSI/codec-ID alignment, OCP81375
  dual-channel flashlight driver (`flashlights-ocp81375`), `camera_eeprom` 4-arg UAPI + RS4
  `cam_cal_list`, and `imgsensor_isp6s` RS4 GPIO LDO / host ABI (`rs4_imgsensor_project.c`).

> **Note on camera sensor routines:** `kernel_device_modules-6.12/` contains the complete GPL
> host and EEPROM C sources for `imgsensor_isp6s.ko` and `camera_eeprom.ko`. The prebuilt
> `imgsensor_isp6s.ko` shipped in `device_itel_S666LN-kernel` additionally binary-grafts the RS4
> 5.10 `hi5022q_mipi_raw` and `gc08a8_mipi_raw` sensor routines, for which no vendor C source was
> released.

Each out-of-tree subdirectory (`kernel_device_modules-6.12/`, `vendor/`, `build/`) carries an
empty `.find-ignore` marker so Android's Soong/Kati finder ignores legacy MediaTek `Android.mk`
files while keeping the Linux 6.12 root visible to `generated_kernel_includes`.

## Building

### Userspace Kernel Headers (Android ROM Trees)

Android builds sync this repository to `kernel/itel/S666LN` and generate userspace UAPI headers
using Clang/LLVM:

```bash
make -C kernel/itel/S666LN O=out/headers ARCH=arm64 LLVM=1 LLVM_IAS=1 headers_install
```

To generate the full vanilla `.config`:

```bash
make -C kernel/itel/S666LN O=out/kernel ARCH=arm64 LLVM=1 LLVM_IAS=1 s666ln_defconfig
```

### Full KMI-Gated Kernel & Modules (Kleaf)

The shipping `Image.gz`, `vmlinux.symvers`, signed `zram.ko` / `zsmalloc.ko`, and the 188
`vendor_boot` + 97 `vendor_dlkm` modules are built with AOSP Kleaf (`//common:kernel_aarch64_dist`
with `rs4_vanilla_defconfig`, and MediaTek `mgk_64_k612` `MODE=ack` against this tree) and
imported into `device_itel_S666LN-kernel` (`seventeen`) after passing KMI symbol/CRC gating.

## License

GPL-2.0-only (see `COPYING` and `LICENSES/`).
