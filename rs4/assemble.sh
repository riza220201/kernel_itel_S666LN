#!/usr/bin/env bash
# rs4/assemble.sh -- turn the outputs of rs4/build-kernel.sh and rs4/build-modules.sh into the kernel-package layout of
# github.com/riza220201/device_itel_S666LN-kernel (prebuilt/ + modules/vendor_boot + modules/vendor_dlkm), gated.
#
#   rs4/assemble.sh --kernel-out <rs4/build-kernel.sh --out> --mws <module workspace root, e.g. <dir>/kernel>
#                   --out <package dir> [--stock-imgsensor <RS4 stock 5.10 imgsensor_isp6s.ko>] [--python <python3>]
#
# Module sources, per name in rs4/sets/<partition>.list:
#   zram.ko, zsmalloc.ko   --kernel-out, as built (signed by THAT build: MODULE_SIG_PROTECT refuses them with any other
#                          kernel, so they always ship with the same build's Image.gz)
#   MediaTek modules       <mws>/out/rs4/KLEAF_OBJ/dist, then llvm-strip --strip-debug (the dist keeps DWARF)
#   in-tree modules        MediaTek's base kernel target (bazel-bin/kernel_device_modules-6.12/mgk_64_k612.ack), stripped
# imgsensor_isp6s.ko: the RS4's hi5022q / gc08a8 sensor code has no released C source; with --stock-imgsensor the stock
# 5.10 module's routines are grafted in (rs4/patch-lts-camera.py, needs pyelftools). Without it the source-built module
# ships and the RS4 cameras will not probe.
# modules.load(.recovery) come from rs4/sets; modules.dep/alias/softdep are regenerated with depmod (kmod) in Android's
# flat form (/lib/modules/<name>.ko, no comment lines). Then rs4/kmi-gate.py: vendor_boot against the kernel,
# vendor_dlkm against the kernel + vendor_boot.
set -euo pipefail
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"; R="$SRC/rs4"
die() { echo "ERROR: $*" >&2; exit 1; }
KOUT=""; MWS=""; OUT=""; STOCK=""; PY=python3
while [[ $# -gt 0 ]]; do
  case "$1" in --kernel-out) KOUT="$2"; shift ;; --mws) MWS="$2"; shift ;; --out) OUT="$2"; shift ;;
    --stock-imgsensor) STOCK="$2"; shift ;; --python) PY="$2"; shift ;; *) die "unknown: $1" ;; esac; shift
done
[[ -n "$KOUT" && -n "$MWS" && -n "$OUT" ]] || die "usage: --kernel-out <dir> --mws <dir> --out <dir> [--stock-imgsensor <ko>]"
for f in Image.gz vmlinux.symvers kernel.config zram.ko zsmalloc.ko; do [[ -f "$KOUT/$f" ]] || die "no $KOUT/$f"; done
DIST="$MWS/out/rs4/KLEAF_OBJ/dist"; [[ -d "$DIST" ]] || die "no $DIST (run rs4/build-modules.sh)"
INTREE=""
for bb in "$MWS/out/rs4/KLEAF_OBJ/bazel/output_user_root/output_base/execroot/_main/bazel-out"/*/bin; do
  [[ -d "$bb/kernel_device_modules-6.12/mgk_64_k612.ack" ]] && { INTREE="$bb/kernel_device_modules-6.12/mgk_64_k612.ack"; break; }
done
[[ -n "$INTREE" ]] || die "no bazel-out/*/bin/kernel_device_modules-6.12/mgk_64_k612.ack under $MWS (run rs4/build-modules.sh)"
STRIP="$MWS/prebuilts/clang/host/linux-x86/clang-r536225/bin/llvm-strip"; [[ -x "$STRIP" ]] || die "no $STRIP"
DEPMOD="$(command -v depmod || ls /usr/sbin/depmod /sbin/depmod 2>/dev/null | head -1)"; [[ -n "$DEPMOD" ]] || die "no depmod (kmod)"
# (|| true: grep -m1 ends the pipe early and SIGPIPE + pipefail would end the script silently under set -e)
REL="$(zcat "$KOUT/Image.gz" | strings -a | grep -a -m1 -oE 'Linux version 6\.12\.[0-9]+-[^ ]+' | awk '{print $3}' || true)"
[[ -n "$REL" ]] || die "no Linux version banner in $KOUT/Image.gz"
case "$REL" in *Z|*ksu*|*KSU*) die "$REL looks like a root build; the package ships vanilla" ;; esac
MODVER="$(strings -a "$DIST"/*/*/*.ko 2>/dev/null | grep -m1 -oE '^vermagic=[^ ]+' | cut -d= -f2 || true)"
echo "== kernel $REL   modules vermagic ${MODVER:-?}"

rm -rf "$OUT/prebuilt" "$OUT/modules/vendor_boot" "$OUT/modules/vendor_dlkm"
mkdir -p "$OUT/prebuilt" "$OUT/modules/vendor_boot" "$OUT/modules/vendor_dlkm"
declare -A DISTP INTP
while IFS= read -r p; do b=$(basename "$p"); [[ -n "${DISTP[$b]:-}" ]] && DISTP[$b]="DUP" || DISTP[$b]="$p"; done < <(find "$DIST" -name '*.ko')
while IFS= read -r p; do b=$(basename "$p"); [[ -n "${INTP[$b]:-}" ]] || INTP[$b]="$p"; done < <(find -L "$INTREE" -name '*.ko' -not -path '*/unstripped/*')
tally() { echo "   $1: kernel-out $2, dist $3, in-tree $4"; }
for part in vendor_boot vendor_dlkm; do
  D="$OUT/modules/$part"; nk=0; nd=0; ni=0
  while IFS= read -r m; do
    [[ -z "$m" ]] && continue
    if [[ "$m" == zram.ko || "$m" == zsmalloc.ko ]]; then cp "$KOUT/$m" "$D/$m"; nk=$((nk+1))
    elif [[ -n "${DISTP[$m]:-}" && "${DISTP[$m]}" != DUP ]]; then "$STRIP" --strip-debug -o "$D/$m" "${DISTP[$m]}"; nd=$((nd+1))
    elif [[ -n "${INTP[$m]:-}" ]]; then "$STRIP" --strip-debug -o "$D/$m" "${INTP[$m]}"; ni=$((ni+1))
    else die "$part/$m: not in dist (${DISTP[$m]:-absent}) nor in $INTREE"; fi
  done < "$R/sets/$part.list"
  tally "$part" $nk $nd $ni
done
if [[ -n "$STOCK" ]]; then
  "$PY" "$R/patch-lts-camera.py" "$STOCK" "$OUT/modules/vendor_dlkm/imgsensor_isp6s.ko" "$OUT/.imgsensor.grafted" \
    && mv -f "$OUT/.imgsensor.grafted" "$OUT/modules/vendor_dlkm/imgsensor_isp6s.ko" || die "camera graft failed"
  echo "   imgsensor_isp6s.ko: RS4 5.10 sensor routines grafted"
else
  echo "   ⚠ no --stock-imgsensor: imgsensor_isp6s.ko ships without the RS4 sensor routines (cameras will not probe)"
fi
cp "$R/sets/vendor_boot.load" "$OUT/modules/vendor_boot/modules.load"
cp "$R/sets/vendor_boot.load.recovery" "$OUT/modules/vendor_boot/modules.load.recovery"
cp "$R/sets/vendor_dlkm.load" "$OUT/modules/vendor_dlkm/modules.load"
W="$(mktemp -d)"; trap 'rm -rf "$W"' EXIT
for part in vendor_boot vendor_dlkm; do
  V="$W/$part/lib/modules/$REL"; mkdir -p "$V"; cp "$OUT/modules/$part"/*.ko "$V/"
  "$DEPMOD" -b "$W/$part" "$REL" 2>/dev/null
  # As the package has always carried them: vendor_boot = /lib/modules/ paths + alias/softdep; vendor_dlkm =
  # /vendor/lib/modules/ paths with alias/softdep EMPTY (the ROM build regenerates its own).
  if [[ "$part" == vendor_boot ]]; then pre=/lib/modules/; else pre=/vendor/lib/modules/; fi
  sed -E "s#(^| )([^ :]+\.ko)#\1${pre}\2#g" "$V/modules.dep" | grep -v '^#' > "$OUT/modules/$part/modules.dep" || true
  if [[ "$part" == vendor_boot ]]; then
    for f in modules.alias modules.softdep; do
      sed -E "s#(^| )([^ :]+\.ko)#\1${pre}\2#g" "$V/$f" | grep -v '^#' > "$OUT/modules/$part/$f" || true
    done
  else
    : > "$OUT/modules/$part/modules.alias"; : > "$OUT/modules/$part/modules.softdep"
  fi
done
cp "$KOUT/Image.gz" "$KOUT/vmlinux.symvers" "$KOUT/kernel.config" "$OUT/prebuilt/"
echo "== KMI gate"
"$PY" "$R/kmi-gate.py" "$OUT/prebuilt/vmlinux.symvers" "$OUT/modules/vendor_boot" --release "${REL%%-*}-"
"$PY" "$R/kmi-gate.py" "$OUT/prebuilt/vmlinux.symvers" "$OUT/modules/vendor_dlkm" --loaded "$OUT/modules/vendor_boot" --release "${REL%%-*}-"
COMMIT="$(git -C "$SRC" rev-parse HEAD 2>/dev/null || echo unknown)"
{
  echo "variant:   vanilla"
  echo "source:    github.com/riza220201/kernel_itel_S666LN @ $COMMIT (rs4/build-kernel.sh, rs4/build-modules.sh, rs4/assemble.sh)"
  echo "kernel:    $(zcat "$OUT/prebuilt/Image.gz" | strings -a | grep -a -m1 'Linux version 6\.12\.' || true)"
  echo "imported:  $(date -u '+%F %T') UTC"
  echo "sha256:"
  (cd "$OUT/prebuilt" && sha256sum Image.gz vmlinux.symvers kernel.config | sed 's/^/  /')
  (cd "$OUT/modules" && sha256sum vendor_dlkm/zram.ko vendor_dlkm/zsmalloc.ko | sed 's/^/  /')
} > "$OUT/prebuilt/IMPORTED"
echo "== done: $OUT  ($(ls "$OUT/modules/vendor_boot"/*.ko | wc -l) vendor_boot + $(ls "$OUT/modules/vendor_dlkm"/*.ko | wc -l) vendor_dlkm)"
