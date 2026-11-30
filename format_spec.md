# Especificação do Formato Binário `.psphq` (Versão 3 — `"PHQ3"`)

O formato `.psphq` v3 estende o container v2 mantendo carregamento rápido sob demanda, adicionando **formato de cor individual por página (`is_color`)**, **temas de leitura (`white`, `sepia`, `gray`, `black`)** e **tabela de capítulos/sumário (`PsphqChapterEntry`)**.

---

## 1. Convenções Gerais

- **Byte Order:** Little-endian.
- **Alinhamento:** Estruturas **packed** (`__attribute__((packed))` em C).
- **Offsets:** Absolutos em bytes a partir de `0x00000000`.
- **Tiles:** Fixos em `256 x 256` pixels, comprimidos individualmente com `zlib`.

---

## 2. Organização Geral do Arquivo (`PHQ3`)

```text
+-------------------------------------------------------+  0x00000000
| Header Global (36 bytes)                              |
+-------------------------------------------------------+  thumb_offset (0x00000024)
| Miniatura da Capa (zlib -> 128x256 BGR565 = 64 KiB)   |
+-------------------------------------------------------+  chapter_table_offset
| Tabela de Capítulos (chapter_count * 52 bytes)        |
+-------------------------------------------------------+  page_table_offset
| Tabela de Páginas (page_count * 16 bytes)             |
+-------------------------------------------------------+
| Por página (0..N-1):                                  |
|   - Tabela de Tiles (tiles_x * tiles_y * 8 bytes)     |
|   - Dados dos Tiles (streams zlib concatenados)       |
+-------------------------------------------------------+
```

---

## 3. Estruturas Binárias

### 3.1. Header Global (`36 bytes`)

Python `struct`: `"<4sHHIIIIHHHHI"` (`36` bytes)  
C struct: `PsphqHeader` (`sizeof(PsphqHeader) == 36`)

| Offset | Tamanho | Tipo C | `struct` | Campo | Descrição |
|---|---|---|---|---|---|
| `0x00` | 4 | `char[4]` | `4s` | `magic` | `"PHQ3"` (`0x50 0x48 0x51 0x33`) |
| `0x04` | 2 | `uint16_t` | `H` | `version` | `3` |
| `0x06` | 2 | `uint16_t` | `H` | `flags` | Campo de bits (`PSPHQ_FLAG_*` e tema) |
| `0x08` | 4 | `uint32_t` | `I` | `page_count` | Total de páginas (`>= 1`) |
| `0x0C` | 4 | `uint32_t` | `I` | `page_table_offset` | Offset absoluto da Tabela de Páginas |
| `0x10` | 4 | `uint32_t` | `I` | `thumb_offset` | Offset absoluto da miniatura da capa (`0` se ausente) |
| `0x14` | 4 | `uint32_t` | `I` | `thumb_compressed_size` | Tamanho comprimido da miniatura em bytes |
| `0x18` | 2 | `uint16_t` | `H` | `thumb_w` | Largura útil da capa (`1..128`) |
| `0x1A` | 2 | `uint16_t` | `H` | `thumb_h` | Altura útil da capa (`1..192`) |
| `0x1C` | 2 | `uint16_t` | `H` | `chapter_count` | Total de capítulos no sumário (`0..256`) |
| `0x1E` | 2 | `uint16_t` | `H` | `reserved` | Reservado (`0`) |
| `0x20` | 4 | `uint32_t` | `I` | `chapter_table_offset` | Offset absoluto da Tabela de Capítulos (`0` se `0`) |

#### Definição de `flags` (`uint16_t`)

| Bits | Máscara | Constante C | Significado |
|---|---|---|---|
| `0` | `0x0001` | `PSPHQ_FLAG_MANGA` | `0` = HQ (Esq → Dir), `1` = Mangá (Dir → Esq) |
| `1` | `0x0002` | `PSPHQ_FLAG_GRAYSCALE` | Perfil padrão: `0` = Colorido, `1` = 8-bit |
| `2` | `0x0004` | `PSPHQ_FLAG_KEEP_COLOR` | `1` = Preservação inteligente de páginas coloridas ativa |
| `3..5` | `0x0038` | `PSPHQ_THEME_MASK` | Tema para páginas 8-bit: `0`=White, `1`=Sepia, `2`=Gray, `3`=Black |
| `6..15` | `0xFFC0` | — | Reservados (`0`) |

---

### 3.2. Miniatura da Capa (`128 x 256` BGR565)

Sempre gerada a partir da capa original **em cores (`GU_PSM_5650`)**, independente do perfil/tema escolhido.

---

### 3.3. Tabela de Capítulos (`52 bytes` por capítulo)

Inicia em `chapter_table_offset` quando `chapter_count > 0`.

Python `struct`: `"<48sI"` (`52` bytes)  
C struct: `PsphqChapterEntry` (`sizeof(PsphqChapterEntry) == 52`)

| Offset rel. | Tamanho | Tipo C | `struct` | Campo | Descrição |
|---|---|---|---|---|---|
| `0x00` | 48 | `char[48]` | `48s` | `title` | Título UTF-8/ASCII terminado em `\0` |
| `0x30` | 4 | `uint32_t` | `I` | `page_index` | Índice 0-based da página inicial do capítulo |

---

### 3.4. Tabela de Páginas (`16 bytes` por página)

Inicia em `page_table_offset` com `page_count` entradas.

Python `struct`: `"<HHHHB3BI"` (`16` bytes)  
C struct: `PsphqPageEntry` (`sizeof(PsphqPageEntry) == 16`)

| Offset rel. | Tamanho | Tipo C | `struct` | Campo | Descrição |
|---|---|---|---|---|---|
| `0x00` | 2 | `uint16_t` | `H` | `width` | Largura renderizada da página (px) |
| `0x02` | 2 | `uint16_t` | `H` | `height` | Altura renderizada da página (px) |
| `0x04` | 2 | `uint16_t` | `H` | `tiles_x` | Colunas de tiles |
| `0x06` | 2 | `uint16_t` | `H` | `tiles_y` | Linhas de tiles |
| `0x08` | 1 | `uint8_t` | `B` | `is_color` | `1` = `GU_PSM_5650` (BGR565), `0` = `GU_PSM_T8` (8-bit) |
| `0x09` | 3 | `uint8_t[3]` | `3B` | `reserved` | Reservado (`0`) |
| `0x0C` | 4 | `uint32_t` | `I` | `tiles_offset` | Offset absoluto da Tabela de Tiles desta página |

---

### 3.5. Tabela de Tiles (`8 bytes` por tile) e Dados

Inalterado em relação à v2: `tiles_x * tiles_y` registros `{ uint32_t data_offset; uint32_t compressed_size; }` em ordem row-major.
- Páginas `is_color == 1`: `131.072` bytes/tile (`GU_PSM_5650` BGR565).
- Páginas `is_color == 0`: `65.536` bytes/tile (`GU_PSM_T8`, índice de luminância `0..255` mapeado na CLUT do tema no PSP).
