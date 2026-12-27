#!/usr/bin/env python3
"""
Generate offline Root faction & Vagabond character artwork (8-bit paletted RGB565 C arrays)
from the reference sprite sheets.

Outputs:
  - knobby/src/mods/root/root_art.h
  - knobby/src/mods/root/root_art.c
  - optional preview contact sheet (--preview /tmp/root_crops_preview.png)
"""

import argparse
from collections import deque
import os
from PIL import Image

OUT_W = 160
OUT_H = 108
BG_RGB = (232, 219, 184)  # #E8DBB8 warm parchment matching faction sheet

# Exact character-only crop boxes (x0, y0, x1, y1) from faction sheet (1024x988)
FACTIONS = [
    ("marquise",  "Marquise de Cat",        (55,  12, 193, 115)),
    ("eyrie",     "Eyrie Dynasties",        (312, 14, 446, 114)),
    ("alliance",  "Woodland Alliance",      (580, 12, 708, 115)),
    ("vagabond",  "Vagabond (Thief)",       (828, 12, 966, 115)),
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

# Extra Vagabond character portraits (indices 13..19; Thief reuses index 3)
# Tuple: (slug, label, source_id 1|2, crop_box, is_damask)
VAGABONDS = [
    ("vb_arbiter",   "Vagabond: Arbiter",   1, (62,  72, 328, 282), False),
    ("vb_ranger",    "Vagabond: Ranger",    1, (382, 72, 646, 282), False),
    ("vb_scoundrel", "Vagabond: Scoundrel", 1, (702, 72, 964, 282), False),
    ("vb_tinker",    "Vagabond: Tinker",    1, (382, 496, 646, 704), False),
    ("vb_vagrant",   "Vagabond: Vagrant",   1, (702, 496, 964, 704), False),
    ("vb_ronin",     "Vagabond: Ronin",     2, (8,   65, 316, 290), True),
    ("vb_harrier",   "Vagabond: Harrier",   2, (356, 545, 664, 770), True),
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
    oy = OUT_H - nh
    canvas.paste(resized, (ox, oy))

    px = canvas.load()
    for y in range(OUT_H):
        for x in range(OUT_W):
            r, g, b = px[x, y]
            if abs(r - BG_RGB[0]) + abs(g - BG_RGB[1]) + abs(b - BG_RGB[2]) <= 14:
                px[x, y] = BG_RGB
    return canvas


def extract_flat_bg(im, box, tol=30):
    crop = im.crop(box).convert("RGB")
    W, H = crop.size
    px = crop.load()
    bg = px[4, 4]
    vis = [[False] * W for _ in range(H)]
    q = deque()

    def matches(x, y, t):
        r, g, b = px[x, y]
        return abs(r - bg[0]) + abs(g - bg[1]) + abs(b - bg[2]) <= t

    for x in range(W):
        for y in (0, 1, H - 1):
            if matches(x, y, tol):
                vis[y][x] = True
                q.append((x, y))
    for y in range(H):
        for x in (0, 1, W - 1, W - 2):
            if not vis[y][x] and matches(x, y, tol):
                vis[y][x] = True
                q.append((x, y))
    while q:
        x, y = q.popleft()
        for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            nx, ny = x + dx, y + dy
            if 0 <= nx < W and 0 <= ny < H and not vis[ny][nx] and matches(nx, ny, tol):
                vis[ny][nx] = True
                q.append((nx, ny))
    # Clear enclosed flat-bg pockets between legs near bottom
    for y in range(max(0, H - 38), H):
        for x in range(W):
            if not vis[y][x] and matches(x, y, 14):
                vis[y][x] = True
                q.append((x, y))
    while q:
        x, y = q.popleft()
        for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            nx, ny = x + dx, y + dy
            if 0 <= nx < W and 0 <= ny < H and not vis[ny][nx] and matches(nx, ny, tol):
                vis[ny][nx] = True
                q.append((nx, ny))
    return crop, vis


def is_damask_bg(r, g, b):
    s = r + g + b
    if s < 170 or s > 450:
        return False
    # Exclude warm oranges/browns/reds/yellows
    if r > g + 12:
        return False
    # Exclude Ronin's bright cobalt blue armor / Harrier's bright sky-blue eyes
    if b > 152:
        return False
    if max(r, g, b) - min(r, g, b) > 68:
        return False
    return True


def extract_damask_bg(im, box):
    crop = im.crop(box).convert("RGB")
    W, H = crop.size
    px = crop.load()
    vis = [[False] * W for _ in range(H)]
    q = deque()

    for x in range(W):
        for y in (0, 1, H - 1):
            if is_damask_bg(*px[x, y]):
                vis[y][x] = True
                q.append((x, y))
    for y in range(H):
        for x in (0, 1, W - 1, W - 2):
            if not vis[y][x] and is_damask_bg(*px[x, y]):
                vis[y][x] = True
                q.append((x, y))
    while q:
        x, y = q.popleft()
        for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            nx, ny = x + dx, y + dy
            if 0 <= nx < W and 0 <= ny < H and not vis[ny][nx] and is_damask_bg(*px[nx, ny]):
                vis[ny][nx] = True
                q.append((nx, ny))

    # Keep only the largest connected foreground component (character silhouette)
    comp_id = [[-1] * W for _ in range(H)]
    best_cid, best_sz = -1, 0
    cid = 0
    for y in range(H):
        for x in range(W):
            if not vis[y][x] and comp_id[y][x] == -1:
                cq = deque([(x, y)])
                comp_id[y][x] = cid
                sz = 0
                while cq:
                    cx, cy = cq.popleft()
                    sz += 1
                    for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                        nx, ny = cx + dx, cy + dy
                        if 0 <= nx < W and 0 <= ny < H and not vis[ny][nx] and comp_id[ny][nx] == -1:
                            comp_id[ny][nx] = cid
                            cq.append((nx, ny))
                if sz > best_sz:
                    best_sz = sz
                    best_cid = cid
                cid += 1
    for y in range(H):
        for x in range(W):
            if comp_id[y][x] != best_cid:
                vis[y][x] = True
    return crop, vis


def compose_masked(crop, vis):
    W, H = crop.size
    out = crop.copy()
    opx = out.load()
    x0, y0, x1, y1 = W, H, 0, 0
    for y in range(H):
        for x in range(W):
            if vis[y][x]:
                opx[x, y] = BG_RGB
            else:
                if x < x0: x0 = x
                if x > x1: x1 = x
                if y < y0: y0 = y
                if y > y1: y1 = y
    tight = out.crop((max(0, x0 - 2), max(0, y0 - 2), min(W, x1 + 3), min(H, y1 + 2)))
    return fit_character(tight)


def quantize_canvas(canv):
    q = canv.quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    raw_pal = q.getpalette() or []
    pal565 = []
    for i in range(256):
        r = raw_pal[i * 3 + 0] if (i * 3 + 2) < len(raw_pal) else BG_RGB[0]
        g = raw_pal[i * 3 + 1] if (i * 3 + 2) < len(raw_pal) else BG_RGB[1]
        b = raw_pal[i * 3 + 2] if (i * 3 + 2) < len(raw_pal) else BG_RGB[2]
        if abs(r - BG_RGB[0]) + abs(g - BG_RGB[1]) + abs(b - BG_RGB[2]) <= 6:
            r, g, b = BG_RGB
        pal565.append(rgb888_to_565(r, g, b))
    data = bytes(q.getdata())
    assert len(data) == OUT_W * OUT_H
    return q.convert("RGB"), pal565, data


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src_image", help="Path to 13-faction reference sheet")
    ap.add_argument("--vb1", required=True, help="Path to Vagabond sheet 1 (Arbiter/Ranger/Scoundrel/Thief/Tinker/Vagrant)")
    ap.add_argument("--vb2", required=True, help="Path to Vagabond sheet 2 (Ronin/Harrier)")
    ap.add_argument("--out-dir", default="knobby/src/mods/root")
    ap.add_argument("--preview", default="")
    args = ap.parse_args()

    src_f = Image.open(args.src_image).convert("RGB")
    src_v1 = Image.open(args.vb1).convert("RGB")
    src_v2 = Image.open(args.vb2).convert("RGB")
    os.makedirs(args.out_dir, exist_ok=True)

    fitted = []
    palettes = []
    indices_list = []

    for slug, name, box in FACTIONS:
        canv = fit_character(src_f.crop(box))
        qim, pal565, data = quantize_canvas(canv)
        fitted.append((slug, name, qim))
        palettes.append(pal565)
        indices_list.append(data)

    for slug, name, src_id, box, damask in VAGABONDS:
        im_src = src_v1 if src_id == 1 else src_v2
        crop, vis = extract_damask_bg(im_src, box) if damask else extract_flat_bg(im_src, box)
        canv = compose_masked(crop, vis)
        qim, pal565, data = quantize_canvas(canv)
        fitted.append((slug, name, qim))
        palettes.append(pal565)
        indices_list.append(data)

    if args.preview:
        cols = 5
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
        hf.write(f"""#ifndef _ROOT_ART_H
#define _ROOT_ART_H

#include <stdint.h>
#include <stdbool.h>
#include <lvgl.h>

#ifdef __cplusplus
extern "C" {{
#endif

#define ROOT_ART_COUNT      {len(fitted)}
#define ROOT_ART_W          {OUT_W}
#define ROOT_ART_H          {OUT_H}
#define ROOT_PARCHMENT_HEX  0xE8DBB8

/* Vagabond character portrait indices (Thief/fallback uses faction index 3) */
#define ROOT_ART_VB_THIEF     3
#define ROOT_ART_VB_ARBITER   13
#define ROOT_ART_VB_RANGER    14
#define ROOT_ART_VB_SCOUNDREL 15
#define ROOT_ART_VB_TINKER    16
#define ROOT_ART_VB_VAGRANT   17
#define ROOT_ART_VB_RONIN     18
#define ROOT_ART_VB_HARRIER   19

/* Decodes art slot `art_idx` (0..ROOT_ART_COUNT-1) from local Flash 8-bit indexed
   art into a caller-supplied RGB565 buffer (ROOT_ART_W * ROOT_ART_H uint16_t),
   honoring LV_COLOR_16_SWAP automatically for both ESP32-S3 and Simulator. */
bool root_art_decode(int art_idx, uint16_t *dst_rgb565);

#ifdef __cplusplus
}}
#endif

#endif /* _ROOT_ART_H */
""")

    with open(c_path, "w") as cf:
        cf.write(f"/* Auto-generated offline Root faction & Vagabond art ({len(fitted)} portraits, {OUT_W}x{OUT_H}, 8-bit paletted). */\n")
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

        cf.write("""bool root_art_decode(int art_idx, uint16_t *dst_rgb565)
{
    if (art_idx < 0 || art_idx >= ROOT_ART_COUNT || dst_rgb565 == NULL) {
        return false;
    }
    const uint16_t *pal = root_art_pals[art_idx];
    const uint8_t  *pix = root_art_pixs[art_idx];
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
    print(f"Generated {h_path} and {c_path} ({len(fitted)} portraits, {OUT_W}x{OUT_H})")


if __name__ == "__main__":
    main()
