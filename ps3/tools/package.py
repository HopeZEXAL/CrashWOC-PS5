"""Makes the PS3 title's package out of its ELF: strip, sprxlinker, make_self_npdrm, sfo, pkg and package_finalize."""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET

ap = argparse.ArgumentParser(description=__doc__)
for name in ("ps3dev", "source", "build", "sdl", "elf", "out"):
    ap.add_argument(f"--{name}", type=pathlib.Path, required=True)
for name in ("title", "id", "content", "version"):
    ap.add_argument(f"--{name}", required=True)
args = ap.parse_args()
tools = args.ps3dev / "bin"
env = {**os.environ, "PS3DEV": str(args.ps3dev), "PSL1GHT": str(args.ps3dev),
       "PATH": f"{tools}{os.pathsep}{args.ps3dev / 'ppu/bin'}{os.pathsep}{os.environ['PATH']}"}


def run(*command) -> None:
    r = subprocess.run([str(c) for c in command], env=env, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"{command[0]}:\n{r.stdout}{r.stderr}")


stage = args.build / "pkg"
shutil.rmtree(stage, ignore_errors=True)
usrdir = stage / "USRDIR"
(usrdir / "licenses").mkdir(parents=True)
elf = args.build / "stripped.elf"
run("ppu-strip", args.elf, "-o", elf)
run("sprxlinker", elf)
run("make_self_npdrm", elf, usrdir / "EBOOT.BIN", args.content)
run("fself", elf, args.build / "crashwoc-nuworld.fake.self")

sfo = ET.parse(tools / "sfo.xml")
for value in sfo.getroot():
    text = {"APP_VER": args.version, "VERSION": args.version, "LICENSE": "CrashWOC-PS3 is free software under the GPL 3.0, made "
            "with PSL1GHT. It is not by Sony, Activision or any of the game's makers, and holds none of the game's files. The game, its name and its art are Activision's.",
            # 480, 576, 720 and 1080 lines, 4:3 and 16:9; two-channel sound
            "RESOLUTION": "63", "SOUND_FORMAT": "1"}.get(value.get("name"))
    if text:
        value.text = text
xml = args.build / "sfo.xml"
sfo.write(xml)
run("sfo", "--title", args.title, "--appid", args.id, "-f", xml, stage / "PARAM.SFO")

title = args.source / "ps3/title"
shutil.copy(title / "ICON0.PNG", stage)
shutil.copy(title / "PIC1.PNG", stage)
shutil.copy(title / "CREDITS.txt", usrdir)
shutil.copy(args.source / "LICENSE", usrdir / "licenses/GPL-3.0.txt")
shutil.copy(args.sdl / "LICENSE.txt", usrdir / "licenses/SDL3.txt")
run(sys.executable, args.source / "vita/tools/level_pictures.py", args.source / "assets/previews", usrdir / "previews")
args.out.unlink(missing_ok=True)
run("pkg", "--contentid", args.content, f"{stage}/", args.out)
run("package_finalize", args.out)
print(f"{args.out}: {args.out.stat().st_size >> 10} KB")
