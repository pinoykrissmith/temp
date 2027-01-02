"""(inhale) Less memory on a 12 GB Turnip handheld (gpu/vk/small_memory_inhale.h): which devices, the preparation's workers held
to the memory, the smaller caches of device_policy.h; and in the source, that each of the preparation's pools takes its turn."""
import argparse
from pathlib import Path
import subprocess
import tempfile

RUN_ALL_ARGS = ["--cxx", "{cxx}", "--headers", "{vulkan_headers}"]
ROOT = Path(__file__).resolve().parents[1]


def function(text, head):
    start = text.index(head)
    return text[start:text.index("\n}\n", start)]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--headers", type=Path, required=True)
    p.add_argument("--cxx", default="g++")
    a = p.parse_args()
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    for head, n in (("void state_list_prepare(", 2), ("bool warm_libraries(", 1), ("bool prepare_run(", 1),
                    ("void predict_run(", 1), ("void precompile_run(", 1)):
        if function(draw, head).count("const PrepareTurn turn_of_item;") != n:
            raise SystemExit("FAIL: %s: its workers do not wait for the memory" % head)
    if draw.count("const PrepareTurn turn_of_item;") != 8:
        raise SystemExit("FAIL: a pool of the preparation is missing its turn (or a new one is not listed here)")
    with tempfile.TemporaryDirectory(prefix="small-memory-") as t:
        exe = Path(t) / "t"
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-pthread", "-I" + str(ROOT / "gpu/vk"), "-I" + str(a.headers),
                        str(ROOT / "tests/small_memory_test.cpp"), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True, timeout=60)


if __name__ == "__main__":
    main()
