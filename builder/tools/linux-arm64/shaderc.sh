# shellcheck shell=bash disable=SC2034   # (PACK and VERSION: make.sh reads them)
# (inhale: Linux ARM64) linux-arm64/shaderc (builder/tools/make.sh): libshaderc_combined.a, compiled by the clang and
# against the sysroot made just before it (make.sh takes them in that order), as the builder and the game it is linked
# into are.
[ -x "$DEPS/llvm/bin/clang" ] && [ -d "$DEPS/sysroot/usr" ] ||
    { echo "make linux-arm64/llvm and linux-arm64/sysroot first (make.sh keeps them in $DEPS)"; exit 1; }
mkdir -p "$DEPS/shaderc-tools/bin" && ln -sf "$DEPS/llvm/bin/clang" "$DEPS/shaderc-tools/bin/clang++"
build_shaderc "$DEPS/src-shaderc" "$DEPS/shaderc" -DCMAKE_SYSROOT="$DEPS/sysroot" \
    -DCMAKE_C_COMPILER="$DEPS/llvm/bin/clang" -DCMAKE_CXX_COMPILER="$DEPS/shaderc-tools/bin/clang++" \
    -DCMAKE_AR="$(command -v ar)" -DCMAKE_RANLIB="$(command -v ranlib)"
PACK=$DEPS/shaderc
VERSION=$SHADERC_SYS_VER
