"""(inhale: Linux ARM64) tools.lock's linux-arm64 lines for the tools builder/tools/make.sh all-arm64 made on this machine, and
each archive put where the builds look for a download first (<cache>/<sha256>.tar.zst): no store carries them, so nothing is
downloaded for these lines. Run again, it writes the lines of the archives there now.

    python3 -I packaging/linux/lock_arm64.py <make.sh's --out folder> <cache folder> [<cache folder> ...]
"""
import hashlib
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SYSTEM = "linux-arm64"
# (what the game's build takes, then what compiles the builder: tools.lock's two kinds)
DEST = {"llvm": "tools", "sysroot": "tools", "ffmpeg": "tools", "sdl": "tools", "headers": "tools",
        "glslang": "toolchain", "shaderc": "toolchain", "llvm-ar": "toolchain"}


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    made, caches = os.path.join(sys.argv[1], SYSTEM), sys.argv[2:]
    lines = []
    for name, kind in DEST.items():
        archive = os.path.join(made, name + ".tar.zst")
        if not os.path.isfile(archive):
            raise SystemExit("lock_arm64: no %s (builder/tools/make.sh all-arm64 makes it)" % archive)
        with open(os.path.join(made, name + ".version"), encoding="utf-8") as f:
            version = f.read().strip()
        digest = hashlib.sha256()
        with open(archive, "rb") as f:
            for block in iter(lambda: f.read(1 << 20), b""):
                digest.update(block)
        sha = digest.hexdigest()
        for cache in caches:
            os.makedirs(cache, exist_ok=True)
            to = os.path.join(cache, sha + ".tar.zst")
            shutil.copyfile(archive, to + ".new")
            os.replace(to + ".new", to)
        # (the URL the format asks for: the store's name for such an archive, never read while the cache has it)
        url = "https://git-cdn.magicbean.dev/api/packages/MagicBeanDev/generic/%s-%s/%s/%s-%s.tar.zst" % (
            name, SYSTEM, version, sha, name)
        lines.append("tool %s %s %s %s %d %s/%s - %s\n" % (name, version, SYSTEM, sha, os.path.getsize(archive), kind, name, url))
        print("%-9s %s, %d bytes" % (name, version, os.path.getsize(archive)))
    path = os.path.join(ROOT, "tools.lock")
    with open(path, encoding="utf-8", newline="") as f:
        kept = [x for x in f if not (x.startswith("tool ") and x.split()[1] in DEST and x.split()[3] == SYSTEM)]
    with open(path + ".new", "w", encoding="utf-8", newline="") as f:
        f.writelines(kept + lines)
    os.replace(path + ".new", path)


if __name__ == "__main__":
    main()
