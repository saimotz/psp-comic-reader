<div align="center">

<img src="docs/images/banner.png" alt="PSP Comic & Book Reader v3.0 Banner" width="100%" />

<br />

[![Plataforma](https://img.shields.io/badge/Plataforma-PSP%20(6.60%2B)-0070D1?style=for-the-badge)](https://github.com/)
[![Versão](https://img.shields.io/badge/Versão-3.0%20(PHQ3)-16A34A?style=for-the-badge)](format_spec.md)
[![Renderização](https://img.shields.io/badge/Render-sceGu%2060%20FPS%20%2B%20Swizzle-EA580C?style=for-the-badge)](#arquitetura-e-desempenho)
[![Licença](https://img.shields.io/badge/Licença-MIT-64748B?style=for-the-badge)](LICENSE)

**Leitor homebrew nativo de alta performance para HQs, Mangás e Livros Digitais no PlayStation Portable.**  
Renderização por hardware (`sceGu`) a **60 FPS** com memória estendida (64 MB), conversor gráfico para Windows com envio direto por USB/PPSSPP e suporte a `.pdf`, `.cbz`, `.epub`, `.txt` e `.fb2`.

[Recursos](#-recursos-principais) • [Capturas de Tela](#-capturas-de-tela) • [Instalação](#-instalação) • [Conversor Windows](#-conversor-windows-gui--drag-and-drop) • [Controles](#-controles-no-psp) • [Compilação](#-compilando-do-código-fonte)

</div>

---

## ✨ Recursos Principais

### No PlayStation Portable (`psp_reader`)
- **Motor Gráfico a 60 FPS (`sceGu` + 333 MHz):** texturas em VRAM com **Hardware Swizzle**, filtro bilinear e **textura Overview 512×512** para visualização de página inteira sem quedas de FPS.
- **Formato Streaming sob Demanda (`PHQ3`):** apenas os tiles `256×256` comprimidos com `zlib` da página atual são carregados em memória, permitindo ler edições de centenas de páginas sem travamentos.
- **Biblioteca em Grade de Capas (4×2) ou Lista:** miniaturas `128×256` em cores reais (`BGR565`), barras de progresso por edição, navegação por subpastas em `ms0:/HQ/` e suporte a acentos em português (`UTF-8`).
- **Sumário de Capítulos Integrado:** pressione `Select` durante a leitura para abrir o menu e pular diretamente para qualquer capítulo (extraído de `.epub` ou `TOC` de `.pdf`).
- **Leitura Inteligente Híbrida (`is_color`):** páginas em P&B usam `GU_PSM_T8` (8-bit ultraleve), enquanto capas, contracapas e páginas coloridas são preservadas automaticamente em `GU_PSM_5650` (16-bit).
- **Modos para Livros + Temas:** 4 paletas via CLUT de hardware (**Branco**, **Sépia**, **Cinza** e **Preto Puro `#000000`**), modo horizontal (`480×272`) e modo vertical pixel-perfect (`272×480` rotacionado com `□`).
- **Progresso Persistente e HUD Auto-ocultável:** salva automaticamente a página atual de cada título em `ms0:/HQ/.progress.dat`.

### No Windows (`converter`)
- **Interface Gráfica (`converter_gui.py`) com Simulador PSP:** pré-visualização em tempo real na proporção da tela do PSP, fila de conversão em lote e detecção automática de PSP conectado via USB ou PPSSPP.
- **Drag & Drop Instantâneo (`windows_drop.bat`):** arraste arquivos ou pastas inteiras com `.pdf`, `.cbz`, `.epub`, `.txt` ou `.fb2` diretamente para cima do `.bat`.
- **Nomes Seguros para FAT32 do PSP:** normaliza automaticamente acentos e caracteres especiais em subpastas e arquivos `.psphq` mantendo o título legível no leitor.

---

## 📸 Capturas de Tela

### XMB do PSP (Ícone UMD + Plano de Fundo)
<p align="center">
  <img src="docs/images/psp_xmb.png" alt="PSP Comic Reader na XMB do PSP" width="88%" />
</p>

### Biblioteca em Grade de Capas (4×2) com Progresso e Pastas
<p align="center">
  <img src="docs/images/psp_library_grid.png" alt="Biblioteca em Grade de Capas no PSP" width="88%" />
</p>

### Modos de Leitura, Temas (Preto Puro / Sépia), Sumário de Capítulos e HUD
<p align="center">
  <img src="docs/images/psp_reading_modes.png" alt="Modos de leitura com sumário e temas" width="96%" />
</p>

### Conversor Windows v3.0 (GUI + Simulador da Tela do PSP)
<p align="center">
  <img src="docs/images/windows_gui.png" alt="Conversor Windows com simulador PSP" width="88%" />
</p>

---

## 📦 Instalação

> **Pronto para jogar?** Baixe o pacote compilado na aba **[Releases](../../releases)** (`PSPComicReader-v3.0.zip`) — você não precisa compilar nada em C!

### 1. Instalar no PSP (ou PPSSPP)
1. Conecte o PSP ao PC via USB (ou abra a pasta `memstick` do PPSSPP).
2. Copie a pasta **`PSP/GAME/PSPComicReader/`** (contendo o `EBOOT.PBP`) para a raiz do Memory Stick do seu PSP:
   ```text
   ms0:/
   ├── PSP/
   │   └── GAME/
   │       └── PSPComicReader/
   │           └── EBOOT.PBP
   └── HQ/                     <-- Seus arquivos .psphq e subpastas ficam aqui
   ```
3. *(Opcional)* Crie a pasta `ms0:/HQ/` — o conversor do Windows também cria e organiza subpastas automaticamente ao transferir.

> **Compatibilidade:** PSP 2000, PSP 3000, PSP Go e PSP Street com CFW (6.60 / 6.61 PRO, ME ou ARK-4), além do emulador **PPSSPP**. O homebrew utiliza `PSP_LARGE_MEMORY = 1` (memória estendida de 64 MB).

---

## 🖥️ Conversor Windows (GUI & Drag-and-Drop)

O conversor transforma seus arquivos em `.psphq` (formato `PHQ3`) com tiles prontos para a GPU do PSP.

### Passo 1 — Configuração única
1. Certifique-se de ter **Python 3.10+** instalado no Windows.
2. Entre na pasta `converter/` e execute **`setup_windows.bat`** com um duplo clique. Ele cria o ambiente virtual (`.venv`) e instala `PyMuPDF`, `Pillow` e `numpy` automaticamente.

### Passo 2 — Converter e enviar ao PSP
Você pode usar de **dois jeitos**:

1. **Interface Visual (Recomendado):**
   - Execute **`windows_drop.bat`** (sem argumentos) ou rode `python converter/converter_gui.py`.
   - Adicione arquivos (`.pdf`, `.cbz`, `.epub`, `.txt`, `.fb2`) ou pastas inteiras na fila.
   - Escolha o perfil (**HQ Colorida**, **HQ P&B**, **Mangá P&B**, **Mangá Colorido** ou **Livro Digital**), ajuste fonte/tema/orientação olhando no simulador PSP e clique em **Converter Agora**.
   - Se o PSP estiver conectado via USB, o destino `ms0:/HQ` é detectado automaticamente!

2. **Arrastar e Soltar (Drag & Drop):**
   - Arraste um ou mais arquivos/pastas diretamente sobre **`converter/windows_drop.bat`**.

### Passo 3 — Uso avançado via linha de comando (`convert_pdf.py`)
```bash
# HQ colorida padrão (960px, leitura Esq -> Dir)
python converter/convert_pdf.py "invencivel_01.pdf" -o "Invencivel 01.psphq" --mode hq

# Mangá P&B preservando capa e páginas coloridas (leitura Dir -> Esq)
python converter/convert_pdf.py "akira_01.cbz" -o "Akira 01.psphq" --mode manga --bw --keep-color-pages

# Livro EPUB em resolução nativa 1:1 vertical (272x480) com tema Preto Puro
python converter/convert_pdf.py "dom_casmurro.epub" -o "Dom Casmurro.psphq" --book --book-orient vert --theme black --font-size 14
```

<details>
<summary>Ver todas as opções da CLI (<code>convert_pdf.py</code>)</summary>

| Opção | Valores | Padrão | Descrição |
|---|---|---|---|
| `--mode` | `hq`, `manga` | `hq` | Direção de leitura (`hq` = Esq→Dir, `manga` = Dir→Esq) |
| `--width` | `64..4096` | `960` (HQ) / nativo (Livro) | Largura de renderização em pixels |
| `--bw` | flag | desativado | Converte páginas P&B para 8-bit (`GU_PSM_T8`) |
| `--keep-color-pages` / `--no-keep-color-pages` | flag | ativado | Preserva capa, contracapa e páginas coloridas em `BGR565` |
| `--book` | flag | desativado | Ativa reflow de livro para a tela do PSP + extração de capítulos |
| `--theme` | `white`, `sepia`, `gray`, `black` | `white` | Tema de cores para leitura 8-bit (`--dark` = atalho para `black`) |
| `--book-orient` | `horiz`, `vert` | `horiz` | Orientação do livro: `480×272` (`horiz`) ou `272×480` (`vert`) |
| `--book-scale` | `1.0`, `1.5` | `1.0` | Escala de nitidez para reflow (`1x` ultraleve ou `1.5x` zoom) |
| `--font-size` | float | `14.0` | Tamanho da fonte no reflow (`12` pequena, `14` padrão, `17` grande) |
| `--zlib-level` | `1..9` | `6` | Nível de compressão `zlib` dos tiles |

</details>

---

## 🎮 Controles no PSP

### Na Biblioteca (`ms0:/HQ/`)
| Botão | Ação |
|---|---|
| **D-Pad** | Navegar entre pastas e arquivos (Grade 4×2 ou Lista) |
| **`×` (Cruz)** | Abrir pasta ou iniciar leitura |
| **`○` (Bola)** | Voltar para a pasta anterior |
| **`□` (Quadrado)** | Alternar entre **Grade de Capas (4×2)** e **Lista + Prévia** |
| **`△` (Triângulo)** | Re-escanear pasta atual |
| **`Select`** | Retomar o livro/HQ aberto anteriormente |

### Durante a Leitura
| Botão | Ação |
|---|---|
| **`L` / `R`** | Página anterior / Próxima página |
| **Analógico / D-Pad** | Mover câmera com inércia suave (acompanha rotação automaticamente) |
| **`×` / `○`** | Aumentar zoom / Diminuir zoom |
| **`□` (Quadrado)** | Rotacionar página em **90°** (ideal para ler livros e páginas verticais com o PSP em pé) |
| **`△` (Triângulo)** | Alternar **Ajustar Página Inteira** ↔ **Ajustar à Largura** |
| **`Start`** | Exibir / ocultar barra superior e de informações (HUD auto-oculta em 2,5s) |
| **`Select`** | Abrir **Menu do Leitor** (Continuar, **Sumário de Capítulos**, Voltar à Biblioteca) |

---

## 🗂️ Estrutura do Repositório

```text
psp-comic-reader/
├── psp_reader/              # Código-fonte C99 do homebrew para PSP (sceGu)
│   ├── main.c               # Loop principal, clock 333 MHz, câmera e estados da UI
│   ├── format.h             # Estruturas binárias PHQ3 (Header, Capítulos, Páginas, Tiles)
│   ├── format_loader.c      # Leitura sob demanda, zlib, Overview 512x512 e hardware swizzle
│   ├── renderer.c           # Pipeline sceGu, CLUT de temas, renderização de tiles e grade
│   ├── ui.c                 # Browser Grade/Lista, fonte bitmap UTF-8 PT-BR, Sumário e HUD
│   ├── reader.h             # Constantes e tipos globais do aplicativo
│   ├── generate_assets.py   # Gerador em Python/Pillow para ICON0.PNG e PIC1.PNG
│   ├── ICON0.PNG            # Ícone oficial estilo capa UMD (144x80)
│   ├── PIC1.PNG             # Plano de fundo XMB (480x272)
│   └── Makefile             # Build PSPSDK (PSP_LARGE_MEMORY=1, FW 660)
├── converter/               # Ferramentas de conversão para Windows / PC
│   ├── converter_gui.py     # Interface Tkinter com simulador da tela do PSP e fila USB
│   ├── auto_convert.py      # Orquestrador de conversão em lote + detecção USB/PPSSPP
│   ├── convert_pdf.py       # Motor de rasterização, reflow EPUB/TXT, capítulos e empacotamento PHQ3
│   ├── setup_windows.bat    # Instalador automático do ambiente Python (.venv)
│   ├── windows_drop.bat     # Atalho Drag-and-Drop / abertura da GUI no Windows
│   └── requirements.txt     # Dependências (PyMuPDF, Pillow, numpy)
├── docs/images/             # Imagens e capturas de tela da documentação
├── format_spec.md           # Especificação técnica completa do container PHQ3
├── LICENSE                  # Licença MIT
└── .gitignore
```

---

## ⚙️ Arquitetura e Desempenho

- **Formato Binário `PHQ3`:** cada página é fatiada em tiles `256×256` alinhados em potência de 2 e comprimidos individualmente com `zlib`. Veja todos os offsets em [format_spec.md](format_spec.md).
- **Overview + Swizzle:** ao abrir uma página, os tiles são swizzled para o layout nativo de cache da GPU do PSP e combinados em uma textura overview `512×512` em VRAM, garantindo **60 FPS** tanto em zoom máximo quanto em página inteira.

---

## 🛠️ Compilando do Código-Fonte

Caso queira compilar o `EBOOT.PBP` manualmente usando o **PSPSDK** (Linux, WSL ou MSYS2 com `pspdev`):

```bash
# 1. Configure as variáveis do pspdev no seu shell (ex: export PSPDEV=/usr/local/pspdev)
export PATH="$PSPDEV/bin:$PATH"

# 2. Entre na pasta do homebrew e compile
cd psp_reader
make clean && make
```

Isso gerará o arquivo **`EBOOT.PBP`** pronto para copiar em `ms0:/PSP/GAME/PSPComicReader/EBOOT.PBP`.

*(Opcional)* Para regenerar `ICON0.PNG` e `PIC1.PNG` em 4x supersampling (Lanczos):
```bash
python psp_reader/generate_assets.py
```

---

## 📄 Licença

Distribuído sob a licença **MIT**. Consulte [LICENSE](LICENSE) para mais detalhes.
