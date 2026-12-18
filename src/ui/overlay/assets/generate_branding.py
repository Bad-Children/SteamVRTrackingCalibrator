"""Generate the project's self-owned application icon.

The artwork is drawn from primitives with Pillow, so it has no borrowed logo
or third-party artwork. Run:
    python src/ui/overlay/assets/generate_branding.py
Outputs: src/ui/overlay/assets/svt.ico, svt-256.png, svt-512.png.
"""
from __future__ import annotations

from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter


ROOT = Path(__file__).resolve().parents[4]
OUT = Path(__file__).resolve().parent
SIZE = 1024


def gradient(top: tuple[int, int, int], bottom: tuple[int, int, int], diagonal: float = 0.45) -> Image.Image:
    y, x = np.mgrid[0:SIZE, 0:SIZE].astype(np.float32)
    t = np.clip((y / (SIZE - 1)) * (1.0 - diagonal) + ((x + y) / (2 * (SIZE - 1))) * diagonal, 0.0, 1.0)
    a = np.array(top, dtype=np.float32)
    b = np.array(bottom, dtype=np.float32)
    rgb = a[None, None, :] * (1 - t[..., None]) + b[None, None, :] * t[..., None]
    rgba = np.dstack([rgb, np.full((SIZE, SIZE), 255, dtype=np.float32)]).astype(np.uint8)
    return Image.fromarray(rgba, "RGBA")


def rounded_mask(box: tuple[int, int, int, int], radius: int) -> Image.Image:
    mask = Image.new("L", (SIZE, SIZE), 0)
    ImageDraw.Draw(mask).rounded_rectangle(box, radius=radius, fill=255)
    return mask


canvas = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))

# Deep midnight-to-teal rounded tile with a soft inner glow.
tile = gradient((11, 17, 35), (10, 74, 91), 0.58).convert("RGBA")
glow = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
ImageDraw.Draw(glow).ellipse((170, 240, 860, 850), fill=(24, 192, 210, 72))
glow = glow.filter(ImageFilter.GaussianBlur(105))
tile = Image.alpha_composite(tile, glow)
mask = rounded_mask((35, 35, 989, 989), 218)
canvas.alpha_composite(Image.composite(tile, Image.new("RGBA", (SIZE, SIZE)), mask))

# Thin luminous rim.
rim = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
d = ImageDraw.Draw(rim)
d.rounded_rectangle((55, 55, 969, 969), radius=202, outline=(112, 241, 228, 125), width=9)
canvas = Image.alpha_composite(canvas, rim)

# Headset visor with a soft turquoise bloom.
visor_mask = rounded_mask((160, 330, 864, 692), 148)
visor_grad = gradient((51, 229, 199), (38, 145, 232), 0.2).convert("RGBA")
visor = Image.composite(visor_grad, Image.new("RGBA", (SIZE, SIZE)), visor_mask)
bloom = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
bloom_mask = rounded_mask((175, 350, 849, 700), 140)
bloom.paste((30, 212, 210, 150), mask=bloom_mask)
canvas = Image.alpha_composite(canvas, bloom.filter(ImageFilter.GaussianBlur(42)))
canvas = Image.alpha_composite(canvas, visor)

# Face plate: dark glass with two luminous lenses.
plate_mask = rounded_mask((218, 384, 806, 642), 100)
plate_grad = gradient((7, 18, 37), (12, 42, 62), 0.3).convert("RGBA")
canvas = Image.alpha_composite(canvas, Image.composite(plate_grad, Image.new("RGBA", (SIZE, SIZE)), plate_mask))

for cx in (388, 636):
    lens_shadow = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    ImageDraw.Draw(lens_shadow).ellipse((cx - 103, 431 - 103, cx + 103, 431 + 103), fill=(41, 226, 223, 150))
    canvas = Image.alpha_composite(canvas, lens_shadow.filter(ImageFilter.GaussianBlur(18)))
    ring = gradient((120, 255, 231), (48, 178, 247), 0.2).convert("RGBA")
    lens_ring_mask = Image.new("L", (SIZE, SIZE), 0)
    ImageDraw.Draw(lens_ring_mask).ellipse((cx - 93, 431 - 93, cx + 93, 431 + 93), fill=255)
    ImageDraw.Draw(lens_ring_mask).ellipse((cx - 69, 431 - 69, cx + 69, 431 + 69), fill=0)
    canvas.alpha_composite(Image.composite(ring, Image.new("RGBA", (SIZE, SIZE)), lens_ring_mask))
    inner_mask = Image.new("L", (SIZE, SIZE), 0)
    ImageDraw.Draw(inner_mask).ellipse((cx - 70, 431 - 70, cx + 70, 431 + 70), fill=255)
    inner = gradient((8, 35, 55), (10, 87, 108), 0.5).convert("RGBA")
    canvas.alpha_composite(Image.composite(inner, Image.new("RGBA", (SIZE, SIZE)), inner_mask))
    # Small glassy highlight per eye.
    shine = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    ImageDraw.Draw(shine).ellipse((cx - 34, 395, cx + 12, 424), fill=(194, 255, 248, 140))
    canvas = Image.alpha_composite(canvas, shine.filter(ImageFilter.GaussianBlur(6)))

# Center calibration mark between the two lenses.
d = ImageDraw.Draw(canvas)
d.rounded_rectangle((497, 422, 527, 440), radius=9, fill=(255, 199, 94, 240))

# Amber up/down chevrons: the calibration/gain accent.
arrows = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
ad = ImageDraw.Draw(arrows)
amber = (255, 187, 84, 255)
ad.line([(315, 285), (512, 146), (709, 285)], fill=amber, width=62, joint="curve")
ad.line([(315, 739), (512, 878), (709, 739)], fill=amber, width=62, joint="curve")
for pt in [(315, 285), (709, 285), (315, 739), (709, 739)]:
    ad.ellipse((pt[0] - 31, pt[1] - 31, pt[0] + 31, pt[1] + 31), fill=amber)
arrow_glow = arrows.filter(ImageFilter.GaussianBlur(24))
canvas = Image.alpha_composite(canvas, arrow_glow)
# Soft darker under-stroke gives crisp edges on bright visor overlap.
under = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
ud = ImageDraw.Draw(under)
ud.line([(315, 285), (512, 146), (709, 285)], fill=(84, 44, 10, 115), width=78, joint="curve")
ud.line([(315, 739), (512, 878), (709, 739)], fill=(84, 44, 10, 115), width=78, joint="curve")
canvas.alpha_composite(under.filter(ImageFilter.GaussianBlur(6)))
canvas = Image.alpha_composite(canvas, arrows)

# A final very subtle top-left edge highlight.
edge = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
ImageDraw.Draw(edge).arc((66, 66, 958, 958), 205, 285, fill=(206, 255, 247, 95), width=10)
canvas = Image.alpha_composite(canvas, edge.filter(ImageFilter.GaussianBlur(2)))

OUT.mkdir(parents=True, exist_ok=True)
master = canvas.resize((512, 512), Image.Resampling.LANCZOS)
master.save(OUT / "svt-512.png")
canvas.resize((256, 256), Image.Resampling.LANCZOS).save(OUT / "svt-256.png")
canvas.resize((256, 256), Image.Resampling.LANCZOS).save(
    OUT / "svt.ico",
    format="ICO",
    sizes=[(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48), (64, 64), (128, 128), (256, 256)],
)
print("Generated", OUT / "svt.ico")
