# shellcheck shell=bash
# (inhale: Linux ARM64) linux-arm64/ffmpeg (builder/tools/make.sh): linux-x64's recipe, whose configure steps take the
# system they run on; NEON code instead of x86's, assembled by the C compiler (no nasm).
# shellcheck source=builder/tools/linux-x64/ffmpeg.sh
. "$TOOLS/linux-x64/ffmpeg.sh"
