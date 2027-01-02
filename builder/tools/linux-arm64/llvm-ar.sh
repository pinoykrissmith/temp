# shellcheck shell=bash disable=SC2034   # (PACK and VERSION: make.sh reads them)
# (inhale: Linux ARM64) linux-arm64/llvm-ar (builder/tools/make.sh): the ARM64 release's llvm-ar, stripped, and its license.
fetch "https://github.com/llvm/llvm-project/releases/download/llvmorg-$LLVM_VER/LLVM-$LLVM_VER-Linux-ARM64.tar.xz" llvm-arm64.tar.xz "$LLVM_ARM64_SHA256"
rm -rf "$DEPS/llvm-ar" "$DEPS/llvm-x" && mkdir -p "$DEPS/llvm-ar/bin" "$DEPS/llvm-x"
tar -xJf "$DL/llvm-arm64.tar.xz" -C "$DEPS/llvm-x" --strip-components=1 --wildcards '*/bin/llvm-ar' '*/bin/llvm-objcopy'
"$DEPS/llvm-x/bin/llvm-objcopy" --strip-all "$DEPS/llvm-x/bin/llvm-ar" "$DEPS/llvm-ar/bin/llvm-ar"
rm -rf "$DEPS/llvm-x"
fetch "https://raw.githubusercontent.com/llvm/llvm-project/llvmorg-$LLVM_VER/llvm/LICENSE.TXT" "llvm-$LLVM_VER-LICENSE.TXT" \
    "$LLVM_LICENSE_SHA256"
cp "$DL/llvm-$LLVM_VER-LICENSE.TXT" "$DEPS/llvm-ar/LICENSE.TXT"
PACK=$DEPS/llvm-ar
VERSION=$LLVM_VER
