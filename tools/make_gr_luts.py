"""Generate our own RICOH GR style LUTs: Posi, Nega, BW and Hi BW.

The PME110 camera names four film LUTs (gr.*.rgba.bin) that its firmware does not ship. These files are
computed from the formula below and the few parameters in STYLES; they contain no table data from the
Ricoh files. The Posi and Nega parameters were fitted with the originals as the reference: a solver chose
the 12 numbers that give the smallest colour difference. BW and Hi BW were set by hand from test photos.
post-fs-data.sh uses them when the firmware or the user (tools/extract_gr_luts.py) does not provide the
originals.

A style is applied to encoded Display P3 values, in this order:
  mix     (rg, rb, gr, gb, br, bg): share of green and blue that goes into red, and so on. Greys stay grey.
  mono    channel weights, instead of mix (black and white only).
  curve   (a, c): x^a / (x^a + c (1-x)^a). a is contrast, c > 1 darkens and c < 1 brightens.
  orange  pull of reds and yellows towards orange, 0 to 1.
  sat     colour kept around the luma; soften: extra loss for already strong colours.
  density darkening of strong colours; a negative value brightens them.
  range   (black, white): output levels of 0 and 1 (black and white only).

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
    "gr.posi.rgba.bin": dict(mix=(0.37, -0.14, 0.04, -0.10, 0.01, 0.40), curve=(1.06, 0.78), orange=0.24,
                             sat=1.23, soften=-0.30, density=0.23),
    "gr.nega.rgba.bin": dict(mix=(-0.01, 0.24, 0.21, 0.23, 0.16, 0.26), curve=(0.96, 1.03), orange=0.54,
                             sat=1.47, soften=0.14, density=-0.40),
    "gr.bw.rgba.bin": dict(mono=(0.45, 0.31, 0.24), curve=(1.15, 0.68), range=(0.01, 0.985)),
    "gr.hi.bw.rgba.bin": dict(mono=(0.70, 0.30, 0.0), curve=(1.90, 0.95), range=(0.0, 0.96)),
}


def curve(x, a, c):
    return x**a / (x**a + c * (1 - x) ** a)


def to_orange(rgb, strength):
    """Reds and yellows move green towards the middle of red and blue; the effect fades out over the hues next to them."""
    r, g, b = np.moveaxis(rgb, -1, 0)
    span = np.maximum(r - b, 1e-6)
    hue = (g - b) / span  # 0 is red, 0.5 orange, 1 yellow
    fade = np.clip(1.5 - np.abs(hue - 0.5), 0, 1)
    shift = strength * np.clip(2 * span, 0, 1) * span * (0.5 - hue) * fade
    return np.stack([r, g + shift, b], -1)


def apply(style, rgb):
    """rgb: array (..., 3) of encoded values in 0..1."""
    rgb = np.clip(rgb, 0.0, 1.0)
    if "mono" in style:
        grey = curve(rgb @ np.array(style["mono"]), *style["curve"])
        black, white = style["range"]
        return np.repeat(np.clip(black + grey * (white - black), 0.0, 1.0)[..., None], 3, axis=-1)
    rg, rb, gr, gb, br, bg = style["mix"]
    mix = np.array([[1 - rg - rb, rg, rb], [gr, 1 - gr - gb, gb], [br, bg, 1 - br - bg]])
    out = to_orange(curve(np.clip(rgb @ mix.T, 0.0, 1.0), *style["curve"]), style["orange"])
    luma = (out @ LUMA)[..., None]
    chroma = np.ptp(out, axis=-1)[..., None]
    out = luma + (out - luma) * style["sat"] * (1 - style["soften"] * chroma**2)
    return np.clip(out - style["density"] * chroma * luma, 0.0, 1.0)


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
