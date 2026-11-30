#!/usr/bin/env python3
r"""
Interface gráfica moderna (Tema Escuro, Tkinter puro) para o
PSP Comic & Book Reader v3.0 (PHQ3).

Aceita arquivos/pastas via drag-and-drop (argv) ou seleção pela interface,
com simulador em tempo real da tela do PSP (480x272 ou 272x480) e envio
automático para o PSP via USB (\PSP\GAME) ou PPSSPP (config.ini).
"""

from __future__ import annotations

import configparser
import queue
import sys
import threading
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk
from typing import List, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from auto_convert import (  # noqa: E402
    CONFIG_PATH,
    _normalize_memstick_root,
    _to_config_path,
    collect_jobs,
    detect_usb_psp_drive,
    resolve_destination_hq_dir,
)
from convert_pdf import BOOK_EXTS, convert_to_psphq  # noqa: E402

BG_ROOT = "#12161F"
BG_CARD = "#1A202C"
BG_INPUT = "#10141C"
BORDER_COL = "#2D3748"
FG_TEXT = "#E5E7EB"
FG_MUTED = "#9CA3AF"
ACCENT = "#3B82F6"
ACCENT_HOVER = "#2563EB"
SUCCESS = "#22C55E"

THEME_PREVIEWS = {
    "white": ("#FFFFFF", "#111111", "Branco"),
    "sepia": ("#F4ECD8", "#3A2E25", "Sépia"),
    "gray": ("#26282C", "#E2E4E8", "Cinza"),
    "black": ("#000000", "#D8DCE2", "Preto Puro"),
}


class PspConverterApp:
    def __init__(self, root: tk.Tk, initial_args: List[str]) -> None:
        self.root = root
        self.root.title("PSP Comic & Book Reader v3.0 — Conversor PHQ3")
        self.root.geometry("960x660")
        self.root.minsize(880, 610)
        self.root.configure(bg=BG_ROOT)

        self.jobs: List[Tuple[Path, Path]] = []
        self.converting = False
        self.msg_queue: queue.Queue = queue.Queue()

        dest_hq, dest_label = resolve_destination_hq_dir(interactive=False)
        self.dest_hq = dest_hq
        self.dest_label_var = tk.StringVar(value=dest_label)

        self.mode_var = tk.StringVar(value="hq_color")
        self.keep_color_var = tk.BooleanVar(value=True)
        self.orient_var = tk.StringVar(value="horiz")
        self.scale_var = tk.StringVar(value="1.0")
        self.font_size_var = tk.StringVar(value="14")
        self.theme_var = tk.StringVar(value="black")
        self.status_var = tk.StringVar(value="Adicione arquivos ou pastas para começar.")

        self._setup_styles()
        self._build_ui()

        if initial_args:
            self._add_paths(initial_args)
            if self.jobs and all(src.suffix.lower() in BOOK_EXTS for src, _ in self.jobs):
                self.mode_var.set("book")

        self._on_mode_change()
        self._redraw_simulator()
        self.root.after(60, self._poll_queue)

    def _setup_styles(self) -> None:
        style = ttk.Style()
        style.theme_use("clam")
        style.configure(".", background=BG_ROOT, foreground=FG_TEXT, font=("Segoe UI", 9))
        style.configure("Card.TFrame", background=BG_CARD)
        style.configure("Card.TLabel", background=BG_CARD, foreground=FG_TEXT)
        style.configure("Muted.TLabel", background=BG_CARD, foreground=FG_MUTED, font=("Segoe UI", 8))
        style.configure("Header.TLabel", background=BG_ROOT, foreground="#FFFFFF", font=("Segoe UI", 13, "bold"))
        style.configure("SubHeader.TLabel", background=BG_ROOT, foreground=FG_MUTED, font=("Segoe UI", 9))
        style.configure("CardTitle.TLabel", background=BG_CARD, foreground="#93C5FD", font=("Segoe UI", 10, "bold"))

        style.configure(
            "Dark.TRadiobutton",
            background=BG_CARD,
            foreground=FG_TEXT,
            font=("Segoe UI", 9),
        )
        style.map("Dark.TRadiobutton", background=[("active", BG_CARD)], foreground=[("disabled", "#6B7280")])

        style.configure(
            "Dark.TCheckbutton",
            background=BG_CARD,
            foreground=FG_TEXT,
            font=("Segoe UI", 9),
        )
        style.map("Dark.TCheckbutton", background=[("active", BG_CARD)])

        style.configure(
            "Primary.TButton",
            background=ACCENT,
            foreground="#FFFFFF",
            font=("Segoe UI", 10, "bold"),
            padding=(14, 8),
            borderwidth=0,
        )
        style.map("Primary.TButton", background=[("active", ACCENT_HOVER), ("disabled", "#374151")])

        style.configure(
            "Secondary.TButton",
            background="#283142",
            foreground=FG_TEXT,
            font=("Segoe UI", 9),
            padding=(10, 5),
            borderwidth=0,
        )
        style.map("Secondary.TButton", background=[("active", "#364156")])

        style.configure(
            "Dark.Horizontal.TProgressbar",
            troughcolor=BG_INPUT,
            background=ACCENT,
            thickness=14,
            borderwidth=0,
        )

    def _build_ui(self) -> None:
        # Cabeçalho + barra de destino
        top = tk.Frame(self.root, bg=BG_ROOT, padx=16, pady=12)
        top.pack(fill="x")

        title_col = tk.Frame(top, bg=BG_ROOT)
        title_col.pack(side="left", fill="x", expand=True)
        ttk.Label(title_col, text="PSP Comic & Book Reader v3.0", style="Header.TLabel").pack(anchor="w")
        ttk.Label(
            title_col,
            text="Conversor PHQ3 • Suporte a .pdf, .cbz, .epub, .txt e .fb2",
            style="SubHeader.TLabel",
        ).pack(anchor="w")

        dest_box = tk.Frame(top, bg=BG_CARD, highlightbackground=BORDER_COL, highlightthickness=1, padx=10, pady=6)
        dest_box.pack(side="right")
        tk.Label(dest_box, text="Destino:", bg=BG_CARD, fg=FG_MUTED, font=("Segoe UI", 8)).pack(side="left", padx=(0, 6))
        tk.Label(dest_box, textvariable=self.dest_label_var, bg=BG_CARD, fg="#86EFAC", font=("Segoe UI", 9, "bold")).pack(side="left", padx=(0, 8))
        ttk.Button(dest_box, text="Detectar USB", style="Secondary.TButton", command=self._refresh_destination).pack(side="left", padx=(0, 4))
        ttk.Button(dest_box, text="Alterar...", style="Secondary.TButton", command=self._choose_destination).pack(side="left")

        # Corpo principal (2 colunas)
        body = tk.Frame(self.root, bg=BG_ROOT, padx=16, pady=4)
        body.pack(fill="both", expand=True)
        body.columnconfigure(0, weight=5)
        body.columnconfigure(1, weight=4)
        body.rowconfigure(0, weight=1)

        # ---- COLUNA ESQUERDA: Fila + Perfil + Opções ----
        left = tk.Frame(body, bg=BG_ROOT)
        left.grid(row=0, column=0, sticky="nsew", padx=(0, 10))

        # Card 1: Fila de arquivos
        q_card = tk.Frame(left, bg=BG_CARD, highlightbackground=BORDER_COL, highlightthickness=1, padx=12, pady=10)
        q_card.pack(fill="both", expand=True, pady=(0, 10))

        q_hdr = tk.Frame(q_card, bg=BG_CARD)
        q_hdr.pack(fill="x", pady=(0, 6))
        ttk.Label(q_hdr, text="Fila de Conversão", style="CardTitle.TLabel").pack(side="left")

        btn_bar = tk.Frame(q_hdr, bg=BG_CARD)
        btn_bar.pack(side="right")
        ttk.Button(btn_bar, text="+ Arquivos", style="Secondary.TButton", command=self._pick_files).pack(side="left", padx=2)
        ttk.Button(btn_bar, text="+ Pasta", style="Secondary.TButton", command=self._pick_folder).pack(side="left", padx=2)
        ttk.Button(btn_bar, text="Remover", style="Secondary.TButton", command=self._remove_selected).pack(side="left", padx=2)
        ttk.Button(btn_bar, text="Limpar", style="Secondary.TButton", command=self._clear_queue).pack(side="left", padx=2)

        list_frame = tk.Frame(q_card, bg=BG_INPUT)
        list_frame.pack(fill="both", expand=True)
        self.queue_list = tk.Listbox(
            list_frame,
            bg=BG_INPUT,
            fg=FG_TEXT,
            selectbackground=ACCENT,
            selectforeground="#FFFFFF",
            borderwidth=0,
            highlightthickness=0,
            font=("Consolas", 9),
            height=7,
        )
        sb = ttk.Scrollbar(list_frame, orient="vertical", command=self.queue_list.yview)
        self.queue_list.configure(yscrollcommand=sb.set)
        self.queue_list.pack(side="left", fill="both", expand=True, padx=4, pady=4)
        sb.pack(side="right", fill="y")

        # Card 2: Perfil & Opções
        opt_card = tk.Frame(left, bg=BG_CARD, highlightbackground=BORDER_COL, highlightthickness=1, padx=12, pady=10)
        opt_card.pack(fill="x")

        ttk.Label(opt_card, text="Perfil de Conversão", style="CardTitle.TLabel").pack(anchor="w", pady=(0, 6))

        modes_row = tk.Frame(opt_card, bg=BG_CARD)
        modes_row.pack(fill="x", pady=(0, 6))
        modes = [
            ("HQ Colorida", "hq_color"),
            ("Mangá P&B", "manga_bw"),
            ("Mangá Colorido", "manga_color"),
            ("HQ P&B", "hq_bw"),
            ("Livro Digital", "book"),
        ]
        for idx, (lbl, val) in enumerate(modes):
            rb = ttk.Radiobutton(
                modes_row,
                text=lbl,
                value=val,
                variable=self.mode_var,
                style="Dark.TRadiobutton",
                command=self._on_mode_change,
            )
            rb.grid(row=idx // 3, column=idx % 3, sticky="w", padx=(0, 14), pady=2)

        ttk.Checkbutton(
            opt_card,
            text="Manter capa e páginas coloridas em cores (BGR565)",
            variable=self.keep_color_var,
            style="Dark.TCheckbutton",
        ).pack(anchor="w", pady=(2, 8))

        # Sub-painel Livro Digital
        self.book_frame = tk.Frame(opt_card, bg="#141923", highlightbackground="#2A3447", highlightthickness=1, padx=10, pady=8)
        self.book_frame.pack(fill="x")
        tk.Label(self.book_frame, text="Opções de Livro Digital", bg="#141923", fg="#93C5FD", font=("Segoe UI", 9, "bold")).grid(
            row=0, column=0, columnspan=4, sticky="w", pady=(0, 6)
        )

        # Orientação
        tk.Label(self.book_frame, text="Orientação:", bg="#141923", fg=FG_MUTED, font=("Segoe UI", 8)).grid(row=1, column=0, sticky="w", pady=2)
        self.book_widgets: List[tk.Widget] = []
        for col, (lbl, val) in enumerate([("Horizontal (480x272)", "horiz"), ("Vertical (272x480)", "vert")], start=1):
            w = ttk.Radiobutton(
                self.book_frame,
                text=lbl,
                value=val,
                variable=self.orient_var,
                style="Dark.TRadiobutton",
                command=self._on_book_param_change,
            )
            w.grid(row=1, column=col, sticky="w", padx=6, pady=2)
            self.book_widgets.append(w)

        # Resolução
        tk.Label(self.book_frame, text="Resolução:", bg="#141923", fg=FG_MUTED, font=("Segoe UI", 8)).grid(row=2, column=0, sticky="w", pady=2)
        self.res_1x_rb = ttk.Radiobutton(
            self.book_frame, text="1x (480x272 - Ultra Leve)", value="1.0",
            variable=self.scale_var, style="Dark.TRadiobutton", command=self._on_book_param_change,
        )
        self.res_15x_rb = ttk.Radiobutton(
            self.book_frame, text="1.5x (720x408 - Zoom Nítido)", value="1.5",
            variable=self.scale_var, style="Dark.TRadiobutton", command=self._on_book_param_change,
        )
        self.res_1x_rb.grid(row=2, column=1, sticky="w", padx=6, pady=2)
        self.res_15x_rb.grid(row=2, column=2, sticky="w", padx=6, pady=2)
        self.book_widgets.extend([self.res_1x_rb, self.res_15x_rb])

        # Fonte
        tk.Label(self.book_frame, text="Fonte:", bg="#141923", fg=FG_MUTED, font=("Segoe UI", 8)).grid(row=3, column=0, sticky="w", pady=2)
        font_box = tk.Frame(self.book_frame, bg="#141923")
        font_box.grid(row=3, column=1, columnspan=3, sticky="w")
        for lbl, val in [("Pequena (12)", "12"), ("Padrão PSP (14)", "14"), ("Grande (17)", "17")]:
            w = ttk.Radiobutton(
                font_box, text=lbl, value=val, variable=self.font_size_var,
                style="Dark.TRadiobutton", command=self._on_book_param_change,
            )
            w.pack(side="left", padx=(6, 10))
            self.book_widgets.append(w)

        # Tema
        tk.Label(self.book_frame, text="Tema:", bg="#141923", fg=FG_MUTED, font=("Segoe UI", 8)).grid(row=4, column=0, sticky="w", pady=2)
        theme_box = tk.Frame(self.book_frame, bg="#141923")
        theme_box.grid(row=4, column=1, columnspan=3, sticky="w")
        for key in ("white", "sepia", "gray", "black"):
            w = ttk.Radiobutton(
                theme_box, text=THEME_PREVIEWS[key][2], value=key,
                variable=self.theme_var, style="Dark.TRadiobutton", command=self._on_book_param_change,
            )
            w.pack(side="left", padx=(6, 10))
            self.book_widgets.append(w)

        # ---- COLUNA DIREITA: Simulador Visual da Tela do PSP + Ação ----
        right = tk.Frame(body, bg=BG_ROOT)
        right.grid(row=0, column=1, sticky="nsew")

        sim_card = tk.Frame(right, bg=BG_CARD, highlightbackground=BORDER_COL, highlightthickness=1, padx=12, pady=10)
        sim_card.pack(fill="both", expand=True, pady=(0, 10))

        ttk.Label(sim_card, text="Simulador Visual da Tela do PSP", style="CardTitle.TLabel").pack(anchor="w")
        self.sim_subtitle = ttk.Label(sim_card, text="", style="Muted.TLabel")
        self.sim_subtitle.pack(anchor="w", pady=(0, 8))

        self.sim_canvas = tk.Canvas(sim_card, bg="#0D1117", highlightthickness=0)
        self.sim_canvas.pack(fill="both", expand=True)
        self.sim_canvas.bind("<Configure>", lambda _e: self._redraw_simulator())

        # Rodapé de ação + progresso
        act_card = tk.Frame(right, bg=BG_CARD, highlightbackground=BORDER_COL, highlightthickness=1, padx=12, pady=10)
        act_card.pack(fill="x")

        ttk.Label(act_card, textvariable=self.status_var, style="Card.TLabel").pack(anchor="w", pady=(0, 6))
        self.progress = ttk.Progressbar(act_card, style="Dark.Horizontal.TProgressbar", mode="determinate", maximum=100)
        self.progress.pack(fill="x", pady=(0, 10))

        self.convert_btn = ttk.Button(act_card, text="Converter Agora (.psphq)", style="Primary.TButton", command=self._start_conversion)
        self.convert_btn.pack(fill="x")

    def _on_mode_change(self) -> None:
        is_book = self.mode_var.get() == "book"
        state = "normal" if is_book else "disabled"
        for w in self.book_widgets:
            w.configure(state=state)
        self._update_resolution_labels()
        self._redraw_simulator()

    def _on_book_param_change(self) -> None:
        self._update_resolution_labels()
        self._redraw_simulator()

    def _update_resolution_labels(self) -> None:
        if self.orient_var.get() == "vert":
            self.res_1x_rb.configure(text="1x (272x480 - Ultra Leve)")
            self.res_15x_rb.configure(text="1.5x (408x720 - Zoom Nítido)")
        else:
            self.res_1x_rb.configure(text="1x (480x272 - Ultra Leve)")
            self.res_15x_rb.configure(text="1.5x (720x408 - Zoom Nítido)")

    def _redraw_simulator(self) -> None:
        c = self.sim_canvas
        c.delete("all")
        cw = max(200, c.winfo_width())
        ch = max(180, c.winfo_height())

        mode = self.mode_var.get()
        is_book = mode == "book"
        is_vert = is_book and self.orient_var.get() == "vert"

        if is_vert:
            scr_w = int(min(cw - 48, (ch - 36) * (272.0 / 480.0)))
            scr_h = int(scr_w * (480.0 / 272.0))
            self.sim_subtitle.configure(
                text=f"Modo Livro Vertical • {272 if self.scale_var.get()=='1.0' else 408}x{480 if self.scale_var.get()=='1.0' else 720}"
            )
        else:
            scr_w = int(min(cw - 32, (ch - 36) * (480.0 / 272.0)))
            scr_h = int(scr_w * (272.0 / 480.0))
            if is_book:
                self.sim_subtitle.configure(
                    text=f"Modo Livro Horizontal • {480 if self.scale_var.get()=='1.0' else 720}x{272 if self.scale_var.get()=='1.0' else 408}"
                )
            else:
                self.sim_subtitle.configure(text="Pré-visualização da tela PSP (480x272)")

        x0 = (cw - scr_w) // 2
        y0 = (ch - scr_h) // 2
        x1 = x0 + scr_w
        y1 = y0 + scr_h

        # Moldura externa estilizada do PSP
        c.create_rectangle(x0 - 10, y0 - 10, x1 + 10, y1 + 10, fill="#090B10", outline="#374151", width=2)

        if is_book:
            theme_key = self.theme_var.get()
            bg_hex, fg_hex, _ = THEME_PREVIEWS.get(theme_key, THEME_PREVIEWS["white"])
            c.create_rectangle(x0, y0, x1, y1, fill=bg_hex, outline="#4B5563", width=1)

            fsize_pt = float(self.font_size_var.get())
            px_scale = scr_w / (272.0 if is_vert else 480.0)
            sim_px = max(7, int(round(fsize_pt * px_scale * 0.85)))

            pad_x = max(6, int(round(12 * px_scale)))
            pad_y = max(6, int(round(10 * px_scale)))

            c.create_text(
                x0 + pad_x,
                y0 + pad_y,
                anchor="nw",
                text="Capítulo I — O Leitor Portátil",
                fill=fg_hex,
                font=("Arial", max(8, int(round(sim_px * 1.15))), "bold"),
            )
            c.create_line(x0 + pad_x, y0 + pad_y + sim_px * 1.7, x1 - pad_x, y0 + pad_y + sim_px * 1.7, fill="#6B7280")

            sample = (
                "  Naquela tarde silenciosa de outono, João caminhava pela antiga "
                "biblioteca observando as lombadas douradas e pensando em quantas "
                "histórias cabiam em pequenos volumes portáteis.\n\n"
                "  A leitura fluía com nitidez e conforto visual na tela do PSP, "
                "com acentuação completa: ç, á, à, â, ã, é, ê, í, ó, ô, õ, ú."
            )
            c.create_text(
                x0 + pad_x,
                y0 + pad_y + sim_px * 2.3,
                anchor="nw",
                width=max(40, scr_w - pad_x * 2),
                text=sample,
                fill=fg_hex,
                font=("Arial", sim_px),
            )
        else:
            # Preview visual de HQ/Mangá
            is_bw = mode in ("manga_bw", "hq_bw")
            is_manga = mode in ("manga_bw", "manga_color")
            c.create_rectangle(x0, y0, x1, y1, fill="#1E2430", outline="#4B5563")
            pw = int(scr_w * 0.36)
            px0 = (x0 + x1 - pw) // 2
            c.create_rectangle(px0, y0 + 8, px0 + pw, y1 - 8, fill="#D1D5DB" if is_bw else "#E5E7EB", outline="#111827", width=2)
            # Quadros internos simulados
            c.create_rectangle(px0 + 6, y0 + 14, px0 + pw - 6, y0 + (y1 - y0) // 2 - 4, fill="#9CA3AF" if is_bw else "#60A5FA", outline="#111827")
            c.create_rectangle(px0 + 6, y0 + (y1 - y0) // 2 + 2, px0 + pw - 6, y1 - 14, fill="#6B7280" if is_bw else "#F59E0B", outline="#111827")
            arrow = "← Direita para Esquerda (Mangá)" if is_manga else "Esquerda para Direita (HQ) →"
            c.create_text((x0 + x1) // 2, y1 - 8, anchor="s", text=arrow, fill="#93C5FD", font=("Segoe UI", 8, "bold"))

    def _add_paths(self, raw_paths: List[str]) -> None:
        new_jobs = collect_jobs(raw_paths)
        existing = {src for src, _ in self.jobs}
        added = 0
        for src, rel in new_jobs:
            if src not in existing:
                existing.add(src)
                self.jobs.append((src, rel))
                self.queue_list.insert("end", f"{src.name}  ->  HQ\\{rel}")
                added += 1
        self.status_var.set(f"{len(self.jobs)} arquivo(s) na fila.")
        if added and all(src.suffix.lower() in BOOK_EXTS for src, _ in self.jobs):
            self.mode_var.set("book")
            self._on_mode_change()

    def _pick_files(self) -> None:
        files = filedialog.askopenfilenames(
            title="Selecionar HQs, Mangás ou Livros",
            filetypes=[
                ("Compatíveis (PDF, CBZ, EPUB, TXT, FB2)", "*.pdf *.cbz *.epub *.txt *.fb2"),
                ("Todos os arquivos", "*.*"),
            ],
        )
        if files:
            self._add_paths(list(files))

    def _pick_folder(self) -> None:
        folder = filedialog.askdirectory(title="Selecionar Pasta com PDFs / CBZs / Livros")
        if folder:
            self._add_paths([folder])

    def _remove_selected(self) -> None:
        sel = list(self.queue_list.curselection())
        for idx in reversed(sel):
            self.queue_list.delete(idx)
            del self.jobs[idx]
        self.status_var.set(f"{len(self.jobs)} arquivo(s) na fila.")

    def _clear_queue(self) -> None:
        self.queue_list.delete(0, "end")
        self.jobs.clear()
        self.status_var.set("Fila limpa.")

    def _refresh_destination(self) -> None:
        usb_hq = detect_usb_psp_drive()
        if usb_hq is not None:
            usb_hq.mkdir(parents=True, exist_ok=True)
            self.dest_hq = usb_hq
            self.dest_label_var.set(f"PSP via USB ({usb_hq})")
        else:
            dest_hq, dest_label = resolve_destination_hq_dir(interactive=False)
            self.dest_hq = dest_hq
            self.dest_label_var.set(dest_label)

    def _choose_destination(self) -> None:
        chosen = filedialog.askdirectory(title="Selecionar pasta memstick do PPSSPP ou destino HQ")
        if not chosen:
            return
        memstick = _normalize_memstick_root(chosen)
        hq_dir = memstick / "HQ"
        hq_dir.mkdir(parents=True, exist_ok=True)

        cfg = configparser.ConfigParser()
        if CONFIG_PATH.is_file():
            cfg.read(CONFIG_PATH, encoding="utf-8")
        if not cfg.has_section("ppsspp"):
            cfg.add_section("ppsspp")
        cfg.set("ppsspp", "memstick_path", _to_config_path(memstick))
        with open(CONFIG_PATH, "w", encoding="utf-8") as f:
            cfg.write(f)

        self.dest_hq = hq_dir
        self.dest_label_var.set(f"Personalizado ({hq_dir})")

    def _start_conversion(self) -> None:
        if self.converting:
            return
        if not self.jobs:
            messagebox.showwarning("Fila vazia", "Adicione pelo menos um arquivo (.pdf, .cbz, .epub, .txt).")
            return

        self.converting = True
        self.convert_btn.configure(state="disabled")
        self.progress["value"] = 0

        mode_key = self.mode_var.get()
        is_book = mode_key == "book"
        mode = "manga" if mode_key in ("manga_bw", "manga_color") else "hq"
        grayscale = mode_key in ("manga_bw", "hq_bw", "book")
        keep_color = bool(self.keep_color_var.get())
        theme = self.theme_var.get() if is_book else "white"
        orient = self.orient_var.get()
        scale = float(self.scale_var.get())
        font_size = float(self.font_size_var.get())
        jobs_snapshot = list(self.jobs)
        dest_hq = self.dest_hq

        def worker() -> None:
            ok = 0
            errors: List[str] = []
            total_jobs = len(jobs_snapshot)

            for idx, (src_file, rel_out) in enumerate(jobs_snapshot, start=1):
                out_file = dest_hq / rel_out

                def on_page(cur: int, tot: int) -> None:
                    frac = ((idx - 1) + (cur / float(max(1, tot)))) / float(total_jobs)
                    self.msg_queue.put(("progress", frac * 100.0, f"[{idx}/{total_jobs}] {src_file.name} — pág {cur}/{tot}"))

                self.msg_queue.put(("progress", ((idx - 1) / float(total_jobs)) * 100.0, f"[{idx}/{total_jobs}] Abrindo {src_file.name}..."))
                try:
                    convert_to_psphq(
                        input_path=src_file,
                        output_path=out_file,
                        mode=mode,
                        grayscale=grayscale,
                        keep_color_pages=keep_color,
                        book=is_book,
                        theme=theme,
                        book_orient=orient,
                        book_scale=scale,
                        font_size=font_size,
                        progress_cb=on_page,
                    )
                    ok += 1
                except Exception as exc:
                    errors.append(f"{src_file.name}: {exc}")

            self.msg_queue.put(("done", ok, errors, str(dest_hq)))

        threading.Thread(target=worker, daemon=True).start()

    def _poll_queue(self) -> None:
        try:
            while True:
                msg = self.msg_queue.get_nowait()
                kind = msg[0]
                if kind == "progress":
                    _, pct, text = msg
                    self.progress["value"] = pct
                    self.status_var.set(text)
                elif kind == "done":
                    _, ok, errors, dest = msg
                    self.converting = False
                    self.convert_btn.configure(state="normal")
                    self.progress["value"] = 100.0 if not errors else self.progress["value"]
                    if errors:
                        self.status_var.set(f"Concluído com {len(errors)} erro(s). Convertidos: {ok}.")
                        messagebox.showerror("Erros na conversão", "\n".join(errors[:5]))
                    else:
                        self.status_var.set(f"Concluído! {ok} arquivo(s) enviados para {dest}")
                        messagebox.showinfo("Sucesso", f"{ok} arquivo(s) convertidos com sucesso para:\n{dest}")
        except queue.Empty:
            pass
        self.root.after(60, self._poll_queue)


def main(argv: List[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    root = tk.Tk()
    PspConverterApp(root, args)
    root.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
