#!/usr/bin/env python3
"""
Conversor de HQs, Mangás e Livros (.pdf, .cbz, .epub, .txt, .fb2)
para o formato binário .psphq v3 (PHQ3) do PSP.
"""

from __future__ import annotations

import argparse
import html
import io
import math
import os
import re
import struct
import sys
import zipfile
import zlib
from pathlib import Path
from typing import Callable, List, Optional, Tuple

try:
    import pymupdf as fitz  # PyMuPDF >= 1.24
except ImportError:
    import fitz  # fallback para versões antigas
import numpy as np
from PIL import Image, ImageDraw, ImageEnhance, ImageFilter, ImageFont, ImageOps

# Estruturas binárias idênticas a format_spec.md e psp_reader/format.h (PHQ3)
STRUCT_HEADER = struct.Struct("<4sHHIIIIHHHHI")  # 36 bytes
STRUCT_CHAPTER = struct.Struct("<48sI")          # 52 bytes
STRUCT_PAGE = struct.Struct("<HHHHB3BI")         # 16 bytes
STRUCT_TILE = struct.Struct("<II")               #  8 bytes

PSPHQ_MAGIC = b"PHQ3"
PSPHQ_VERSION = 3
PSPHQ_TILE_SIZE = 256
PSPHQ_MAX_CHAPTERS = 256

PSPHQ_THUMB_TEX_W = 128
PSPHQ_THUMB_TEX_H = 256
PSPHQ_THUMB_MAX_W = 128
PSPHQ_THUMB_MAX_H = 192

FLAG_MANGA = 1 << 0
FLAG_GRAYSCALE = 1 << 1
FLAG_KEEP_COLOR = 1 << 2
THEME_SHIFT = 3

THEMES = {
    "white": 0,
    "sepia": 1,
    "gray": 2,
    "black": 3,
}

CBZ_IMAGE_EXTS = {".jpg", ".jpeg", ".png", ".webp", ".bmp"}
BOOK_EXTS = {".epub", ".txt", ".fb2"}
COMIC_EXTS = {".pdf", ".cbz"}
SUPPORTED_EXTS = COMIC_EXTS | BOOK_EXTS

_NATURAL_RE = re.compile(r"(\d+)")


def natural_sort_key(text: str) -> List[Tuple[int, object]]:
    """Chave de ordenação natural (ex: pag2.jpg antes de pag10.jpg)."""
    parts = _NATURAL_RE.split(text.lower())
    return [(0, int(part)) if part.isdigit() else (1, part) for part in parts]


def _truncate_utf8(text: str, max_bytes: int) -> bytes:
    clean = re.sub(r"\s+", " ", text.strip())
    raw = clean.encode("utf-8", errors="ignore")
    if len(raw) <= max_bytes:
        return raw
    cut = raw[:max_bytes]
    while cut and (cut[-1] & 0xC0) == 0x80:
        cut = cut[:-1]
    if cut and (cut[-1] & 0x80) != 0 and (cut[-1] & 0xC0) == 0xC0:
        cut = cut[:-1]
    return cut


def enhance_page_for_psp(image_rgb: np.ndarray) -> np.ndarray:
    """
    Aplica leve ajuste de contraste e nitidez (Unsharp Mask) para HQs/Mangás
    sem alterar proporção nem recortar bordas.
    """
    pil_img = Image.fromarray(image_rgb, mode="RGB")
    pil_img = ImageEnhance.Contrast(pil_img).enhance(1.10)
    pil_img = pil_img.filter(
        ImageFilter.UnsharpMask(radius=1.0, percent=115, threshold=3)
    )
    return np.asarray(pil_img, dtype=np.uint8)


def page_has_real_color(image_rgb: np.ndarray, low_threshold: bool = False) -> bool:
    """
    Analisa a saturação real da página no espaço HSV para distinguir páginas
    coloridas (capas, contracapas, ilustrações) de páginas P&B/texto.
    """
    h, w = image_rgb.shape[:2]
    scale = min(1.0, 160.0 / float(max(w, h)))
    nw = max(16, int(round(w * scale)))
    nh = max(16, int(round(h * scale)))

    sample = Image.fromarray(image_rgb, mode="RGB").resize(
        (nw, nh), Image.Resampling.BILINEAR
    )
    hsv = np.asarray(sample.convert("HSV"), dtype=np.uint8)
    s = hsv[:, :, 1]
    v = hsv[:, :, 2]

    saturated = (s >= 42) & (v >= 35)
    sat_ratio = float(np.count_nonzero(saturated)) / float(saturated.size)
    threshold = 0.002 if low_threshold else 0.015
    return sat_ratio >= threshold


def _compute_padding_color(image_rgb: np.ndarray) -> Tuple[int, int, int]:
    """Calcula cor sólida discreta para preencher bordas sobressalentes dos tiles."""
    right_col = image_rgb[:, -1, :]
    bottom_row = image_rgb[-1, :, :]
    border_pixels = np.vstack((right_col, bottom_row))
    med = np.median(border_pixels, axis=0)
    return int(med[0]), int(med[1]), int(med[2])


def _rgb_to_psp_bgr565(rgb: np.ndarray) -> bytes:
    """Converte array HxWx3 RGB uint8 para BGR565 little-endian (GU_PSM_5650)."""
    r = rgb[:, :, 0].astype(np.uint16)
    g = rgb[:, :, 1].astype(np.uint16)
    b = rgb[:, :, 2].astype(np.uint16)
    bgr565 = ((b & 0xF8) << 8) | ((g & 0xFC) << 3) | (r >> 3)
    return bgr565.astype("<u2").tobytes()


def _tile_to_psp_bytes(tile_rgb: np.ndarray, is_color: bool) -> bytes:
    """
    Converte um tile 256x256 RGB para bytes brutos compatíveis com sceGu:
    - is_color=True:  GU_PSM_5650 (BGR565 little-endian, 131072 bytes)
    - is_color=False: GU_PSM_T8   (8-bit luminância 0..255, 65536 bytes)
    """
    if not is_color:
        gray_img = Image.fromarray(tile_rgb, mode="RGB").convert("L")
        return np.asarray(gray_img, dtype=np.uint8).tobytes()
    return _rgb_to_psp_bgr565(tile_rgb)


def generate_cover_thumbnail(
    cover_rgb: np.ndarray,
    zlib_level: int = 6,
) -> Tuple[bytes, int, int]:
    """
    Gera a miniatura da capa SEMPRE em cores originais (GU_PSM_5650 BGR565)
    dentro de uma textura potência de 2 (128x256) comprimida com zlib.
    """
    src_h, src_w = cover_rgb.shape[:2]
    scale = min(
        PSPHQ_THUMB_MAX_W / float(src_w),
        PSPHQ_THUMB_MAX_H / float(src_h),
    )
    thumb_w = max(1, min(PSPHQ_THUMB_MAX_W, int(round(src_w * scale))))
    thumb_h = max(1, min(PSPHQ_THUMB_MAX_H, int(round(src_h * scale))))

    pil_cover = Image.fromarray(cover_rgb, mode="RGB")
    pil_cover = pil_cover.resize((thumb_w, thumb_h), Image.Resampling.LANCZOS)

    tex_canvas = np.zeros((PSPHQ_THUMB_TEX_H, PSPHQ_THUMB_TEX_W, 3), dtype=np.uint8)
    tex_canvas[:thumb_h, :thumb_w, :] = np.asarray(pil_cover, dtype=np.uint8)

    raw_bgr565 = _rgb_to_psp_bgr565(tex_canvas)
    comp_thumb = zlib.compress(raw_bgr565, level=zlib_level)
    return comp_thumb, thumb_w, thumb_h


def _load_book_cover_font(size: int) -> ImageFont.FreeTypeFont | ImageFont.ImageFont:
    for path in (
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/mnt/c/Windows/Fonts/segoeuib.ttf",
        "/mnt/c/Windows/Fonts/arialbd.ttf",
        "C:/Windows/Fonts/segoeuib.ttf",
        "C:/Windows/Fonts/arialbd.ttf",
    ):
        if Path(path).is_file():
            return ImageFont.truetype(path, size=size)
    return ImageFont.load_default()


def generate_text_cover_rgb(title: str, theme: str = "white") -> np.ndarray:
    """Gera uma capa estilizada em cores 256x384 para livros .txt sem capa embutida."""
    palettes = {
        "white": ((245, 240, 230), (30, 34, 44), (55, 95, 165), (175, 165, 148)),
        "sepia": ((244, 236, 216), (58, 46, 37), (168, 95, 42), (188, 166, 134)),
        "gray": ((38, 40, 44), (226, 228, 232), (96, 165, 250), (74, 82, 98)),
        "black": ((14, 16, 22), (216, 220, 226), (96, 165, 250), (54, 64, 84)),
    }
    bg, fg, accent, border = palettes.get(theme, palettes["white"])
    w, h = 256, 384

    img = Image.new("RGB", (w, h), bg)
    draw = ImageDraw.Draw(img)
    draw.rectangle([12, 12, w - 13, h - 13], outline=border, width=3)
    draw.rectangle([22, 22, 30, h - 23], fill=accent)

    font_tag = _load_book_cover_font(16)
    font_title = _load_book_cover_font(22)
    draw.text((46, 34), "LIVRO DIGITAL", font=font_tag, fill=accent)

    words = title.strip().split() or ["Livro"]
    lines: List[str] = []
    cur = ""
    for word in words:
        cand = f"{cur} {word}".strip()
        bbox = draw.textbbox((0, 0), cand, font=font_title)
        if bbox[2] - bbox[0] <= (w - 72) or not cur:
            cur = cand
        else:
            lines.append(cur)
            cur = word
        if len(lines) >= 6:
            break
    if cur and len(lines) < 7:
        lines.append(cur)

    y = 92
    for line in lines:
        draw.text((46, y), line, font=font_title, fill=fg)
        y += 30

    return np.asarray(img, dtype=np.uint8)


def render_fitz_page_rgb(page: fitz.Page, target_width: int) -> np.ndarray:
    """Rasteriza uma página PyMuPDF mantendo proporção integral (sem crop)."""
    rect = page.rect
    if rect.width <= 0 or rect.height <= 0:
        raise ValueError("Página com dimensões inválidas.")

    scale = float(target_width) / float(rect.width)
    matrix = fitz.Matrix(scale, scale)
    pix = page.get_pixmap(matrix=matrix, colorspace=fitz.csRGB, alpha=False)

    img = np.frombuffer(pix.samples, dtype=np.uint8).reshape(
        pix.height, pix.width, 3
    )
    return img.copy()


def extract_toc_chapters(doc: fitz.Document, page_count: int) -> List[Tuple[str, int]]:
    """Extrai até 256 capítulos válidos de doc.get_toc() após o layout."""
    try:
        toc = doc.get_toc(simple=True)
    except Exception:
        return []

    chapters: List[Tuple[str, int]] = []
    seen_pages = set()
    for item in toc:
        if len(item) < 3:
            continue
        _level, raw_title, page_1based = item[0], str(item[1]), int(item[2])
        page_idx = page_1based - 1
        if page_idx < 0 or page_idx >= page_count:
            continue
        clean_title = re.sub(r"\s+", " ", raw_title).strip()
        if not clean_title:
            continue
        # Evita duplicatas apontando para a mesma página
        if page_idx in seen_pages:
            continue
        seen_pages.add(page_idx)
        chapters.append((clean_title, page_idx))
        if len(chapters) >= PSPHQ_MAX_CHAPTERS:
            break
    return chapters


def decode_text_bytes(raw: bytes) -> str:
    """Decodifica texto detectando UTF-8 BOM, UTF-8 ou fallback Windows-1252."""
    if raw.startswith(b"\xef\xbb\xbf"):
        return raw.decode("utf-8-sig", errors="replace")
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        return raw.decode("cp1252", errors="replace")


def txt_to_html_bytes(text: str, title: str) -> bytes:
    """Converte texto puro em HTML limpo e compacto pronto para doc.layout() do PyMuPDF."""
    normalized = text.replace("\r\n", "\n").replace("\r", "\n").strip()
    non_empty_lines = [ln.strip() for ln in normalized.split("\n") if ln.strip()]

    paragraphs_html: List[str] = []
    if re.search(r"\n\s*\n", normalized):
        blocks = re.split(r"\n\s*\n+", normalized)
        lengths = sorted(len(ln) for ln in non_empty_lines)
        median_len = lengths[len(lengths) // 2] if lengths else 0
        join_char = " " if median_len <= 85 else "<br/>"
        for blk in blocks:
            lines = [html.escape(ln.strip()) for ln in blk.split("\n") if ln.strip()]
            if lines:
                paragraphs_html.append(f"<p>{join_char.join(lines)}</p>")
    else:
        for ln in non_empty_lines:
            paragraphs_html.append(f"<p>{html.escape(ln)}</p>")

    if not paragraphs_html:
        paragraphs_html.append("<p>(Arquivo de texto vazio)</p>")

    safe_title = html.escape(title)
    body_inner = f"<h1>{safe_title}</h1>\n" + "\n".join(paragraphs_html)
    doc_html = (
        "<!DOCTYPE html>\n"
        "<html lang=\"pt-BR\">\n"
        "<head>\n"
        "<meta charset=\"utf-8\">\n"
        "<style>\n"
        "  @page { margin: 10px 12px; }\n"
        "  body {\n"
        "    font-family: Arial, 'Liberation Sans', sans-serif;\n"
        "    line-height: 1.25;\n"
        "    color: #111111;\n"
        "    background: #ffffff;\n"
        "    text-align: justify;\n"
        "    margin: 0;\n"
        "  }\n"
        "  h1 {\n"
        "    font-size: 1.2em;\n"
        "    margin: 0 0 0.45em 0;\n"
        "    text-align: left;\n"
        "    border-bottom: 1px solid #cccccc;\n"
        "    padding-bottom: 0.2em;\n"
        "  }\n"
        "  p { margin: 0 0 0.42em 0; text-indent: 0.9em; }\n"
        "</style>\n"
        "</head>\n"
        f"<body>\n{body_inner}\n</body>\n"
        "</html>\n"
    )
    return doc_html.encode("utf-8")


def _list_cbz_image_names(zf: zipfile.ZipFile) -> List[str]:
    names: List[str] = []
    for info in zf.infolist():
        if info.is_dir():
            continue
        fname = info.filename
        parts = Path(fname).parts
        if any(p == "__MACOSX" or p.startswith(".") for p in parts):
            continue
        if Path(fname).suffix.lower() in CBZ_IMAGE_EXTS:
            names.append(fname)
    names.sort(key=natural_sort_key)
    return names


def _decode_cbz_image_rgb(raw_bytes: bytes, target_width: int) -> np.ndarray:
    with Image.open(io.BytesIO(raw_bytes)) as img:
        img = ImageOps.exif_transpose(img)
        if img.mode in ("RGBA", "LA") or (img.mode == "P" and "transparency" in img.info):
            rgba = img.convert("RGBA")
            bg = Image.new("RGB", rgba.size, (255, 255, 255))
            bg.paste(rgba, mask=rgba.getchannel("A"))
            rgb_img = bg
        else:
            rgb_img = img.convert("RGB")

        src_w, src_h = rgb_img.size
        if src_w <= 0 or src_h <= 0:
            raise ValueError("Imagem CBZ com dimensões inválidas.")
        target_h = max(1, int(round(src_h * (float(target_width) / float(src_w)))))
        if (src_w, src_h) != (target_width, target_h):
            rgb_img = rgb_img.resize((target_width, target_h), Image.Resampling.LANCZOS)
        return np.asarray(rgb_img, dtype=np.uint8)


def _write_psphq_from_pages(
    output_path: Path,
    page_count: int,
    get_page_rgb: Callable[[int], np.ndarray],
    cover_rgb: np.ndarray,
    mode: str,
    grayscale: bool,
    keep_color_pages: bool,
    theme: str,
    chapters: List[Tuple[str, int]],
    is_page_color_fn: Callable[[int, np.ndarray], bool],
    zlib_level: int,
    apply_sharpen: bool = True,
    progress_cb: Optional[Callable[[int, int], None]] = None,
) -> None:
    if page_count <= 0:
        raise ValueError("O documento não possui páginas.")

    theme_id = THEMES.get(theme, 0)
    flags = 0
    if mode == "manga":
        flags |= FLAG_MANGA
    if grayscale:
        flags |= FLAG_GRAYSCALE
    if keep_color_pages:
        flags |= FLAG_KEEP_COLOR
    flags |= (theme_id & 0x7) << THEME_SHIFT

    output_path.parent.mkdir(parents=True, exist_ok=True)

    # Miniatura da capa sempre em cores originais (GU_PSM_5650)
    thumb_comp, thumb_w, thumb_h = generate_cover_thumbnail(
        cover_rgb, zlib_level=zlib_level
    )
    thumb_offset = STRUCT_HEADER.size
    thumb_comp_size = len(thumb_comp)

    chapters = chapters[:PSPHQ_MAX_CHAPTERS]
    chapter_count = len(chapters)
    chapter_table_offset = (
        (thumb_offset + thumb_comp_size) if chapter_count > 0 else 0
    )
    page_table_offset = (
        thumb_offset + thumb_comp_size + chapter_count * STRUCT_CHAPTER.size
    )

    total_tiles = 0
    total_raw_bytes = 0
    total_comp_bytes = 0
    color_pages_count = 0
    page_entries: List[Tuple[int, int, int, int, int, int, int, int, int]] = []

    with open(output_path, "wb") as f:
        f.write(
            STRUCT_HEADER.pack(
                PSPHQ_MAGIC,
                PSPHQ_VERSION,
                flags,
                page_count,
                page_table_offset,
                thumb_offset,
                thumb_comp_size,
                thumb_w,
                thumb_h,
                chapter_count,
                0,
                chapter_table_offset,
            )
        )
        f.write(thumb_comp)

        for ch_title, ch_page_idx in chapters:
            t_bytes = _truncate_utf8(ch_title, 47).ljust(48, b"\x00")
            f.write(STRUCT_CHAPTER.pack(t_bytes, ch_page_idx))

        f.write(b"\x00" * (page_count * STRUCT_PAGE.size))

        for page_idx in range(page_count):
            raw_rgb = get_page_rgb(page_idx)
            page_is_color = is_page_color_fn(page_idx, raw_rgb)
            if page_is_color:
                color_pages_count += 1

            enhanced_rgb = enhance_page_for_psp(raw_rgb) if apply_sharpen else raw_rgb

            page_h, page_w = enhanced_rgb.shape[:2]
            if page_w > 65535 or page_h > 65535:
                raise ValueError(
                    f"Página {page_idx + 1} excede limite uint16_t: {page_w}x{page_h}"
                )

            tiles_x = math.ceil(page_w / PSPHQ_TILE_SIZE)
            tiles_y = math.ceil(page_h / PSPHQ_TILE_SIZE)
            tile_count = tiles_x * tiles_y
            total_tiles += tile_count

            tiles_offset = f.tell()
            f.write(b"\x00" * (tile_count * STRUCT_TILE.size))

            pad_r, pad_g, pad_b = _compute_padding_color(enhanced_rgb)
            padded_w = tiles_x * PSPHQ_TILE_SIZE
            padded_h = tiles_y * PSPHQ_TILE_SIZE

            canvas = np.empty((padded_h, padded_w, 3), dtype=np.uint8)
            canvas[:, :, 0] = pad_r
            canvas[:, :, 1] = pad_g
            canvas[:, :, 2] = pad_b
            canvas[:page_h, :page_w, :] = enhanced_rgb

            tile_records: List[Tuple[int, int]] = []
            for ty in range(tiles_y):
                y0 = ty * PSPHQ_TILE_SIZE
                y1 = y0 + PSPHQ_TILE_SIZE
                for tx in range(tiles_x):
                    x0 = tx * PSPHQ_TILE_SIZE
                    x1 = x0 + PSPHQ_TILE_SIZE

                    tile_rgb = canvas[y0:y1, x0:x1, :]
                    raw_tile = _tile_to_psp_bytes(tile_rgb, is_color=page_is_color)
                    comp_tile = zlib.compress(raw_tile, level=zlib_level)

                    data_offset = f.tell()
                    f.write(comp_tile)

                    comp_size = len(comp_tile)
                    tile_records.append((data_offset, comp_size))
                    total_raw_bytes += len(raw_tile)
                    total_comp_bytes += comp_size

            end_pos = f.tell()
            f.seek(tiles_offset)
            for data_offset, comp_size in tile_records:
                f.write(STRUCT_TILE.pack(data_offset, comp_size))
            f.seek(end_pos)

            page_entries.append(
                (page_w, page_h, tiles_x, tiles_y, 1 if page_is_color else 0, 0, 0, 0, tiles_offset)
            )

            if progress_cb is not None:
                progress_cb(page_idx + 1, page_count)
            else:
                tag = "COR" if page_is_color else "T8"
                print(
                    f"[{page_idx + 1}/{page_count}] "
                    f"{page_w}x{page_h}px | {tiles_x}x{tiles_y} tiles | {tag}"
                )

        f.seek(page_table_offset)
        for entry in page_entries:
            f.write(STRUCT_PAGE.pack(*entry))

    file_size = os.path.getsize(output_path)
    ratio = (
        (100.0 * total_comp_bytes / total_raw_bytes)
        if total_raw_bytes > 0
        else 0.0
    )
    print(
        f"Concluído: {output_path} ({file_size / (1024 * 1024):.2f} MiB) | "
        f"Págs: {page_count} ({color_pages_count} cor) | Caps: {chapter_count} | "
        f"Capa: {thumb_w}x{thumb_h} | Tiles: {total_tiles} ({ratio:.1f}%)"
    )


def convert_to_psphq(
    input_path: Path,
    output_path: Path,
    mode: str = "hq",
    width: Optional[int] = None,
    grayscale: bool = False,
    keep_color_pages: bool = True,
    book: bool = False,
    theme: str = "white",
    dark_mode: bool = False,
    book_orient: str = "horiz",
    book_scale: float = 1.0,
    font_size: float = 14.0,
    zlib_level: int = 6,
    progress_cb: Optional[Callable[[int, int], None]] = None,
) -> None:
    """Converte .pdf, .cbz, .epub, .txt ou .fb2 para .psphq v3 (PHQ3)."""
    if not input_path.is_file():
        raise FileNotFoundError(f"Arquivo não encontrado: {input_path}")

    ext = input_path.suffix.lower()
    if ext not in SUPPORTED_EXTS:
        raise ValueError(f"Extensão não suportada: {ext}")

    if dark_mode and theme == "white":
        theme = "black"
    if theme not in THEMES:
        theme = "white"

    is_book_input = ext in BOOK_EXTS
    is_book_mode = book or is_book_input
    if is_book_mode:
        mode = "hq"
        grayscale = True

    if width is None:
        if is_book_mode:
            base_w = 272 if book_orient == "vert" else 480
            width = int(round(base_w * book_scale))
        else:
            width = 960

    book_rect = (
        fitz.Rect(0, 0, 272, 480)
        if book_orient == "vert"
        else fitz.Rect(0, 0, 480, 272)
    )

    if ext == ".cbz":
        with zipfile.ZipFile(str(input_path), "r") as zf:
            img_names = _list_cbz_image_names(zf)
            if not img_names:
                raise ValueError(f"Nenhuma imagem válida encontrada no CBZ: {input_path.name}")
            page_count = len(img_names)

            def _get_cbz_page(idx: int) -> np.ndarray:
                return _decode_cbz_image_rgb(zf.read(img_names[idx]), width)

            def _is_cbz_color(idx: int, img: np.ndarray) -> bool:
                if not grayscale:
                    return True
                if not keep_color_pages:
                    return False
                is_edge = (idx == 0) or (page_count > 1 and idx == page_count - 1)
                return page_has_real_color(img, low_threshold=is_edge)

            cover_rgb = enhance_page_for_psp(_get_cbz_page(0))
            _write_psphq_from_pages(
                output_path=output_path,
                page_count=page_count,
                get_page_rgb=_get_cbz_page,
                cover_rgb=cover_rgb,
                mode=mode,
                grayscale=grayscale,
                keep_color_pages=keep_color_pages,
                theme=theme,
                chapters=[],
                is_page_color_fn=_is_cbz_color,
                zlib_level=zlib_level,
                apply_sharpen=True,
                progress_cb=progress_cb,
            )
        return

    if ext == ".txt":
        raw_text = decode_text_bytes(input_path.read_bytes())
        html_bytes = txt_to_html_bytes(raw_text, input_path.stem)
        doc = fitz.open("html", html_bytes)
        try:
            doc.layout(rect=book_rect, fontsize=font_size)
            cover_rgb = generate_text_cover_rgb(input_path.stem, theme=theme)
            _write_psphq_from_pages(
                output_path=output_path,
                page_count=len(doc),
                get_page_rgb=lambda i: render_fitz_page_rgb(doc.load_page(i), width),
                cover_rgb=cover_rgb,
                mode="hq",
                grayscale=True,
                keep_color_pages=False,
                theme=theme,
                chapters=[],
                is_page_color_fn=lambda _i, _img: False,
                zlib_level=zlib_level,
                apply_sharpen=False,
                progress_cb=progress_cb,
            )
        finally:
            doc.close()
        return

    # .pdf, .epub ou .fb2 via PyMuPDF
    doc = fitz.open(str(input_path))
    try:
        if len(doc) == 0:
            raise ValueError("O arquivo não possui páginas.")

        p0_is_raster_cover = False
        cover_page_idx = 0
        pre_layout_cover: Optional[np.ndarray] = None

        if ext in (".epub", ".fb2"):
            for ci in range(min(3, len(doc))):
                pc = doc.load_page(ci)
                if len(pc.get_images()) > 0 and len(pc.get_text().strip()) < 80:
                    p0_is_raster_cover = True
                    cover_page_idx = ci
                    pre_layout_cover = enhance_page_for_psp(render_fitz_page_rgb(pc, 384))
                    break
            doc.layout(rect=book_rect, fontsize=font_size)

        page_count = len(doc)
        chapters = extract_toc_chapters(doc, page_count)
        use_sharpen = not (ext in (".epub", ".fb2") or is_book_mode)

        if pre_layout_cover is not None:
            cover_rgb = pre_layout_cover
        else:
            raw_c0 = render_fitz_page_rgb(doc.load_page(0), max(width, 384))
            cover_rgb = enhance_page_for_psp(raw_c0) if use_sharpen else raw_c0

        def _is_doc_color(idx: int, img: np.ndarray) -> bool:
            if not grayscale:
                return True
            if not keep_color_pages:
                return False
            if ext in (".epub", ".fb2"):
                if p0_is_raster_cover and idx == cover_page_idx:
                    return page_has_real_color(img, low_threshold=True) or True
                return page_has_real_color(img, low_threshold=(idx == 0))
            is_edge = (idx == 0) or (page_count > 1 and idx == page_count - 1)
            return page_has_real_color(img, low_threshold=is_edge)

        _write_psphq_from_pages(
            output_path=output_path,
            page_count=page_count,
            get_page_rgb=lambda i: render_fitz_page_rgb(doc.load_page(i), width),
            cover_rgb=cover_rgb,
            mode=mode,
            grayscale=grayscale,
            keep_color_pages=keep_color_pages,
            theme=theme,
            chapters=chapters,
            is_page_color_fn=_is_doc_color,
            zlib_level=zlib_level,
            apply_sharpen=use_sharpen,
            progress_cb=progress_cb,
        )
    finally:
        doc.close()


def convert_pdf_to_psphq(
    pdf_path: Path,
    output_path: Path,
    mode: str = "hq",
    width: int = 960,
    grayscale: bool = False,
    zlib_level: int = 6,
    progress_cb: Optional[Callable[[int, int], None]] = None,
) -> None:
    """Alias retrocompatível para conversão direta."""
    convert_to_psphq(
        input_path=pdf_path,
        output_path=output_path,
        mode=mode,
        width=width,
        grayscale=grayscale,
        zlib_level=zlib_level,
        progress_cb=progress_cb,
    )


def parse_args(argv: List[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Converte HQs/Mangás (.pdf, .cbz) e Livros (.epub, .txt, .fb2) "
            "para o formato .psphq v3 (PHQ3) do PSP."
        )
    )
    parser.add_argument(
        "input_file",
        type=Path,
        help="Arquivo de entrada (.pdf, .cbz, .epub, .txt, .fb2)",
    )
    parser.add_argument(
        "-o",
        "--output",
        type=Path,
        required=True,
        help="Caminho do arquivo .psphq de saída",
    )
    parser.add_argument(
        "--mode",
        choices=["hq", "manga"],
        default="hq",
        help="Direção de leitura: hq (esq->dir) ou manga (dir->esq). Padrão: hq",
    )
    parser.add_argument(
        "--width",
        type=int,
        default=None,
        help="Largura de renderização em pixels (padrão: 960 HQs, ou 480/272 livros 1:1)",
    )
    parser.add_argument(
        "--bw",
        action="store_true",
        help="Salva páginas monocromáticas em Grayscale 8-bit (GU_PSM_T8)",
    )
    parser.add_argument(
        "--keep-color-pages",
        dest="keep_color_pages",
        action="store_true",
        default=True,
        help="Mantém capa, contracapa e páginas com cor em BGR565 (padrão: ativado)",
    )
    parser.add_argument(
        "--no-keep-color-pages",
        dest="keep_color_pages",
        action="store_false",
        help="Força conversão de todas as páginas para 8-bit quando --bw ou --book",
    )
    parser.add_argument(
        "--book",
        action="store_true",
        help="Força perfil de livro (reflow para tela PSP, modo HQ e 8-bit)",
    )
    parser.add_argument(
        "--theme",
        choices=["white", "sepia", "gray", "black"],
        default="white",
        help="Tema de leitura para livros: white, sepia, gray ou black. Padrão: white",
    )
    parser.add_argument(
        "--dark",
        action="store_true",
        help="Atalho para --theme black (preto puro #000000)",
    )
    parser.add_argument(
        "--book-orient",
        choices=["horiz", "vert"],
        default="horiz",
        help="Orientação de reflow para livros: horiz (480x272) ou vert (272x480)",
    )
    parser.add_argument(
        "--book-scale",
        type=float,
        choices=[1.0, 1.5],
        default=1.0,
        help="Escala de resolução para livros: 1.0 (480x272) ou 1.5 (720x408)",
    )
    parser.add_argument(
        "--font-size",
        type=float,
        default=14.0,
        help="Tamanho da fonte no reflow de EPUB/TXT (12=pequena, 14=padrão, 17=grande)",
    )
    parser.add_argument(
        "--zlib-level",
        type=int,
        default=6,
        choices=range(1, 10),
        help="Nível de compressão zlib (1-9, padrão: 6)",
    )
    return parser.parse_args(argv)


def main(argv: List[str] | None = None) -> int:
    args = parse_args(argv)
    if args.width is not None and (args.width < 64 or args.width > 4096):
        print("Erro: --width deve estar entre 64 e 4096.", file=sys.stderr)
        return 2

    convert_to_psphq(
        input_path=args.input_file,
        output_path=args.output,
        mode=args.mode,
        width=args.width,
        grayscale=args.bw,
        keep_color_pages=args.keep_color_pages,
        book=args.book,
        theme=args.theme,
        dark_mode=args.dark,
        book_orient=args.book_orient,
        book_scale=args.book_scale,
        font_size=args.font_size,
        zlib_level=args.zlib_level,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
