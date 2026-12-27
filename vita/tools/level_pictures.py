#!/usr/bin/env python3
"""The level select's pictures (assets/previews) at the size and in the colours a Vita's screen shows of them."""
import argparse
import pathlib

from PIL import Image

SIZE = (384, 272)

if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("previews", type=pathlib.Path)
    ap.add_argument("out", type=pathlib.Path)
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    for path in sorted(args.previews.glob("*.png")):
        with Image.open(path) as im:
            small = im.convert("RGB").resize(SIZE, Image.LANCZOS)
        small.quantize(256, dither=Image.Dither.FLOYDSTEINBERG).save(args.out / path.name, optimize=True)
