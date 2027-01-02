"""The AppImage keeps everything in the folder "data" beside itself (packaging/linux/AppRun), run here with a stand-in for
inhale-builder that prints its arguments and its environment: the first start copies the older folders there and leaves them
as they were (but not the older built game), a second one copies nothing, a new version replaces the program alone, --cli and
--play go through, and nothing is written outside the folder.

python -I -B tests/test_apprun_data_inhale.py
"""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

RUN_ALL_SKIP = {"windows": "the Linux AppImage's start script"}
ROOT = Path(__file__).resolve().parents[1]
STANDIN = '#!/bin/sh\necho "args:$*"\nenv | grep -E "^(INHALE_|XDG_|APPIMAGE|APPDIR|LD_LIBRARY)"\n: %s\n'


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


def tree(folder):
    return {str(p.relative_to(folder)): p.read_text() for p in sorted(folder.rglob("*")) if p.is_file()}


def check(ok, what):
    if not ok:
        raise SystemExit("FAIL: " + what)


def main():
    with tempfile.TemporaryDirectory(prefix="apprun data ") as temporary:
        work = Path(temporary)
        home, mount, beside = work / "home", work / "mount", work / "My Games"
        beside.mkdir()
        image = beside / "Inhale-aarch64.AppImage"
        write(image, "")
        mount.mkdir()
        shutil.copy(ROOT / "packaging/linux/AppRun", mount / "AppRun")
        program = mount / "usr/lib/inhale/Inhale"
        write(program, STANDIN % "one")
        program.chmod(0o755)
        write(mount / "usr/lib/inhale/VERSION", "1\n")
        write(home / ".local/share/inhale/screenshots/a b.png", "shot")
        write(home / ".local/share/inhale/.hidden", "h")
        write(home / ".local/share/inhale/Inhale/builds/default/game", "older game")
        write(home / ".config/Inhale/saves/slot 1/save", "save")
        before = tree(home)
        env = {"PATH": os.environ["PATH"], "HOME": str(home), "APPIMAGE": str(image), "APPDIR": str(mount),
               "LD_LIBRARY_PATH": "/nowhere"}

        def run(*args, **more):
            return subprocess.run(["sh", str(mount / "AppRun"), *args], env={**env, **more}, capture_output=True, text=True)

        first = run()
        data = beside / "data"
        check(first.returncode == 0, "the first start: " + first.stderr)
        lines = first.stdout.splitlines()
        check(lines[0] == "args:--profile %s/profile" % data, "the profile in data: " + lines[0])
        for want in ("INHALE_DATA_DIR=%s" % data, "INHALE_NFC_DIR=%s/nfc" % data, "XDG_CACHE_HOME=%s/cache" % data):
            check(want in lines, want)
        check(not [x for x in lines if x.startswith(("APPIMAGE", "APPDIR", "LD_LIBRARY"))], "the runtime's variables are gone")
        got = tree(data)
        check(got.get("screenshots/a b.png") == "shot" and got.get(".hidden") == "h", "the older data copied")
        check(got.get("profile/saves/slot 1/save") == "save", "the older saves copied")
        check("Inhale/builds/default/game" not in got, "the older built game left out")
        check(tree(home) == before, "the older folders as they were")

        write(data / "profile/saves/slot 1/save", "newer")
        write(data / "Inhale/builds/default/game", "built")
        check(run("--cli", "check", "--game", "a b.nup").stdout.splitlines()[0] == "args:check --game a b.nup", "--cli")
        check(run("--play", "x").stdout.splitlines()[0] == "args:--profile %s/profile x" % data, "--play")
        write(program, STANDIN % "two")
        write(mount / "usr/lib/inhale/VERSION", "2\n")
        run()
        got = tree(data)
        check(got["profile/saves/slot 1/save"] == "newer", "a save is never replaced by the older one")
        check(got["Inhale/builds/default/game"] == "built", "the built game stays with a new version")
        check(got["Inhale/Inhale"] == STANDIN % "two" and got["Inhale/.appimage-version"] == "2\n", "the new program")
        check(tree(home) == before, "nothing written in the home folder")
        check(sorted(p.name for p in beside.iterdir()) == ["Inhale-aarch64.AppImage", "data"], "only data beside the AppImage")
    print("PASS: the AppImage keeps its files in data, beside it")


if __name__ == "__main__":
    main()
