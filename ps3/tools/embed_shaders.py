"""Compiles ps3/shaders for the RSX and writes them as C arrays: embed_shaders.py <rsx-cgc> <shaders> <out.c>"""
import pathlib
import subprocess
import sys
import tempfile

cgc, folder, out = sys.argv[1], pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])


def compiled(profile: str, source: str, *defines: str) -> bytes:
    with tempfile.TemporaryDirectory() as tmp:
        obj = pathlib.Path(tmp) / "out"
        r = subprocess.run([cgc, "-quiet", "-profile", profile, *(f"-D{d}" for d in defines), "-bin", "-o", str(obj),
                            str(folder / source)], capture_output=True, text=True)
        if r.returncode or not obj.exists():
            sys.exit(f"{source} {' '.join(defines)}:\n{r.stdout}{r.stderr}")
        return obj.read_bytes()


vertex = [compiled("rsx_vp", "vertex.vcg", f"WHICH={w}") for w in range(6)]
fragment = [compiled("rsx_fp", "fragment.fcg", f"TEX={t}", f"FX={f}") for t in range(2) for f in range(7)] + [
    compiled("rsx_fp", "fragment.fcg", "TEX=2", f"FX={f}") for f in range(2)]
text = ['#include "shaders.h"', ""]
for kind, programs in (("vertex", vertex), ("fragment", fragment)):
    for i, data in enumerate(programs):
        text.append(f"static const unsigned char nv_{kind}_{i}[] __attribute__((aligned(64))) = {{")
        text += ["    " + ", ".join(str(b) for b in data[k:k + 24]) + "," for k in range(0, len(data), 24)]
        text.append("};")
    text.append(f"const unsigned char *const nv_{kind}_programs[] = {{")
    text += [f"    nv_{kind}_{i}," for i in range(len(programs))]
    text += ["};", ""]
out.write_text("\n".join(text))
