#!/usr/bin/env bash
# rs4/fetch-neutron.sh -- assemble the compiler the released 6.12.119 kernels were built with, from public sources:
#
#   rs4/fetch-neutron.sh --kws <kleaf workspace (for clang-r536225)> --out <dir>
#
#   1. Neutron clang 06092026 (github.com/Neutron-Toolchains/clang-build-catalogue, sha256 pinned below).
#   2. + clang-r536225 (the Kleaf workspace's AOSP clang): libc++ headers + __config_site, the compiler-rt runtimes
#      (lib/clang/19/lib/{linux,x86_64-unknown-linux-gnu,-musl} -> lib/clang/24/lib), libLLVM.so, libclang-cpp.so, libedit.so.0, libxml2.so.2 and the
#      x86_64-unknown-linux-{gnu,musl} libc++/libunwind. Kleaf's --user_clang_toolchain builds its host tools with
#      -stdlib=libc++, and the Neutron tarball has neither libc++ nor these runtimes.
#   3. + libclang 21 for Rust bindgen (it loads <toolchain>/lib/libclang.so; Neutron ships none): Debian 13 packages,
#      files sha256-pinned: libclang1-21 + libllvm21 (21.1.8-3~bpo13+2), libz3-4, libedit2, libffi8, libbsd0,
#      libtinfo6, libzstd1.
# The result equals, file for file, the toolchain directory the released kernels were built with (verified 12-07).
set -euo pipefail
die() { echo "ERROR: $*" >&2; exit 1; }
KWS=""; OUT=""
while [[ $# -gt 0 ]]; do case "$1" in --kws) KWS="$2"; shift ;; --out) OUT="$2"; shift ;; *) die "unknown: $1" ;; esac; shift; done
[[ -n "$KWS" && -n "$OUT" ]] || die "usage: --kws <kleaf workspace> --out <dir>"
R5="$(readlink -f "$KWS")/prebuilts/clang/host/linux-x86/clang-r536225"; [[ -x "$R5/bin/clang" ]] || die "no clang-r536225 in $KWS"
[[ ! -e "$OUT" ]] || die "$OUT exists"
NEUTRON_URL=https://github.com/Neutron-Toolchains/clang-build-catalogue/releases/download/06092026/neutron-clang-06092026.tar.zst
NEUTRON_SHA=531083928c8e37f6b31e324dbfd0b5a8323f989b1c57ff2c1368b889b5b1bd30
DEB=https://deb.debian.org/debian/pool/main
DEBS=(l/llvm-toolchain-21/libllvm21_21.1.8-3~bpo13+2_amd64.deb l/llvm-toolchain-21/libclang1-21_21.1.8-3~bpo13+2_amd64.deb
      z/z3/libz3-4_4.13.3-1_amd64.deb libe/libedit/libedit2_3.1-20250104-1_amd64.deb libf/libffi/libffi8_3.4.8-2_amd64.deb
      libb/libbsd/libbsd0_0.12.2-2_amd64.deb n/ncurses/libtinfo6_6.5+20250216-2_amd64.deb
      libz/libzstd/libzstd1_1.5.7+dfsg-1_amd64.deb)
# (backports may leave deb.debian.org; the same .debs stay on snapshot.debian.org)
W="$(mktemp -d)"; trap 'rm -rf "$W"' EXIT
echo "== Neutron 06092026"
curl -sSfLo "$W/n.tar.zst" "$NEUTRON_URL"
echo "$NEUTRON_SHA  $W/n.tar.zst" | sha256sum -c --quiet || die "Neutron tarball sha256 mismatch"
mkdir -p "$OUT"; tar --zstd -xf "$W/n.tar.zst" -C "$OUT"
echo "== clang-r536225 libc++ + runtimes"
mkdir -p "$OUT/include/c++" "$OUT/include/x86_64-unknown-linux-gnu/c++"
cp -a "$R5/include/c++/v1" "$OUT/include/c++/v1"
cp -a "$R5/include/x86_64-unknown-linux-gnu/c++/v1" "$OUT/include/x86_64-unknown-linux-gnu/c++/v1"
[[ -e "$OUT/include/c++/v1/__config_site" ]] || ln -s ../../x86_64-unknown-linux-gnu/c++/v1/__config_site "$OUT/include/c++/v1/__config_site"
# only the host (x86_64) runtimes and their linux/ alias dir; Neutron's own i386 / musl / baremetal dirs stay
for d in linux x86_64-unknown-linux-gnu x86_64-unknown-linux-musl; do mkdir -p "$OUT/lib/clang/24/lib/$d"; cp -a "$R5/lib/clang/19/lib/$d/." "$OUT/lib/clang/24/lib/$d/"; done
for f in libLLVM.so libclang-cpp.so libedit.so.0 libxml2.so.2; do cp -a "$R5/lib/$f" "$OUT/lib/$f"; done
ln -sfn libLLVM.so "$OUT/lib/libLLVM-19.so"
for d in x86_64-unknown-linux-gnu x86_64-unknown-linux-musl; do mkdir -p "$OUT/lib/$d"; cp -a "$R5/lib/$d/." "$OUT/lib/$d/"; done
echo "== libclang 21 for bindgen (Debian 13)"
mkdir -p "$W/x"
for u in "${DEBS[@]}"; do curl -sSfLo "$W/$(basename "$u")" "$DEB/$u" || die "download failed: $DEB/$u"; dpkg-deb -x "$W/$(basename "$u")" "$W/x"; done
X="$W/x/usr/lib/x86_64-linux-gnu"
pin() { local name="$1" sha="$2" src="$3"; echo "$sha  $X/$src" | sha256sum -c --quiet || die "$src sha256 mismatch"; cp "$X/$src" "$OUT/lib/$name"; }
# pin <name in the toolchain lib/> <sha256> <file inside the .debs>
pin libclang.so        0d27413027f0eaa1c3d34f9c5d54b0b03a6e571a641e298392fd5144a81c25de libclang-21.so.21
pin libLLVM.so.21.1    d014c4f814a2f8bcd178a131639786ede84ccf3d742ac1bc0d759883258a5849 libLLVM.so.21.1
pin libz3.so.4         7accc397d4ac387468b09489bdaff9d82bfac4ca6a7e339b8fbb2167edf9c1c0 libz3.so.4
pin libedit.so.2       4cde661dc336a1a835e605532086c629f6279a312374c91795215b8489ad4bcf libedit.so.2.0.75
pin libedit.so.2.0.75  4cde661dc336a1a835e605532086c629f6279a312374c91795215b8489ad4bcf libedit.so.2.0.75
pin libffi.so.8        922024ec5a23f7de1095b1cff2f6cbfb377b5d58cd51fd0ec2e8fe35427653e2 libffi.so.8.1.4
pin libffi.so.8.1.4    922024ec5a23f7de1095b1cff2f6cbfb377b5d58cd51fd0ec2e8fe35427653e2 libffi.so.8.1.4
pin libbsd.so.0        167e3fa2b6320ce61534a48002e6d0921f61d61eae88a669c117e23ed3de9f37 libbsd.so.0.12.2
pin libbsd.so.0.12.2   167e3fa2b6320ce61534a48002e6d0921f61d61eae88a669c117e23ed3de9f37 libbsd.so.0.12.2
pin libtinfo.so.6      4013e7651ac68f547d8333517def25b2366c97eec7de7f06e105dbf3444ffebf libtinfo.so.6.5
pin libtinfo.so.6.5    4013e7651ac68f547d8333517def25b2366c97eec7de7f06e105dbf3444ffebf libtinfo.so.6.5
pin libzstd.so.1       27f07c9a49c2c956bcfb64cd4712976586a66facbf15fc7f09bc37413b5f2b21 libzstd.so.1.5.7
pin libzstd.so.1.5.7   27f07c9a49c2c956bcfb64cd4712976586a66facbf15fc7f09bc37413b5f2b21 libzstd.so.1.5.7
echo "== done: $OUT  ($("$OUT/bin/clang" --version | head -1))"
