# shellcheck shell=bash disable=SC2034   # (PACK and VERSION: make.sh reads them)
# (inhale: Linux ARM64) linux-arm64/llvm (builder/tools/make.sh): LLVM's own Linux ARM64 release trimmed to what a build
# of the game uses, as ../linux-x64/llvm.sh trims the x86-64 one: bin/clang, bin/ld.lld, clang's headers, and the
# builtins, the profile runtime and the start files for aarch64-unknown-linux-gnu.
fetch "https://github.com/llvm/llvm-project/releases/download/llvmorg-$LLVM_VER/LLVM-$LLVM_VER-Linux-ARM64.tar.xz" llvm-arm64.tar.xz "$LLVM_ARM64_SHA256"
rm -rf "$DEPS/llvm-x" "$DEPS/llvm"
mkdir -p "$DEPS/llvm-x"
tar -xJf "$DL/llvm-arm64.tar.xz" -C "$DEPS/llvm-x" --strip-components=1 --wildcards \
    '*/bin/clang-[0-9]*' '*/bin/lld' '*/bin/llvm-objcopy' '*/lib/clang/*'
major=${LLVM_VER%%.*}
T=aarch64-unknown-linux-gnu
mkdir -p "$DEPS/llvm/bin" "$DEPS/llvm/lib/clang/$major/lib/$T"
"$DEPS/llvm-x/bin/llvm-objcopy" --strip-all "$DEPS/llvm-x/bin/clang-$major" "$DEPS/llvm/bin/clang"
"$DEPS/llvm-x/bin/llvm-objcopy" --strip-all "$DEPS/llvm-x/bin/lld" "$DEPS/llvm/bin/ld.lld"
cp -a "$DEPS/llvm-x/lib/clang/$major/include" "$DEPS/llvm/lib/clang/$major/"
for f in libclang_rt.builtins.a libclang_rt.profile.a clang_rt.crtbegin.o clang_rt.crtend.o; do
    cp "$DEPS/llvm-x/lib/clang/$major/lib/$T/$f" "$DEPS/llvm/lib/clang/$major/lib/$T/"
done
rm -rf "$DEPS/llvm-x"
fetch "https://raw.githubusercontent.com/llvm/llvm-project/llvmorg-$LLVM_VER/llvm/LICENSE.TXT" "llvm-$LLVM_VER-LICENSE.TXT" \
    "$LLVM_LICENSE_SHA256"
cp "$DL/llvm-$LLVM_VER-LICENSE.TXT" "$DEPS/llvm/LICENSE.TXT"
"$DEPS/llvm/bin/clang" --version | head -1
[ -f "$DEPS/llvm/lib/clang/$major/include/arm_neon.h" ] || { echo "clang's own headers are missing"; exit 1; }
PACK=$DEPS/llvm
VERSION=$LLVM_VER-arm64-$LLVM_TRIM
