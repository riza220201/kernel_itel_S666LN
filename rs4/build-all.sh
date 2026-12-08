#!/usr/bin/env bash
# rs4/build-all.sh -- everything in one go: the itel RS4 6.12 LTS kernel + all 285 vendor_boot / vendor_dlkm modules,
# from this repository, into the device_itel_S666LN-kernel layout.
#
#   rs4/build-all.sh --work <dir> [--stock-imgsensor <RS4 stock 5.10 imgsensor_isp6s.ko>] [--python <python3 with pyelftools>] [--jobs N]
#
#   <dir>/kleaf       Kleaf workspace (rs4/fetch-workspace.sh, ~27 GB)        <dir>/neutron   the compiler
#   <dir>/mtk/kernel  MediaTek module workspace (rs4/setup-modules-ws.sh)      <dir>/package   the result
# Needs: repo, git, curl, zstd, dpkg-deb, python3 (+ pyelftools for the camera graft), kmod (depmod), ~60 GB.
# Steps that are already done (workspace, compiler, module workspace) are skipped on a re-run.
set -euo pipefail
R="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
die() { echo "ERROR: $*" >&2; exit 1; }
WORK=""; STOCK=(); PY=(); JOBS=64
while [[ $# -gt 0 ]]; do
  case "$1" in --work) WORK="$2"; shift ;; --stock-imgsensor) STOCK=(--stock-imgsensor "$2"); shift ;;
    --python) PY=(--python "$2"); shift ;; --jobs) JOBS="$2"; shift ;; *) die "unknown: $1" ;; esac; shift
done
[[ -n "$WORK" ]] || die "usage: rs4/build-all.sh --work <dir> [--stock-imgsensor <ko>] [--jobs N]"
mkdir -p "$WORK"; WORK="$(readlink -f "$WORK")"
[[ -x "$WORK/kleaf/tools/bazel" ]] || "$R/fetch-workspace.sh" --ws "$WORK/kleaf"
[[ -x "$WORK/neutron/bin/clang" ]] || "$R/fetch-neutron.sh" --kws "$WORK/kleaf" --out "$WORK/neutron"
"$R/build-kernel.sh" --ws "$WORK/kleaf" --clang "$WORK/neutron" --jobs "$JOBS" --out "$WORK/kernel-out"
[[ -f "$WORK/mtk/kernel/out/rs4/KERNEL_OBJ/build.config" ]] || "$R/setup-modules-ws.sh" --kws "$WORK/kleaf" --mws "$WORK/mtk"
"$R/build-modules.sh" --mws "$WORK/mtk/kernel" --jobs "$JOBS"
"$R/assemble.sh" --kernel-out "$WORK/kernel-out" --mws "$WORK/mtk/kernel" --out "$WORK/package" "${STOCK[@]}" "${PY[@]}"
