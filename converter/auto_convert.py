#!/usr/bin/env python3
r"""
Conversor em lote Drag-and-Drop para Windows:
Recebe HQs/Mangás (.pdf, .cbz), Livros (.epub, .txt, .fb2) ou pastas arrastadas
para o windows_drop.bat, detecta automaticamente o PSP via USB (\PSP\GAME) ou o
memstick do PPSSPP (config.ini), converte para .psphq (PHQ2) com nomes ASCII
e envia para <DESTINO>\HQ\.
"""

from __future__ import annotations

import configparser
import ctypes
import os
import re
import string
import subprocess
import sys
import unicodedata
from pathlib import Path
from typing import List, Optional, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
CONFIG_PATH = SCRIPT_DIR / "config.ini"

if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from convert_pdf import BOOK_EXTS, SUPPORTED_EXTS, convert_to_psphq  # noqa: E402


def _is_wsl() -> bool:
    return os.name != "nt" and Path("/proc/sys/fs/binfmt_misc/WSLInterop").exists()


def _to_local_path(raw: str) -> Path:
    """Converte caminho do Windows (C:\\...) para caminho WSL (/mnt/c/...) se rodando no WSL."""
    cleaned = raw.strip().strip('"').strip("'")
    if _is_wsl() and len(cleaned) >= 2 and cleaned[1] == ":":
        res = subprocess.run(["wslpath", "-u", cleaned], capture_output=True, text=True)
        if res.returncode == 0 and res.stdout.strip():
            return Path(res.stdout.strip())
    return Path(cleaned).expanduser()


def _to_config_path(p: Path) -> str:
    """Normaliza para caminho Windows ao salvar no config.ini."""
    if _is_wsl():
        res = subprocess.run(["wslpath", "-w", str(p)], capture_output=True, text=True)
        if res.returncode == 0 and res.stdout.strip():
            return res.stdout.strip()
    return str(p)


def _normalize_memstick_root(path_str: str) -> Path:
    """Garante que o caminho aponte para a raiz do memstick (pai de PSP/GAME)."""
    p = _to_local_path(path_str)
    # Se o usuário colou ...\memstick\PSP ou ...\memstick\HQ, sobe para ...\memstick
    if p.name.upper() in ("PSP", "HQ") and p.parent.exists():
        if (p / "GAME").is_dir() or p.name.upper() == "HQ":
            return p.parent
    return p


def detect_usb_psp_drive() -> Optional[Path]:
    r"""
    Procura drives removíveis (ou leitores de cartão) no Windows que possuam \PSP\GAME.
    Retorna <DRIVE>:\HQ caso encontrado.
    """
    if _is_wsl():
        for letter in string.ascii_lowercase:
            if letter in ("a", "b", "c"):
                continue
            mnt = Path(f"/mnt/{letter}")
            if (mnt / "PSP" / "GAME").is_dir():
                return mnt / "HQ"
        return None

    if os.name != "nt":
        return None

    kernel32 = ctypes.windll.kernel32
    DRIVE_REMOVABLE = 2

    # Primeiro prioriza drives explicitamente removíveis
    for letter in string.ascii_uppercase:
        if letter in ("A", "B", "C"):
            continue
        root = f"{letter}:\\"
        if kernel32.GetDriveTypeW(root) == DRIVE_REMOVABLE:
            if (Path(root) / "PSP" / "GAME").is_dir():
                return Path(root) / "HQ"

    # Fallback: leitores USB/SD que o Windows reporta como fixos
    for letter in string.ascii_uppercase:
        if letter in ("A", "B", "C"):
            continue
        root = f"{letter}:\\"
        if os.path.isdir(root) and (Path(root) / "PSP" / "GAME").is_dir():
            return Path(root) / "HQ"

    return None


def _guess_ppsspp_memstick() -> Optional[Path]:
    """Tenta localizar pastas padrão do PPSSPP no Windows."""
    if _is_wsl():
        win_users = Path("/mnt/c/Users")
        if win_users.is_dir():
            for user_dir in win_users.iterdir():
                if not user_dir.is_dir():
                    continue
                for sub in ("Documents/PPSSPP/PSP/memstick", "Documentos/PPSSPP/PSP/memstick",
                            "AppData/Roaming/PPSSPP/PSP/memstick", "AppData/Local/PPSSPP/PSP/memstick"):
                    cand = user_dir / sub
                    if cand.is_dir():
                        return cand
        if Path("/mnt/c/PPSSPP/memstick").is_dir():
            return Path("/mnt/c/PPSSPP/memstick")
        return None

    home = Path.home()
    candidates = [
        home / "Documents" / "PPSSPP" / "PSP" / "memstick",
        home / "Documentos" / "PPSSPP" / "PSP" / "memstick",
        Path(os.environ.get("APPDATA", "")) / "PPSSPP" / "PSP" / "memstick",
        Path(os.environ.get("LOCALAPPDATA", "")) / "PPSSPP" / "PSP" / "memstick",
        Path("C:/PPSSPP/memstick"),
    ]
    for cand in candidates:
        if cand.is_dir():
            return cand
    return None


def resolve_destination_hq_dir(interactive: bool = True) -> Tuple[Path, str]:
    r"""
    Define o diretório destino (<DRIVE>:\HQ ou <memstick>\HQ).
    Lê/salva config.ini quando usar PPSSPP.
    """
    # 1) PSP conectado via USB tem prioridade
    usb_hq = detect_usb_psp_drive()
    if usb_hq is not None:
        usb_hq.mkdir(parents=True, exist_ok=True)
        return usb_hq, f"PSP via USB ({usb_hq})"

    # 2) PPSSPP configurado em config.ini
    cfg = configparser.ConfigParser()
    if CONFIG_PATH.is_file():
        cfg.read(CONFIG_PATH, encoding="utf-8")
        saved = cfg.get("ppsspp", "memstick_path", fallback="").strip()
        if saved:
            memstick = _normalize_memstick_root(saved)
            if memstick.exists():
                hq_dir = memstick / "HQ"
                hq_dir.mkdir(parents=True, exist_ok=True)
                return hq_dir, f"PPSSPP ({hq_dir})"

    # 3) Primeira configuração do PPSSPP
    guessed = _guess_ppsspp_memstick()
    if not interactive:
        if guessed is not None:
            hq_dir = guessed / "HQ"
            hq_dir.mkdir(parents=True, exist_ok=True)
            return hq_dir, f"PPSSPP ({hq_dir})"
        fallback = Path.home() / "Documents" / "PSP_HQ_Output"
        fallback.mkdir(parents=True, exist_ok=True)
        return fallback, f"Pasta Local ({fallback})"

    print("\n[Destino] Nenhum PSP detectado via USB (\\PSP\\GAME).")
    if guessed is not None:
        print(f"Pasta memstick do PPSSPP encontrada automaticamente:\n  {guessed}")
        ans = input("Pressione [Enter] para usar este caminho ou cole outro caminho do memstick: ").strip()
        chosen = _normalize_memstick_root(ans) if ans else guessed
    else:
        while True:
            ans = input(
                "Cole o caminho da pasta 'memstick' do PPSSPP "
                "(ex: C:\\Users\\SeuNome\\Documents\\PPSSPP\\PSP\\memstick): "
            ).strip()
            if not ans:
                continue
            chosen = _normalize_memstick_root(ans)
            if chosen.exists():
                break
            create = input(f"A pasta '{chosen}' não existe. Criar mesmo assim? [S/N]: ").strip().lower()
            if create in ("s", "sim", "y", "yes"):
                chosen.mkdir(parents=True, exist_ok=True)
                break

    if not cfg.has_section("ppsspp"):
        cfg.add_section("ppsspp")
    cfg.set("ppsspp", "memstick_path", _to_config_path(chosen))
    with open(CONFIG_PATH, "w", encoding="utf-8") as f:
        cfg.write(f)

    hq_dir = chosen / "HQ"
    hq_dir.mkdir(parents=True, exist_ok=True)
    return hq_dir, f"PPSSPP ({hq_dir})"


def sanitize_psp_name(name: str, fallback: str = "item") -> str:
    """
    Remove acentos e caracteres incompatíveis com FAT32 do PSP (ms0:),
    convertendo para ASCII puro (ex: 'Invencível - Cap. 1' -> 'Invencivel - Cap. 1').
    """
    pre = name.replace("–", "-").replace("—", "-").replace("’", "'").replace("‘", "'")
    normalized = unicodedata.normalize("NFKD", pre)
    ascii_only = normalized.encode("ascii", "ignore").decode("ascii")
    cleaned = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", ascii_only).strip(" .")
    cleaned = re.sub(r"\s+", " ", cleaned)
    return cleaned or fallback


def _sanitize_rel_psphq_path(rel_path: Path) -> Path:
    parts = [sanitize_psp_name(p, "pasta") for p in rel_path.parts[:-1]]
    stem = sanitize_psp_name(rel_path.stem, "comic")
    return Path(*parts, f"{stem}.psphq") if parts else Path(f"{stem}.psphq")


def collect_jobs(raw_args: List[str]) -> List[Tuple[Path, Path]]:
    """
    Recebe caminhos de arquivos (.pdf, .cbz, .epub, .txt, .fb2) ou pastas e retorna
    lista de (input_path, rel_output_path).
    Nomes de pastas e arquivos são normalizados para ASCII puro compatível com ms0: FAT32.
    """
    jobs: List[Tuple[Path, Path]] = []
    seen = set()

    for arg in raw_args:
        cleaned = arg.strip().strip('"').strip("'")
        if not cleaned:
            continue
        p = _to_local_path(cleaned)
        if not p.exists():
            print(f"[Aviso] Caminho ignorado (não encontrado): {p}")
            continue

        if p.is_file():
            if p.suffix.lower() in SUPPORTED_EXTS:
                rp = p.resolve()
                if rp not in seen:
                    seen.add(rp)
                    rel_out = _sanitize_rel_psphq_path(Path(f"{p.stem}.psphq"))
                    jobs.append((rp, rel_out))
            else:
                print(f"[Aviso] Formato não suportado ignorado: {p.name}")
        elif p.is_dir():
            files = sorted(
                (
                    f
                    for f in p.rglob("*")
                    if f.is_file() and f.suffix.lower() in SUPPORTED_EXTS
                ),
                key=lambda x: str(x).lower(),
            )
            if not files:
                print(f"[Aviso] Nenhum arquivo compatível encontrado na pasta: {p}")
                continue
            base_folder = Path(p.name)
            for src_file in files:
                rp = src_file.resolve()
                if rp in seen:
                    continue
                seen.add(rp)
                rel_inside = src_file.relative_to(p)
                rel_out = _sanitize_rel_psphq_path(
                    base_folder / rel_inside.with_suffix(".psphq")
                )
                jobs.append((rp, rel_out))

    return jobs


collect_pdf_jobs = collect_jobs


def ask_conversion_preset(
    all_books: bool = False,
) -> Tuple[str, bool, bool, bool, str]:
    """
    Pergunta o perfil numérico no console.
    Retorna (mode, grayscale, book, dark_mode, label).
    Se todos os arquivos forem livros (.epub/.txt/.fb2), sugere [5] no Enter.
    """
    default_choice = "5" if all_books else "1"
    tag_1 = " [Padrão - Enter]" if not all_books else ""
    tag_5 = " [Padrão - Enter]" if all_books else ""

    print("\nEscolha o perfil de conversão:")
    print(f"  [1] HQ Colorida (Esq->Dir, Cor){tag_1}")
    print("  [2] Mangá Preto e Branco (Dir->Esq, P&B)")
    print("  [3] Mangá Colorido (Dir->Esq, Cor)")
    print("  [4] HQ Preto e Branco (Esq->Dir, P&B)")
    print(f"  [5] Livro - Modo Claro (Reflow tela PSP, P&B){tag_5}")
    print("  [6] Livro - Modo Noturno (Reflow tela PSP, Fundo Escuro)")
    choice = input(f"Opção [{default_choice}]: ").strip() or default_choice

    if choice == "2":
        return "manga", True, False, False, "Mangá Preto e Branco"
    if choice == "3":
        return "manga", False, False, False, "Mangá Colorido"
    if choice == "4":
        return "hq", True, False, False, "HQ Preto e Branco"
    if choice == "5":
        return "hq", True, True, False, "Livro - Modo Claro"
    if choice == "6":
        return "hq", True, True, True, "Livro - Modo Noturno"
    return "hq", False, False, False, "HQ Colorida"


def ask_book_options() -> Tuple[str, float, str, float]:
    """Pergunta orientação 1:1, tamanho da letra, tema e escala para livros."""
    orient_in = input(
        "Orientação: [H] Horizontal (480x272) [Padrão]  |  [V] Vertical (272x480): "
    ).strip().lower()
    book_orient = "vert" if orient_in in ("v", "vert", "vertical") else "horiz"

    size_in = input(
        "Tamanho da letra: [1] Pequena (12)  |  [2] Padrão (14) [Enter]  |  [3] Grande (17): "
    ).strip().lower()
    if size_in in ("1", "p", "pequena"):
        font_size = 12.0
    elif size_in in ("3", "g", "grande"):
        font_size = 17.0
    else:
        font_size = 14.0

    theme_in = input(
        "Tema: [1] Branco  |  [2] Sépia  |  [3] Cinza  |  [4] Preto Puro [Enter=Branco]: "
    ).strip().lower()
    theme_map = {"1": "white", "2": "sepia", "3": "gray", "4": "black"}
    theme = theme_map.get(theme_in, "white")
    return book_orient, font_size, theme, 1.0


def main(argv: List[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)

    print("============================================================")
    print("   PSP Comic & Book Reader v3.0 - Conversor CLI (.psphq)")
    print("   Suporta: .pdf, .cbz, .epub, .txt, .fb2 (e pastas)")
    print("============================================================")

    if not args:
        print("\nDica: Você pode arrastar arquivos ou pastas direto para o windows_drop.bat!")
        manual = input("Cole aqui o caminho de um arquivo ou pasta para converter agora: ").strip()
        if not manual:
            return 0
        args = [manual]

    jobs = collect_jobs(args)
    if not jobs:
        print("\nNenhum arquivo compatível (.pdf, .cbz, .epub, .txt, .fb2) encontrado.")
        return 1

    all_books = all(src.suffix.lower() in BOOK_EXTS for src, _ in jobs)

    dest_hq, dest_label = resolve_destination_hq_dir()
    print(f"\nDestino selecionado: {dest_label}")
    print(f"Arquivos na fila:    {len(jobs)} arquivo(s)")
    for idx, (src, rel_out) in enumerate(jobs[:8], start=1):
        print(f"  {idx}. {src.name}  ->  HQ\\{rel_out}")
    if len(jobs) > 8:
        print(f"  ... e mais {len(jobs) - 8} arquivo(s)")

    mode, grayscale, book, dark_mode, preset_label = ask_conversion_preset(
        all_books=all_books
    )
    book_orient = "horiz"
    font_size = 14.0
    theme = "black" if dark_mode else "white"
    book_scale = 1.0
    if book:
        book_orient, font_size, chosen_theme, book_scale = ask_book_options()
        if not dark_mode:
            theme = chosen_theme
        print(f"\nIniciando conversão ({preset_label} | {book_orient} | Tema {theme} | Letra {font_size:g})...\n")
    else:
        print(f"\nIniciando conversão ({preset_label})...\n")

    ok = 0
    failed = 0
    for idx, (src_file, rel_out) in enumerate(jobs, start=1):
        out_file = dest_hq / rel_out
        print(f"=== [{idx}/{len(jobs)}] {src_file.name} ===")
        try:
            convert_to_psphq(
                input_path=src_file,
                output_path=out_file,
                mode=mode,
                grayscale=grayscale,
                keep_color_pages=True,
                book=book,
                theme=theme,
                dark_mode=dark_mode,
                book_orient=book_orient,
                book_scale=book_scale,
                font_size=font_size,
            )
            ok += 1
        except Exception as exc:
            failed += 1
            print(f"[ERRO] Falha ao converter {src_file.name}: {exc}", file=sys.stderr)

    print("\n============================================================")
    print(f"Finalizado! Convertidos: {ok} | Erros: {failed}")
    print(f"Pasta no PSP/PPSSPP: {dest_hq}")
    print("============================================================")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
