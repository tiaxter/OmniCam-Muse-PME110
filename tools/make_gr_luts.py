"""Generate our own RICOH GR style LUTs: Posi, Nega, BW and Hi BW.

The PME110 camera names four film LUTs (gr.*.rgba.bin) that its firmware does not ship. These are
not the Ricoh files, nor derived from their data: each style is the short list of parameters in
STYLES, set by hand while comparing test photos of the same scene. post-fs-data.sh uses them when
the firmware or the user (tools/extract_gr_luts.py) does not provide the originals.

A style is applied to encoded Display P3 values, in this order:
  curve   (a, c): x^a / (x^a + c (1-x)^a). a is contrast, c > 1 darkens and c < 1 brightens.
  range   (black, white): output levels of 0 and 1, for faded blacks.
  sat     colour kept around the luma; soften: extra loss for already strong colours.
  orange  pull of reds and yellows towards orange, 0 to 1.
  tint    offset per channel added in the shadows.
  mono    channel weights (black and white only), applied before the curve.

Usage: python3 make_gr_luts.py [output directory]   (needs numpy)
"""
import struct
import sys
from pathlib import Path

import numpy as np

N = 32
OUT = Path(__file__).resolve().parent.parent / "module/payload/gr_luts"
LUMA = np.array([0.229, 0.692, 0.079])  # Display P3

STYLES = {
    "gr.posi.rgba.bin": dict(curve=(1.20, 1.12), range=(0.0, 0.985), sat=1.03, soften=0.35, orange=0.25, tint=(0.02, -0.005, 0.0)),
    "gr.nega.rgba.bin": dict(curve=(1.10, 0.74), range=(0.0, 1.0), sat=0.88, soften=0.35, orange=0.55, tint=(0.0, 0.0, 0.0)),
    "gr.bw.rgba.bin": dict(mono=(0.45, 0.31, 0.24), curve=(1.15, 0.68), range=(0.01, 0.985)),
    "gr.hi.bw.rgba.bin": dict(mono=(0.70, 0.30, 0.0), curve=(1.90, 0.95), range=(0.0, 0.96)),
}


def curve(x, a, c):
    return x**a / (x**a + c * (1 - x) ** a)


def to_orange(rgb, strength):
    """Warm colours (red highest, blue lowest) move green towards the middle of red and blue."""
    r, g, b = np.moveaxis(rgb, -1, 0)
    span = r - b
    warm = (r >= g) & (g >= b)
    shift = strength * np.clip(2 * span, 0, 1) * ((r + b) / 2 - g)
    return np.stack([r, np.where(warm, g + shift, g), b], -1)


def apply(style, rgb):
    """rgb: array (..., 3) of encoded values in 0..1."""
    rgb = np.clip(rgb, 0.0, 1.0)
    if "mono" in style:
        rgb = np.repeat((rgb @ np.array(style["mono"]))[..., None], 3, axis=-1)
    out = curve(np.clip(rgb, 0.0, 1.0), *style["curve"])
    if "mono" not in style:
        out = to_orange(out, style["orange"])
        luma = (out @ LUMA)[..., None]
        chroma = (out.max(-1) - out.min(-1))[..., None]
        out = luma + (out - luma) * style["sat"] * (1 - style["soften"] * chroma**2)
        out = out + np.array(style["tint"]) * (1 - luma) ** 2
    black, white = style["range"]
    return np.clip(black + out * (white - black), 0.0, 1.0)


def mslut(style):
    """MS-LUT v1: header, N grid positions, then N^3 RGB bytes with red changing fastest."""
    grid = np.arange(N) / (N - 1)
    b, g, r = np.meshgrid(grid, grid, grid, indexing="ij")
    table = np.rint(apply(style, np.stack([r, g, b], -1)) * 255).astype(np.uint8)
    header = b".MS-LUT " + struct.pack("<IIIIQQQ", 1, N, 0, 1, 1, 48, 48 + 4 * N)
    return header + grid.astype("<f4").tobytes() + table.tobytes()


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else OUT
    out.mkdir(parents=True, exist_ok=True)
    for name, style in STYLES.items():
        (out / name).write_bytes(mslut(style))
        print(out / name)


if __name__ == "__main__":
    main()
