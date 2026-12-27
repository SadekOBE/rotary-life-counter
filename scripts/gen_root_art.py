#!/usr/bin/env python3
"""
Generate offline Root faction character artwork (8-bit paletted RGB565 C arrays)
from the reference sprite sheet.

Outputs:
  - knobby/src/mods/root/root_art.h
  - knobby/src/mods/root/root_art.c
  - optional preview contact sheet (--preview /tmp/root_crops_preview.png)
"""

import argparse
import os
from PIL import Image

OUT_W = 160
OUT_H = 108
BG_RGB = (232, 219, 184)  # #E8DBB8 warm parchment matching photo-1.jpg

# Exact character-only crop boxes (x0, y0, x1, y1) from photo-1.jpg (1024x988)
# Tightly bounded above each faction's name scroll banner.
FACTIONS = [
    ("marquise",  "Marquise de Cat",        (55,  12, 193, 115)),
    ("eyrie",     "Eyrie Dynasties",        (312, 14, 446, 114)),
    ("alliance",  "Woodland Alliance",      (580, 12, 708, 115)),
    ("vagabond",  "Vagabond",               (828, 12, 966, 115)),
    ("lizard",    "The Lizard Cult",        (318, 220, 444, 317)),
    ("riverfolk", "Riverfolk Company",      (568, 206, 707, 317)),
    ("duchy",     "Underground Duchy",      (312, 434, 448, 518)),
    ("corvid",    "Corvid Conspiracy",      (585, 442, 707, 517)),
    ("hundreds",  "Lord of the Hundreds",   (317, 610, 444, 717)),
    ("keepers",   "Keepers in Iron",        (585, 610, 702, 717)),
    ("lilypad",   "Lilypad Diaspora",       (194, 830, 371, 911)),
    ("twilight",  "Twilight Council",       (420, 817, 626, 912)),
    ("knaves",    "Knaves of the Deepwood", (686, 821, 879, 912)),
]


def rgb888_to_565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def fit_character(crop_im):
    """Aspect-preserve fit character onto OUT_W x OUT_H parchment, bottom-aligned."""
    cw, ch = crop_im.size
    pad_x = 4
    pad_top = 4
    max_w = OUT_W - pad_x * 2
    max_h = OUT_H - pad_top
    scale = min(max_w / cw, max_h / ch)
    nw = max(1, int(round(cw * scale)))
    nh = max(1, int(round(ch * scale)))
    resized = crop_im.resize((nw, nh), Image.Resampling.LANCZOS)

    canvas = Image.new("RGB", (OUT_W, OUT_H), BG_RGB)
    ox = (OUT_W - nw) // 2
    oy = OUT_H - nh  # bottom-aligned so character perches cleanly on the scroll banner
    canvas.paste(resized, (ox, oy))

    # Snap near-parchment edge/padding pixels to exact BG_RGB so seams vanish
    px = canvas.load()
    for y in range(OUT_H):
        for x in range(OUT_W):
            r, g, b = px[x, y]
            if abs(r - BG_RGB[0]) + abs(g - BG_RGB[1]) + abs(b - BG_RGB[2]) <= 14:
                px[x, y] = BG_RGB
    return canvas


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src_image", help="Path to photo-1.jpg")
    ap.add_argument("--out-dir", default="knobby/src/mods/root")
    ap.add_argument("--preview", default="")
    args = ap.parse_args()

    src = Image.open(args.src_image).convert("RGB")
    os.makedirs(args.out_dir, exist_ok=True)

    fitted = []
    palettes = []
    indices_list = []

    for slug, name, box in FACTIONS:
        crop = src.crop(box)
        canv = fit_character(crop)
        # Quantize to 256 colors (MEDIANCUT without noisy dither keeps parchment flat)
        q = canv.quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
        raw_pal = q.getpalette() or []
        pal565 = []
        for i in range(256):
            r = raw_pal[i * 3 + 0] if (i * 3 + 2) < len(raw_pal) else BG_RGB[0]
            g = raw_pal[i * 3 + 1] if (i * 3 + 2) < len(raw_pal) else BG_RGB[1]
            b = raw_pal[i * 3 + 2] if (i * 3 + 2) < len(raw_pal) else BG_RGB[2]
            # Snap exact parchment palette entry
            if abs(r - BG_RGB[0]) + abs(g - BG_RGB[1]) + abs(b - BG_RGB[2]) <= 6:
                r, g, b = BG_RGB
            pal565.append(rgb888_to_565(r, g, b))
        data = bytes(q.getdata())
        assert len(data) == OUT_W * OUT_H
        fitted.append((slug, name, q.convert("RGB")))
        palettes.append(pal565)
        indices_list.append(data)

    if args.preview:
        cols = 4
        rows = (len(fitted) + cols - 1) // cols
        sheet = Image.new("RGB", (cols * (OUT_W + 8) + 8, rows * (OUT_H + 8) + 8), (40, 35, 30))
        for i, (_, _, im) in enumerate(fitted):
            r = i // cols
            c = i % cols
            sheet.paste(im, (8 + c * (OUT_W + 8), 8 + r * (OUT_H + 8)))
        sheet.save(args.preview)
        print(f"Saved preview contact sheet: {args.preview}")

    h_path = os.path.join(args.out_dir, "root_art.h")
    c_path = os.path.join(args.out_dir, "root_art.c")

    with open(h_path, "w") as hf:
        hf.write("""#ifndef _ROOT_ART_H
#define _ROOT_ART_H

#include <stdint.h>
#include <stdbool.h>
#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ROOT_ART_COUNT   13
#define ROOT_ART_W       160
#define ROOT_ART_H       108
#define ROOT_PARCHMENT_HEX 0xE8DBB8

/* Decodes faction `faction_idx` (0..12) from local Flash 8-bit indexed art
   into a caller-supplied RGB565 buffer (ROOT_ART_W * ROOT_ART_H uint16_t),
   honoring LV_COLOR_16_SWAP automatically for both ESP32-S3 and Simulator. */
bool root_art_decode(int faction_idx, uint16_t *dst_rgb565);

#ifdef __cplusplus
}
#endif

#endif /* _ROOT_ART_H */
""")

    with open(c_path, "w") as cf:
        cf.write("/* Auto-generated offline Root faction art (13 factions, 160x108, 8-bit paletted). */\n")
        cf.write('#include "root_art.h"\n\n')
        for idx, (slug, name, _) in enumerate(fitted):
            pal = palettes[idx]
            data = indices_list[idx]
            cf.write(f"/* [{idx}] {name} */\n")
            cf.write(f"static const uint16_t root_pal_{slug}[256] = {{\n")
            for i in range(0, 256, 16):
                chunk = ",".join(f"0x{v:04X}" for v in pal[i:i+16])
                cf.write(f"    {chunk},\n")
            cf.write("};\n\n")
            cf.write(f"static const uint8_t root_pix_{slug}[ROOT_ART_W * ROOT_ART_H] = {{\n")
            for i in range(0, len(data), 24):
                chunk = ",".join(f"{b}" for b in data[i:i+24])
                cf.write(f"    {chunk},\n")
            cf.write("};\n\n")

        cf.write("static const uint16_t *const root_art_pals[ROOT_ART_COUNT] = {\n")
        for slug, _, _ in fitted:
            cf.write(f"    root_pal_{slug},\n")
        cf.write("};\n\n")

        cf.write("static const uint8_t *const root_art_pixs[ROOT_ART_COUNT] = {\n")
        for slug, _, _ in fitted:
            cf.write(f"    root_pix_{slug},\n")
        cf.write("};\n\n")

        cf.write("""bool root_art_decode(int faction_idx, uint16_t *dst_rgb565)
{
    if (faction_idx < 0 || faction_idx >= ROOT_ART_COUNT || dst_rgb565 == NULL) {
        return false;
    }
    const uint16_t *pal = root_art_pals[faction_idx];
    const uint8_t  *pix = root_art_pixs[faction_idx];
    const uint32_t  n   = (uint32_t)ROOT_ART_W * (uint32_t)ROOT_ART_H;
    for (uint32_t i = 0; i < n; i++) {
        uint16_t c = pal[pix[i]];
#if LV_COLOR_16_SWAP
        dst_rgb565[i] = (uint16_t)((c << 8) | (c >> 8));
#else
        dst_rgb565[i] = c;
#endif
    }
    return true;
}
""")
    print(f"Generated {h_path} and {c_path} ({len(fitted)} factions, {OUT_W}x{OUT_H})")


if __name__ == "__main__":
    main()
