# shellcheck shell=bash disable=SC2034   # (PACK and VERSION: make.sh reads them)
# (inhale: Linux ARM64) linux-arm64/glslang (builder/tools/make.sh): glslang, which compiles the tree's own shaders,
# built from its release's source: Khronos has no ARM64 Linux program among its releases. The version is the x86-64
# line's in tools.lock, so the shaders are the same; its optimizer is left out, as no shader here asks for it.
fetch "https://github.com/KhronosGroup/glslang/archive/refs/tags/$GLSLANG_VER.tar.gz" "glslang-$GLSLANG_VER.tar.gz"
rm -rf "$DEPS/src-glslang" "$DEPS/glslang"
mkdir -p "$DEPS/src-glslang" "$DEPS/glslang/bin"
tar -xzf "$DL/glslang-$GLSLANG_VER.tar.gz" -C "$DEPS/src-glslang" --strip-components=1
tree_is "$DEPS/src-glslang" "$GLSLANG_TREE" "glslang-$GLSLANG_VER.tar.gz"
cmake -S "$DEPS/src-glslang" -B "$DEPS/src-glslang/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_OPT=OFF \
    -DGLSLANG_TESTS=OFF -DBUILD_SHARED_LIBS=OFF -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc"
ninja -C "$DEPS/src-glslang/build" glslang-standalone
cp -L "$DEPS/src-glslang/build/StandAlone/glslang" "$DEPS/glslang/bin/glslang"
strip "$DEPS/glslang/bin/glslang"
cp "$DEPS/src-glslang/LICENSE.txt" "$DEPS/glslang/LICENSE.txt"
rm -rf "$DEPS/src-glslang"
PACK=$DEPS/glslang
VERSION=$GLSLANG_VER
