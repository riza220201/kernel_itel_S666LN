#!/usr/bin/env bash
# rs4/build-modules.sh -- build MediaTek's mgk_64_k612 device modules (the RS4's vendor_boot + vendor_dlkm sources) from
# THIS tree, in the workspace made by rs4/setup-modules-ws.sh. Mode "ack": base kernel = //common-6.12:kernel_aarch64
# (= this tree, aliased as kernel_aarch64_debug in BUILD.bazel). Output: <mws>/out/rs4/KLEAF_OBJ/dist/.
#
#   rs4/build-modules.sh --mws <module workspace> [--clang <dir>] [--jobs N]
#
#   --clang  the compiler of rs4/build-kernel.sh (rs4/fetch-neutron.sh); default: the workspace's clang-r536225.
#            The shipped set is built with Neutron, like the kernel.
#
# MediaTek's own kernel_device_modules-6.12/build.sh first builds ${PROJECT}_kernel_aarch64.${MODE}, which mgk.bzl does
# not define for "ack"; the two remaining steps (modules_install, dist) run here, with the same arguments.
set -o pipefail   # no -u: MediaTek's build.config expands unset variables (GKI_BUILD_CONFIG, ...)
die() { echo "ERROR: $*" >&2; exit 1; }
MWS=""; JOBS=64; CLANG=""
while [[ $# -gt 0 ]]; do case "$1" in --mws) MWS="$2"; shift ;; --jobs) JOBS="$2"; shift ;; --clang) CLANG="$2"; shift ;; *) die "unknown: $1" ;; esac; shift; done
[[ -n "$MWS" && -x "$MWS/tools/bazel" && -f "$MWS/out/rs4/KERNEL_OBJ/build.config" ]] || die "usage: --mws <workspace from rs4/setup-modules-ws.sh>"
if [[ -n "$CLANG" ]]; then
  CLANG="$(readlink -f "$CLANG")"
  for t in bin/clang bin/ld.lld; do [[ -x "$CLANG/$t" ]] || die "--clang $CLANG has no $t"; done
  # As in build-kernel.sh: rustc's LLVM differs from a custom clang's, so Rust inline helpers would not link. The
  # modules' base kernel is this tree too; the file is put back on exit.
  GKIDEF="$(readlink -f "$MWS/common-6.12")/arch/arm64/configs/gki_defconfig"; BK="$(mktemp)"; cp -p "$GKIDEF" "$BK"
  trap 'cp -p "$BK" "$GKIDEF"; rm -f "$BK"' EXIT
  sed -i '/^CONFIG_RUST_INLINE_HELPERS=y$/d' "$GKIDEF"
fi
cd "$MWS" || exit 2
export DEVICE_MODULES_DIR="kernel_device_modules-6.12"
export BUILD_CONFIG="out/rs4/KERNEL_OBJ/build.config"
export OUT_DIR="out/rs4/KLEAF_OBJ" DIST_DIR="out/rs4/KLEAF_OBJ/dist"
export DEFCONFIG_OVERLAYS="entry_level.config rs4_mt6789_overlay.config"
export PROJECT="mgk_64_k612" ARCH="arm64" MODE="ack"
# NEVER --ignore_dev_dependency: it silently disables every local_path_override.
export SANDBOX_ARGS="--allow_yanked_versions=all --check_direct_dependencies=off --keep_going"
echo "START $(date -u +%FT%TZ)  common-6.12 -> $(readlink -f common-6.12)"
set -e
source "${DEVICE_MODULES_DIR}/kernel/kleaf/_setup_env.sh"
# _setup_env.sh sets KERNEL_VERSION=kernel-6.12; MediaTek's mgk_extension.bzl reads the toolchain constants
# (CLANG_VERSION, KMI_GENERATION) from "//" + $KERNEL_VERSION + ":build.config.constants": point it at this tree.
export KERNEL_VERSION=common-6.12
set +e
build_scope=internal; [[ -d "vendor/mediatek/tests/kernel" ]] || build_scope=customer
KLEAF_OUT=("--output_root=${OUT_DIR}" "--output_base=${OUT_DIR}/bazel/output_user_root/output_base")
KLEAF_ARGS=(${DEBUG_ARGS:-} ${SANDBOX_ARGS} --config=stamp --repo_manifest="${ROOT_DIR}/${DEVICE_MODULES_DIR}/fake_manifest.xml"
  --experimental_writable_outputs --allow_ddk_unsafe_headers=1 --workaround_btrfs_b292212788
  "--//build/bazel_mgk_rules:kernel_version=${KERNEL_VERSION_NUM}" --experimental_optimize_ddk_config_actions
  "--user_ddk_unsafe_headers=//${DEVICE_MODULES_DIR}:mtk_use_gki_unsafe_headers" "--jobs=${JOBS}")
[[ -z "$CLANG" ]] || KLEAF_ARGS+=("--user_clang_toolchain=$CLANG")
tools/bazel "${KLEAF_OUT[@]}" build "${KLEAF_ARGS[@]}" "//${DEVICE_MODULES_DIR}:${PROJECT}_${build_scope}_modules_install.${MODE}"
rc=$?
if [[ $rc -eq 0 ]]; then
  tools/bazel "${KLEAF_OUT[@]}" run "${KLEAF_ARGS[@]}" --nokmi_symbol_list_violations_check \
    "//${DEVICE_MODULES_DIR}:${PROJECT}_${build_scope}_dist.${MODE}" -- "--dist_dir=${OUT_DIR}/dist"
  rc=$?
fi
echo "BUILD_RC=$rc $(date -u +%FT%TZ)  modules in dist: $(find "${OUT_DIR}/dist" -name '*.ko' 2>/dev/null | wc -l)"
exit $rc
