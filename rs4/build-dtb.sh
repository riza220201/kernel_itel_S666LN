#!/usr/bin/env bash
# rs4/build-dtb.sh -- the itel RS4's device trees from source, in the layout of device_itel_S666LN-kernel:
#   <out>/dtb/mt6789.dtb   base tree for vendor_boot     <out>/dtbo.img   board overlay     (both as Android dt_table images)
#
#   rs4/build-dtb.sh --out <package dir> [--cpp <clang>] [--dtc <dtc>] [--ref <package dir>]
#
#   --ref   compare with another package: base + overlay are merged on both sides (fdtoverlay) and must be the same tree
set -euo pipefail
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"; die() { echo "ERROR: $*" >&2; exit 1; }
OUT=""; CPP=clang; DTC=dtc; REF=""
while [[ $# -gt 0 ]]; do
  case "$1" in --out) OUT="$2"; shift ;; --cpp) CPP="$2"; shift ;; --dtc) DTC="$2"; shift ;; --ref) REF="$2"; shift ;; *) die "unknown: $1" ;; esac; shift
done
[[ -n "$OUT" ]] || die "usage: --out <dir> [--cpp <clang>] [--dtc <dtc>] [--ref <package>]"
M="$SRC/kernel_device_modules-6.12"; D="$M/arch/arm64/boot/dts"; W="$(mktemp -d)"; trap 'rm -rf "$W"' EXIT
mkdir -p "$OUT/dtb"
for t in mt6789-s666ln mt6789-s666ln-overlay; do
  "$CPP" -E -nostdinc -undef -D__DTS__ -x assembler-with-cpp -I"$D/mediatek/s666ln" -I"$D" -I"$D/mediatek" \
    -I"$M/include" -I"$SRC/include" "$D/mediatek/s666ln/$t.dts" -o "$W/$t.pp"
  "$DTC" -q -@ -I dts -O dtb -o "$W/$t.dtb" "$W/$t.pp"
done
python3 - "$W/mt6789-s666ln.dtb" "$OUT/dtb/mt6789.dtb" "$W/mt6789-s666ln-overlay.dtb" "$OUT/dtbo.img" <<'P'
import struct, sys
for src, dst in (sys.argv[1:3], sys.argv[3:5]):   # dt_table header + one entry, page size 2048, version 0
    b = open(src, 'rb').read(); assert b[:4] == b'\xd0\x0d\xfe\xed'
    open(dst, 'wb').write(struct.pack('>8I', 0xd7b7ab1e, 64 + len(b), 32, 32, 1, 32, 2048, 0) + struct.pack('>8I', len(b), 64, 0, 0, 0, 0, 0, 0) + b)
P
if [[ -n "$REF" ]]; then
  for s in new ref; do
    [[ $s == new ]] && p="$OUT" || p="$REF"
    tail -c +65 "$p/dtb/mt6789.dtb" > "$W/$s.b"; tail -c +65 "$p/dtbo.img" > "$W/$s.o"
    fdtoverlay -i "$W/$s.b" -o "$W/$s.m" "$W/$s.o"
  done
  python3 "$SRC/rs4/dtcmp.py" "$W/ref.m" "$W/new.m" -v || die "the merged device tree differs from $REF"
fi
echo "== device trees: $OUT/dtb/mt6789.dtb $(sha256sum < "$OUT/dtb/mt6789.dtb" | cut -c1-12), $OUT/dtbo.img $(sha256sum < "$OUT/dtbo.img" | cut -c1-12)"
