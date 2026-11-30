#ifndef PSPHQ_FORMAT_H
#define PSPHQ_FORMAT_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Constantes do formato .psphq (Versão 3 - "PHQ3")
 * Ver format_spec.md para especificação binária completa.
 * ========================================================================= */

#define PSPHQ_MAGIC_0 'P'
#define PSPHQ_MAGIC_1 'H'
#define PSPHQ_MAGIC_2 'Q'
#define PSPHQ_MAGIC_3 '3'

#define PSPHQ_VERSION 3u

/** Dimensão fixa dos tiles (potência de 2 obrigatória para sceGu). */
#define PSPHQ_TILE_SIZE   256u
#define PSPHQ_TILE_PIXELS (PSPHQ_TILE_SIZE * PSPHQ_TILE_SIZE)

/** Tamanhos descomprimidos por tile em bytes. */
#define PSPHQ_TILE_BYTES_5650 (PSPHQ_TILE_PIXELS * 2u) /* 131072 bytes (GU_PSM_5650) */
#define PSPHQ_TILE_BYTES_T8   (PSPHQ_TILE_PIXELS * 1u) /*  65536 bytes (GU_PSM_T8)   */

/** Dimensão fixa da textura de miniatura da capa (potência de 2, GU_PSM_5650). */
#define PSPHQ_THUMB_TEX_W  128u
#define PSPHQ_THUMB_TEX_H  256u
#define PSPHQ_THUMB_MAX_W  128u
#define PSPHQ_THUMB_MAX_H  192u
#define PSPHQ_THUMB_BYTES  (PSPHQ_THUMB_TEX_W * PSPHQ_THUMB_TEX_H * 2u) /* 65536 bytes */

#define PSPHQ_MAX_CHAPTERS      256u
#define PSPHQ_CHAPTER_TITLE_LEN 48u

/** Flags do Header Global (uint16_t). */
#define PSPHQ_FLAG_MANGA      (1u << 0) /* 0 = HQ (Esq->Dir), 1 = Mangá (Dir->Esq) */
#define PSPHQ_FLAG_GRAYSCALE  (1u << 1) /* Perfil padrão 8-bit */
#define PSPHQ_FLAG_KEEP_COLOR (1u << 2) /* Preserva capa/ilustrações em cores */
#define PSPHQ_THEME_SHIFT     3u
#define PSPHQ_THEME_MASK      (0x7u << PSPHQ_THEME_SHIFT)

typedef enum {
    PSPHQ_THEME_WHITE = 0,
    PSPHQ_THEME_SEPIA = 1,
    PSPHQ_THEME_GRAY  = 2,
    PSPHQ_THEME_BLACK = 3
} PsphqTheme;

#if defined(__GNUC__) || defined(__clang__)
#define PSPHQ_PACKED __attribute__((packed))
#else
#define PSPHQ_PACKED
#endif

/* =========================================================================
 * Estruturas binárias packed (little-endian)
 * ========================================================================= */

/**
 * Header Global do arquivo .psphq v3 (36 bytes).
 * Python struct: "<4sHHIIIIHHHHI"
 */
typedef struct PSPHQ_PACKED {
    char     magic[4];              /* "PHQ3" */
    uint16_t version;               /* 3 */
    uint16_t flags;                 /* Bitfield: PSPHQ_FLAG_* e tema */
    uint32_t page_count;            /* Total de páginas (>= 1) */
    uint32_t page_table_offset;     /* Offset absoluto da Tabela de Páginas */
    uint32_t thumb_offset;          /* Offset absoluto da capa zlib (0 se ausente) */
    uint32_t thumb_compressed_size; /* Tamanho comprimido da capa em bytes */
    uint16_t thumb_w;               /* Largura útil da capa (1..128) */
    uint16_t thumb_h;               /* Altura útil da capa (1..192) */
    uint16_t chapter_count;         /* Total de capítulos no sumário */
    uint16_t reserved;              /* Reservado (0) */
    uint32_t chapter_table_offset;  /* Offset absoluto da Tabela de Capítulos */
} PsphqHeader;

/**
 * Entrada da Tabela de Capítulos / Sumário (52 bytes).
 * Python struct: "<48sI"
 */
typedef struct PSPHQ_PACKED {
    char     title[PSPHQ_CHAPTER_TITLE_LEN]; /* Título UTF-8/ASCII terminado em \0 */
    uint32_t page_index;                     /* Índice 0-based da página inicial */
} PsphqChapterEntry;

/**
 * Entrada da Tabela de Páginas (16 bytes por página).
 * Python struct: "<HHHHB3BI"
 */
typedef struct PSPHQ_PACKED {
    uint16_t width;        /* Largura útil renderizada da página (px) */
    uint16_t height;       /* Altura útil renderizada da página (px) */
    uint16_t tiles_x;      /* Colunas de tiles: (width + 255) / 256 */
    uint16_t tiles_y;      /* Linhas de tiles: (height + 255) / 256 */
    uint8_t  is_color;     /* 1 = GU_PSM_5650 (BGR565), 0 = GU_PSM_T8 (8-bit) */
    uint8_t  reserved[3];  /* Reservado (0) */
    uint32_t tiles_offset; /* Offset absoluto da tabela PsphqTileEntry */
} PsphqPageEntry;

/**
 * Entrada da Tabela de Tiles em ordem row-major (8 bytes).
 * Índice: ty * tiles_x + tx.
 * Python struct: "<II"
 */
typedef struct PSPHQ_PACKED {
    uint32_t data_offset;     /* Offset absoluto do stream zlib */
    uint32_t compressed_size; /* Tamanho comprimido em bytes */
} PsphqTileEntry;

/* =========================================================================
 * Verificações estáticas de tamanho e offset (compatível com C99 e C11)
 * ========================================================================= */

#define PSPHQ_STATIC_ASSERT(cond, name) \
    typedef char psphq_static_assert_##name[(cond) ? 1 : -1]

PSPHQ_STATIC_ASSERT(sizeof(PsphqHeader)       == 36, header_size_must_be_36);
PSPHQ_STATIC_ASSERT(sizeof(PsphqChapterEntry) == 52, chapter_entry_size_must_be_52);
PSPHQ_STATIC_ASSERT(sizeof(PsphqPageEntry)    == 16, page_entry_size_must_be_16);
PSPHQ_STATIC_ASSERT(sizeof(PsphqTileEntry)    == 8,  tile_entry_size_must_be_8);

PSPHQ_STATIC_ASSERT(offsetof(PsphqHeader, page_table_offset)    == 12, header_page_table_off);
PSPHQ_STATIC_ASSERT(offsetof(PsphqHeader, chapter_count)        == 28, header_chapter_cnt_off);
PSPHQ_STATIC_ASSERT(offsetof(PsphqHeader, chapter_table_offset) == 32, header_chapter_tbl_off);
PSPHQ_STATIC_ASSERT(offsetof(PsphqPageEntry, is_color)          == 8,  page_is_color_off);
PSPHQ_STATIC_ASSERT(offsetof(PsphqPageEntry, tiles_offset)      == 12, page_tiles_off);

/* =========================================================================
 * Helpers inline
 * ========================================================================= */

static inline int psphq_header_is_valid(const PsphqHeader *hdr) {
    if (!hdr) return 0;
    return hdr->magic[0] == PSPHQ_MAGIC_0 &&
           hdr->magic[1] == PSPHQ_MAGIC_1 &&
           hdr->magic[2] == PSPHQ_MAGIC_2 &&
           hdr->magic[3] == PSPHQ_MAGIC_3 &&
           hdr->version == PSPHQ_VERSION &&
           hdr->page_count > 0 &&
           hdr->page_table_offset >= sizeof(PsphqHeader);
}

static inline int psphq_is_manga(uint16_t flags) {
    return (flags & PSPHQ_FLAG_MANGA) != 0;
}

static inline int psphq_is_grayscale(uint16_t flags) {
    return (flags & PSPHQ_FLAG_GRAYSCALE) != 0;
}

static inline int psphq_get_theme(uint16_t flags) {
    int t = (int)((flags & PSPHQ_THEME_MASK) >> PSPHQ_THEME_SHIFT);
    return (t >= PSPHQ_THEME_WHITE && t <= PSPHQ_THEME_BLACK) ? t : PSPHQ_THEME_WHITE;
}

static inline uint32_t psphq_page_tile_bytes(uint8_t is_color) {
    return is_color ? PSPHQ_TILE_BYTES_5650 : PSPHQ_TILE_BYTES_T8;
}

/**
 * Empacota RGB 8-bit para o formato nativo de 16-bit da GPU do PSP (GU_PSM_5650):
 * bits 0..4 = R, bits 5..10 = G, bits 11..15 = B (BGR565 little-endian).
 */
static inline uint16_t psphq_pack_psp5650(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((uint16_t)(b & 0xF8u) << 8) |
                      ((uint16_t)(g & 0xFCu) << 3) |
                      ((uint16_t)(r >> 3)));
}

#ifdef __cplusplus
}
#endif

#endif /* PSPHQ_FORMAT_H */
