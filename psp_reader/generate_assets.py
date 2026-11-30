#!/usr/bin/env python3
"""
Gera ICON0.PNG (144x80, estilo UMD oficial) e PIC1.PNG (480x272, fundo XMB)
para o PSP Comic Reader renderizando em 4x (576x320 e 1920x1088) com redução LANCZOS.
"""

from __future__ import annotations

from pathlib import Path
from typing import Tuple

import numpy as np
from PIL import Image, ImageDraw, ImageFont

OUT_DIR = Path(__file__).resolve().parent


def _load_bold_font(size: int) -> ImageFont.FreeTypeFont | ImageFont.ImageFont:
    candidates = [
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/mnt/c/Windows/Fonts/segoeuib.ttf",
        "/mnt/c/Windows/Fonts/arialbd.ttf",
        "C:/Windows/Fonts/segoeuib.ttf",
        "C:/Windows/Fonts/arialbd.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
    ]
    for path in candidates:
        if Path(path).is_file():
            return ImageFont.truetype(path, size=size)
    return ImageFont.load_default()


def _linear_gradient(
    width: int,
    height: int,
    c0: Tuple[int, int, int],
    c1: Tuple[int, int, int],
    mode: str = "vertical",
) -> Image.Image:
    y = np.linspace(0.0, 1.0, height, dtype=np.float32)[:, None]
    x = np.linspace(0.0, 1.0, width, dtype=np.float32)[None, :]
    if mode == "vertical":
        t = np.broadcast_to(y, (height, width))
    elif mode == "diagonal":
        t = 0.55 * x + 0.45 * y
    else:
        t = np.broadcast_to(x, (height, width))

    arr = np.empty((height, width, 4), dtype=np.uint8)
    for ch in range(3):
        arr[:, :, ch] = np.clip(c0[ch] + (c1[ch] - c0[ch]) * t, 0, 255).astype(np.uint8)
    arr[:, :, 3] = 255
    return Image.fromarray(arr, mode="RGBA")


def _draw_open_book_icon(
    draw: ImageDraw.ImageDraw,
    cx: float,
    cy: float,
    w: float,
    h: float,
    stroke: int,
    color: Tuple[int, int, int, int],
) -> None:
    """Desenha um ícone geométrico limpo de HQ/livro aberto."""
    hw = w * 0.5
    hh = h * 0.5
    dip = h * 0.14  # curvatura leve da lombada no centro

    top_l = (cx - hw, cy - hh + dip * 0.4)
    top_c = (cx, cy - hh + dip)
    top_r = (cx + hw, cy - hh + dip * 0.4)

    bot_l = (cx - hw, cy + hh - dip * 0.4)
    bot_c = (cx, cy + hh + dip * 0.35)
    bot_r = (cx + hw, cy + hh - dip * 0.4)

    # Contorno externo das duas páginas abertas
    draw.line([top_l, top_c, top_r, bot_r, bot_c, bot_l, top_l], fill=color, width=stroke, joint="curve")
    # Lombada central
    draw.line([top_c, bot_c], fill=color, width=max(2, stroke - 1))

    # Pequenas linhas internas sugerindo quadros de HQ
    inner_col = (color[0], color[1], color[2], int(color[3] * 0.65))
    pad_x = w * 0.11
    mid_gap = w * 0.08
    row1_y = cy - hh * 0.35
    row2_y = cy + hh * 0.05
    row3_y = cy + hh * 0.42

    # Página esquerda (2 quadros)
    draw.rectangle(
        [cx - hw + pad_x, row1_y, cx - mid_gap, row2_y - stroke * 0.6],
        outline=inner_col,
        width=max(2, stroke // 2),
    )
    draw.rectangle(
        [cx - hw + pad_x, row2_y + stroke * 0.6, cx - mid_gap, row3_y],
        outline=inner_col,
        width=max(2, stroke // 2),
    )

    # Página direita (quadro grande + faixa)
    draw.rectangle(
        [cx + mid_gap, row1_y, cx + hw - pad_x, row2_y + stroke * 0.6],
        outline=inner_col,
        width=max(2, stroke // 2),
    )
    draw.rectangle(
        [cx + mid_gap, row2_y + stroke * 1.7, cx + hw - pad_x, row3_y],
        outline=inner_col,
        width=max(2, stroke // 2),
    )


def generate_icon0(out_path: Path) -> None:
    S = 4
    W, H = 144 * S, 80 * S  # 576 x 320
    spine_w = 26 * S        # 104 px
    div_w = 1 * S           # 4 px (1 px final)

    canvas = Image.new("RGBA", (W, H), (12, 16, 24, 255))

    # 1) Área principal à direita: azul-marinho/grafite
    right_x = spine_w + div_w
    right_w = W - right_x
    right_bg = _linear_gradient(right_w, H, (20, 27, 41), (12, 16, 24), mode="vertical")
    canvas.paste(right_bg, (right_x, 0))

    # Grade sutil de quadros de HQ ao fundo (~7% opacidade)
    grid_overlay = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    gdraw = ImageDraw.Draw(grid_overlay)
    panel_stroke = 4
    panel_col = (255, 255, 255, 18)
    panels = [
        (right_x + 18, 16, right_x + 210, 126),
        (right_x + 224, 16, W - 18, 164),
        (right_x + 18, 140, right_x + 148, H - 16),
        (right_x + 162, 178, W - 18, H - 16),
    ]
    for box in panels:
        gdraw.rectangle(box, outline=panel_col, width=panel_stroke)
    canvas = Image.alpha_composite(canvas, grid_overlay)

    # 2) Faixa lateral esquerda (UMD oficial)
    spine_bg = _linear_gradient(spine_w, H, (24, 24, 27), (5, 5, 7), mode="vertical")
    canvas.paste(spine_bg, (0, 0))

    draw = ImageDraw.Draw(canvas)
    # Linha divisória metálica (#A1A1AA)
    draw.rectangle([spine_w, 0, spine_w + div_w - 1, H - 1], fill=(161, 161, 170, 255))

    # Texto "PSP" rotacionado 90° anti-horário
    psp_font = _load_bold_font(56)
    tmp_txt = Image.new("RGBA", (240, 110), (0, 0, 0, 0))
    tdraw = ImageDraw.Draw(tmp_txt)
    # Leve espaçamento entre P S P
    letters = ["P", "S", "P"]
    lx = 16
    for ch in letters:
        tdraw.text((lx, 18), ch, font=psp_font, fill=(255, 255, 255, 255))
        bbox = tdraw.textbbox((lx, 18), ch, font=psp_font)
        lx = bbox[2] + 8
    bbox_all = tmp_txt.getbbox()
    if bbox_all:
        tmp_txt = tmp_txt.crop(bbox_all)
    rot_psp = tmp_txt.rotate(90, expand=True)
    px = (spine_w - rot_psp.width) // 2
    py = (H - 44 - rot_psp.height) // 2
    canvas.alpha_composite(rot_psp, (px, py))

    # Selo UMD minimalista perto da base da faixa
    badge_w, badge_h = 46, 22
    bx0 = (spine_w - badge_w) // 2
    by0 = H - 46
    draw.rounded_rectangle(
        [bx0, by0, bx0 + badge_w, by0 + badge_h],
        radius=11,
        outline=(235, 235, 240, 220),
        width=4,
    )
    draw.line(
        [(bx0 + 12, by0 + badge_h // 2), (bx0 + badge_w - 12, by0 + badge_h // 2)],
        fill=(235, 235, 240, 220),
        width=3,
    )

    # 3) Ícone de livro/HQ aberto + Título "COMIC READER"
    center_x = right_x + right_w * 0.5
    _draw_open_book_icon(
        draw,
        cx=center_x,
        cy=96,
        w=148,
        h=96,
        stroke=9,
        color=(255, 255, 255, 245),
    )

    comic_font = _load_bold_font(62)
    reader_font = _load_bold_font(34)

    comic_txt = "COMIC"
    c_bbox = draw.textbbox((0, 0), comic_txt, font=comic_font)
    cw = c_bbox[2] - c_bbox[0]
    draw.text(
        (center_x - cw * 0.5 - c_bbox[0], 170 - c_bbox[1]),
        comic_txt,
        font=comic_font,
        fill=(255, 255, 255, 255),
    )

    reader_txt = "READER"
    r_bbox = draw.textbbox((0, 0), reader_txt, font=reader_font)
    rw = r_bbox[2] - r_bbox[0]
    draw.text(
        (center_x - rw * 0.5 - r_bbox[0], 238 - r_bbox[1]),
        reader_txt,
        font=reader_font,
        fill=(96, 165, 250, 255),  # #60A5FA
    )

    # 4) Reflexo diagonal suave da era PSP (~6% opacidade) na metade superior
    gloss = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    gloss_draw = ImageDraw.Draw(gloss)
    gloss_draw.polygon(
        [(0, 0), (W, 0), (W, int(H * 0.36)), (0, int(H * 0.62))],
        fill=(255, 255, 255, 15),
    )
    canvas = Image.alpha_composite(canvas, gloss)

    # Borda externa fina de 1px escura (4px em 4x)
    bdraw = ImageDraw.Draw(canvas)
    bdraw.rectangle([0, 0, W - 1, H - 1], outline=(8, 10, 15, 255), width=S)

    final_img = canvas.convert("RGB").resize((144, 80), Image.Resampling.LANCZOS)
    final_img.save(out_path, format="PNG", optimize=True)


def generate_pic1(out_path: Path) -> None:
    S = 4
    W, H = 480 * S, 272 * S  # 1920 x 1088

    # Fundo diagonal escuro (#0E121A -> #1A2232), lado esquerdo 100% limpo para o XMB
    canvas = _linear_gradient(W, H, (14, 18, 26), (26, 34, 50), mode="diagonal")

    # Camada de página de HQ inclinada no lado direito (~7% opacidade)
    page_layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    pdraw = ImageDraw.Draw(page_layer)

    px0, py0, px1, py1 = 1040, 120, 1800, 1000
    stroke = 6
    col_line = (255, 255, 255, 18)
    col_fill = (255, 255, 255, 7)

    pdraw.rectangle([px0, py0, px1, py1], fill=col_fill, outline=col_line, width=stroke)
    # Quadros internos da página de HQ
    pdraw.rectangle([px0 + 36, py0 + 36, px0 + 350, py0 + 320], outline=col_line, width=stroke)
    pdraw.rectangle([px0 + 374, py0 + 36, px1 - 36, py0 + 320], outline=col_line, width=stroke)
    pdraw.rectangle([px0 + 36, py0 + 346, px1 - 36, py0 + 600], outline=col_line, width=stroke)
    pdraw.rectangle([px0 + 36, py0 + 626, px0 + 440, py1 - 36], outline=col_line, width=stroke)
    pdraw.rectangle([px0 + 464, py0 + 626, px1 - 36, py1 - 36], outline=col_line, width=stroke)

    # Inclina suavemente mantendo tudo no lado direito
    tilted = page_layer.rotate(-7.0, resample=Image.Resampling.BICUBIC, center=(1440, 560))
    canvas = Image.alpha_composite(canvas, tilted)

    # Marca d'água discreta de livro aberto no canto inferior direito
    wm = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    wdraw = ImageDraw.Draw(wm)
    _draw_open_book_icon(
        wdraw,
        cx=1480,
        cy=620,
        w=340,
        h=220,
        stroke=12,
        color=(255, 255, 255, 22),
    )
    canvas = Image.alpha_composite(canvas, wm)

    final_img = canvas.convert("RGB").resize((480, 272), Image.Resampling.LANCZOS)
    final_img.save(out_path, format="PNG", optimize=True)


def main() -> None:
    icon_path = OUT_DIR / "ICON0.PNG"
    pic1_path = OUT_DIR / "PIC1.PNG"
    generate_icon0(icon_path)
    generate_pic1(pic1_path)
    print(f"Gerado: {icon_path} ({icon_path.stat().st_size} bytes)")
    print(f"Gerado: {pic1_path} ({pic1_path.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
