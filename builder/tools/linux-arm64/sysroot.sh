# shellcheck shell=bash disable=SC2034   # (PACK and VERSION: make.sh reads them)
# (inhale: Linux ARM64) linux-arm64/sysroot (builder/tools/make.sh): as ../linux-x64/sysroot.sh, this system's C library
# and the newest GCC's runtime pieces, for aarch64: the game is compiled and linked against it, so it runs on this
# system's glibc and newer (Ubuntu 24.04: 2.39). The loader is /lib/ld-linux-aarch64.so.1 there (usr/lib, through lib).
S=$DEPS/sysroot
T=aarch64-linux-gnu
rm -rf "$S"
mkdir -p "$S/usr/lib/$T" "$S/usr/lib/gcc/$T"
ln -s usr/lib "$S/lib"
cp -a /usr/include "$S/usr/"
rm -rf "$S/usr/include/c++" "$S/usr/include/$T/c++" "$S/usr/include/llvm"* "$S/usr/include/clang"*
M=/usr/lib/$T
for f in crt1.o crti.o crtn.o Scrt1.o rcrt1.o libc.so libc.so.6 libc_nonshared.a libm.so libm.so.6 libm.a libmvec.so libmvec.so.1 \
         libmvec.a libpthread.so.0 libpthread.a libdl.so.2 libdl.a librt.so.1 librt.a libutil.a libgcc_s.so.1 ld-linux-aarch64.so.1; do
    [ -e "$M/$f" ] && cp -aL "$M/$f" "$S/usr/lib/$T/" || true   # (bytes, not links: as linux-x64's)
done
cp -aL "$M/ld-linux-aarch64.so.1" "$S/usr/lib/"
GCC=$(ls -d /usr/lib/gcc/$T/*/ | sort -V | while read -r d; do [ -e "$d/libstdc++.a" ] && echo "$d"; done | tail -1)
GV=$(basename "$GCC")
G=$S/usr/lib/gcc/$T/$GV
mkdir -p "$G" "$S/usr/include/c++" "$S/usr/include/$T/c++"
cp -aL "/usr/include/c++/$GV" "$S/usr/include/c++/"
cp -aL "/usr/include/$T/c++/$GV" "$S/usr/include/$T/c++/"
for f in crtbegin.o crtbeginS.o crtbeginT.o crtend.o crtendS.o libgcc.a libgcc_eh.a libgcc_s.so libstdc++.a libstdc++fs.a libstdc++exp.a; do
    [ -e "$GCC/$f" ] && cp -aL "$GCC/$f" "$G/" || true
done
# (an absolute link in the headers would point outside the archive: its bytes instead)
find "$S/usr/include" -type l -lname '/*' -print0 | while IFS= read -r -d '' l; do t=$(readlink -f "$l"); rm "$l"; [ -e "$t" ] && cp -aL "$t" "$l" || true; done
PACK=$S
VERSION=ubuntu$(. /etc/os-release && echo "$VERSION_ID")-gcc$GV-$(date -u +%Y%m%d)
