"""(inhale) Guest memory as the GPU driver's own (gpu/vk/guest_placed_inhale.h, for Adreno's Turnip): run on this PC's Vulkan
driver, or Mesa's CPU one (llvmpipe): guest_placed_test.cpp, with sparse buffers and without."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

RUN_ALL_ARGS = ["--cxx", "{cxx}", "--headers", "{vulkan_headers}"]
RUN_ALL_SKIP = {"windows": "guest memory is placed on Linux only"}
ROOT = Path(__file__).resolve().parents[1]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--headers", type=Path, required=True)
    p.add_argument("--cxx", default="g++")
    p.add_argument("--seconds", default="6")
    a = p.parse_args()
    host = (ROOT / "host/hos_main.c").read_text(encoding="utf-8")
    lo, hi = host.index("enum { MOVED_SHIFT = 22"), host.index("/* The guest window, for the renderer")
    rule = host[lo:hi].rsplit("#endif", 1)[0]
    text = (ROOT / "tests/guest_placed_test.cpp").read_text(encoding="utf-8").replace("/* HOST */", rule)
    # (its own includes of the renderer left out: the fixture has the few names it takes)
    code = (ROOT / "gpu/vk/guest_placed_inhale.cpp").read_text(encoding="utf-8")
    for name in ("vk_internal.h", "vk_work.h"):
        assert code.count('#include "%s"' % name) == 1
        code = code.replace('#include "%s"' % name, "")
    text = text.replace("/* PLACED */", code)
    with tempfile.TemporaryDirectory(prefix="guest-placed-") as t:
        cpp, exe = Path(t) / "t.cpp", Path(t) / "t"
        cpp.write_text(text, encoding="utf-8")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", "-pthread", "-rdynamic", "-DVK_NO_PROTOTYPES", "-I" + str(ROOT / "gpu/vk"),
                        "-I" + str(ROOT / "host/posix"), "-I" + str(a.headers), str(cpp), "-o", str(exe), "-ldl"], check=True)
        for mode in ["sparse", "plain"]:
            env = dict(os.environ)
            if mode == "plain":
                env["RX_VK_PLACED_SPARSE"] = "0"
            r = subprocess.run([str(exe), mode, a.seconds], env=env, timeout=120, capture_output=True, text=True)
            sys.stdout.write(r.stdout[-1500:])
            if r.returncode == 77:
                continue
            if r.returncode:
                sys.exit("%s: exit status %d\n%s" % (mode, r.returncode, r.stderr[-1500:]))


if __name__ == "__main__":
    main()
