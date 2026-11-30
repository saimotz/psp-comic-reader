#include "reader.h"

#include <math.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>
#include <stddef.h>
#include <string.h>

#define PSP_PI_2 1.5707963267948966f

typedef struct {
    float u, v;
    float x, y, z;
} TexVertex;

typedef struct {
    uint32_t color;
    float x, y, z;
} ColorVertex;

typedef struct {
    float u, v;
    uint32_t color;
    float x, y, z;
} FontVertex;

static unsigned int __attribute__((aligned(16))) gu_list[65536];
static uint32_t __attribute__((aligned(16))) theme_cluts[4][256];

/* Atlas de fonte 8x8 (16x8 células = 128x64 RGBA8888: 96 ASCII + acentos PT-BR) */
#define FONT_ATLAS_W   128
#define FONT_ATLAS_H   64
#define FONT_GLYPH_CNT 125
static uint32_t __attribute__((aligned(16))) font_atlas[FONT_ATLAS_W * FONT_ATLAS_H];
static uint8_t font_min_x[FONT_GLYPH_CNT];
static uint8_t font_draw_w[FONT_GLYPH_CNT];
static uint8_t font_adv_w[FONT_GLYPH_CNT];

static void *fbp0 = NULL;
static void *fbp1 = NULL;
static int   gu_initialized = 0;

/* Fonte 8x8: 0..95 ASCII (32..127), 96..124 acentos PT-BR e símbolos */
static const uint8_t font8x8_glyphs[FONT_GLYPH_CNT][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* 32 ' ' */
    {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00}, /* 33 '!' */
    {0x36,0x36,0x00,0x00,0x00,0x00,0x00,0x00}, /* 34 '"' */
    {0x36,0x36,0x7F,0x36,0x7F,0x36,0x36,0x00}, /* 35 '#' */
    {0x0C,0x3E,0x03,0x1E,0x30,0x1F,0x0C,0x00}, /* 36 '$' */
    {0x00,0x63,0x33,0x18,0x0C,0x66,0x63,0x00}, /* 37 '%' */
    {0x1C,0x36,0x1C,0x6E,0x3B,0x33,0x6E,0x00}, /* 38 '&' */
    {0x06,0x06,0x03,0x00,0x00,0x00,0x00,0x00}, /* 39 ''' */
    {0x18,0x0C,0x06,0x06,0x06,0x0C,0x18,0x00}, /* 40 '(' */
    {0x06,0x0C,0x18,0x18,0x18,0x0C,0x06,0x00}, /* 41 ')' */
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, /* 42 '*' */
    {0x00,0x0C,0x0C,0x3F,0x0C,0x0C,0x00,0x00}, /* 43 '+' */
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C,0x06}, /* 44 ',' */
    {0x00,0x00,0x00,0x3F,0x00,0x00,0x00,0x00}, /* 45 '-' */
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C,0x00}, /* 46 '.' */
    {0x60,0x30,0x18,0x0C,0x06,0x03,0x01,0x00}, /* 47 '/' */
    {0x3E,0x63,0x73,0x7B,0x6F,0x67,0x3E,0x00}, /* 48 '0' */
    {0x0C,0x0E,0x0C,0x0C,0x0C,0x0C,0x3F,0x00}, /* 49 '1' */
    {0x1E,0x33,0x30,0x1C,0x06,0x33,0x3F,0x00}, /* 50 '2' */
    {0x1E,0x33,0x30,0x1C,0x30,0x33,0x1E,0x00}, /* 51 '3' */
    {0x38,0x3C,0x36,0x33,0x7F,0x30,0x78,0x00}, /* 52 '4' */
    {0x3F,0x03,0x1F,0x30,0x30,0x33,0x1E,0x00}, /* 53 '5' */
    {0x1C,0x06,0x03,0x1F,0x33,0x33,0x1E,0x00}, /* 54 '6' */
    {0x3F,0x33,0x30,0x18,0x0C,0x0C,0x0C,0x00}, /* 55 '7' */
    {0x1E,0x33,0x33,0x1E,0x33,0x33,0x1E,0x00}, /* 56 '8' */
    {0x1E,0x33,0x33,0x3E,0x30,0x18,0x0E,0x00}, /* 57 '9' */
    {0x00,0x0C,0x0C,0x00,0x00,0x0C,0x0C,0x00}, /* 58 ':' */
    {0x00,0x0C,0x0C,0x00,0x00,0x0C,0x0C,0x06}, /* 59 ';' */
    {0x18,0x0C,0x06,0x03,0x06,0x0C,0x18,0x00}, /* 60 '<' */
    {0x00,0x00,0x3F,0x00,0x00,0x3F,0x00,0x00}, /* 61 '=' */
    {0x06,0x0C,0x18,0x30,0x18,0x0C,0x06,0x00}, /* 62 '>' */
    {0x1E,0x33,0x30,0x18,0x0C,0x00,0x0C,0x00}, /* 63 '?' */
    {0x3E,0x63,0x7B,0x7B,0x7B,0x03,0x1E,0x00}, /* 64 '@' */
    {0x0C,0x1E,0x33,0x33,0x3F,0x33,0x33,0x00}, /* 65 'A' */
    {0x3F,0x66,0x66,0x3E,0x66,0x66,0x3F,0x00}, /* 66 'B' */
    {0x3C,0x66,0x03,0x03,0x03,0x66,0x3C,0x00}, /* 67 'C' */
    {0x1F,0x36,0x66,0x66,0x66,0x36,0x1F,0x00}, /* 68 'D' */
    {0x7F,0x46,0x16,0x1E,0x16,0x46,0x7F,0x00}, /* 69 'E' */
    {0x7F,0x46,0x16,0x1E,0x16,0x06,0x0F,0x00}, /* 70 'F' */
    {0x3C,0x66,0x03,0x03,0x73,0x66,0x7C,0x00}, /* 71 'G' */
    {0x33,0x33,0x33,0x3F,0x33,0x33,0x33,0x00}, /* 72 'H' */
    {0x1E,0x0C,0x0C,0x0C,0x0C,0x0C,0x1E,0x00}, /* 73 'I' */
    {0x78,0x30,0x30,0x30,0x33,0x33,0x1E,0x00}, /* 74 'J' */
    {0x67,0x66,0x36,0x1E,0x36,0x66,0x67,0x00}, /* 75 'K' */
    {0x0F,0x06,0x06,0x06,0x46,0x66,0x7F,0x00}, /* 76 'L' */
    {0x63,0x77,0x7F,0x7F,0x6B,0x63,0x63,0x00}, /* 77 'M' */
    {0x63,0x67,0x6F,0x7B,0x73,0x63,0x63,0x00}, /* 78 'N' */
    {0x1C,0x36,0x63,0x63,0x63,0x36,0x1C,0x00}, /* 79 'O' */
    {0x3F,0x66,0x66,0x3E,0x06,0x06,0x0F,0x00}, /* 80 'P' */
    {0x1E,0x33,0x33,0x33,0x3B,0x1E,0x38,0x00}, /* 81 'Q' */
    {0x3F,0x66,0x66,0x3E,0x36,0x66,0x67,0x00}, /* 82 'R' */
    {0x1E,0x33,0x07,0x0E,0x38,0x33,0x1E,0x00}, /* 83 'S' */
    {0x3F,0x2D,0x0C,0x0C,0x0C,0x0C,0x1E,0x00}, /* 84 'T' */
    {0x33,0x33,0x33,0x33,0x33,0x33,0x3F,0x00}, /* 85 'U' */
    {0x33,0x33,0x33,0x33,0x33,0x1E,0x0C,0x00}, /* 86 'V' */
    {0x63,0x63,0x63,0x6B,0x7F,0x77,0x63,0x00}, /* 87 'W' */
    {0x63,0x63,0x36,0x1C,0x1C,0x36,0x63,0x00}, /* 88 'X' */
    {0x33,0x33,0x33,0x1E,0x0C,0x0C,0x1E,0x00}, /* 89 'Y' */
    {0x7F,0x63,0x31,0x18,0x4C,0x66,0x7F,0x00}, /* 90 'Z' */
    {0x1E,0x06,0x06,0x06,0x06,0x06,0x1E,0x00}, /* 91 '[' */
    {0x03,0x06,0x0C,0x18,0x30,0x60,0x40,0x00}, /* 92 '\' */
    {0x1E,0x18,0x18,0x18,0x18,0x18,0x1E,0x00}, /* 93 ']' */
    {0x08,0x1C,0x36,0x63,0x00,0x00,0x00,0x00}, /* 94 '^' */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, /* 95 '_' */
    {0x0C,0x0C,0x18,0x00,0x00,0x00,0x00,0x00}, /* 96 '`' */
    {0x00,0x00,0x1E,0x30,0x3E,0x33,0x6E,0x00}, /* 97 'a' */
    {0x07,0x06,0x06,0x3E,0x66,0x66,0x3B,0x00}, /* 98 'b' */
    {0x00,0x00,0x1E,0x33,0x03,0x33,0x1E,0x00}, /* 99 'c' */
    {0x38,0x30,0x30,0x3E,0x33,0x33,0x6E,0x00}, /* 100 'd' */
    {0x00,0x00,0x1E,0x33,0x3F,0x03,0x1E,0x00}, /* 101 'e' */
    {0x1C,0x36,0x06,0x0F,0x06,0x06,0x0F,0x00}, /* 102 'f' */
    {0x00,0x00,0x6E,0x33,0x33,0x3E,0x30,0x1F}, /* 103 'g' */
    {0x07,0x06,0x36,0x6E,0x66,0x66,0x67,0x00}, /* 104 'h' */
    {0x0C,0x00,0x0E,0x0C,0x0C,0x0C,0x1E,0x00}, /* 105 'i' */
    {0x30,0x00,0x30,0x30,0x30,0x33,0x33,0x1E}, /* 106 'j' */
    {0x07,0x06,0x66,0x36,0x1E,0x36,0x67,0x00}, /* 107 'k' */
    {0x0E,0x0C,0x0C,0x0C,0x0C,0x0C,0x1E,0x00}, /* 108 'l' */
    {0x00,0x00,0x33,0x7F,0x7F,0x6B,0x63,0x00}, /* 109 'm' */
    {0x00,0x00,0x1F,0x33,0x33,0x33,0x33,0x00}, /* 110 'n' */
    {0x00,0x00,0x1E,0x33,0x33,0x33,0x1E,0x00}, /* 111 'o' */
    {0x00,0x00,0x3B,0x66,0x66,0x3E,0x06,0x0F}, /* 112 'p' */
    {0x00,0x00,0x6E,0x33,0x33,0x3E,0x30,0x78}, /* 113 'q' */
    {0x00,0x00,0x3B,0x6E,0x66,0x06,0x0F,0x00}, /* 114 'r' */
    {0x00,0x00,0x3E,0x03,0x1E,0x30,0x1F,0x00}, /* 115 's' */
    {0x08,0x0C,0x3E,0x0C,0x0C,0x2C,0x18,0x00}, /* 116 't' */
    {0x00,0x00,0x33,0x33,0x33,0x33,0x6E,0x00}, /* 117 'u' */
    {0x00,0x00,0x33,0x33,0x33,0x1E,0x0C,0x00}, /* 118 'v' */
    {0x00,0x00,0x63,0x6B,0x7F,0x7F,0x36,0x00}, /* 119 'w' */
    {0x00,0x00,0x63,0x36,0x1C,0x36,0x63,0x00}, /* 120 'x' */
    {0x00,0x00,0x33,0x33,0x33,0x3E,0x30,0x1F}, /* 121 'y' */
    {0x00,0x00,0x3F,0x19,0x0C,0x26,0x3F,0x00}, /* 122 'z' */
    {0x38,0x0C,0x0C,0x07,0x0C,0x0C,0x38,0x00}, /* 123 '{' */
    {0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, /* 124 '|' */
    {0x07,0x0C,0x0C,0x38,0x0C,0x0C,0x07,0x00}, /* 125 '}' */
    {0x6E,0x3B,0x00,0x00,0x00,0x00,0x00,0x00}, /* 126 '~' */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* 127 DEL */
    /* Glifos extras PT-BR e símbolos (índices 96..124) */
    {0x18,0x0C,0x1E,0x30,0x3E,0x33,0x6E,0x00}, /* 96:  á */
    {0x06,0x0C,0x1E,0x30,0x3E,0x33,0x6E,0x00}, /* 97:  à */
    {0x0C,0x12,0x1E,0x30,0x3E,0x33,0x6E,0x00}, /* 98:  â */
    {0x16,0x2C,0x1E,0x30,0x3E,0x33,0x6E,0x00}, /* 99:  ã */
    {0x18,0x0C,0x1E,0x33,0x3F,0x03,0x1E,0x00}, /* 100: é */
    {0x0C,0x12,0x1E,0x33,0x3F,0x03,0x1E,0x00}, /* 101: ê */
    {0x18,0x0C,0x00,0x0E,0x0C,0x0C,0x1E,0x00}, /* 102: í */
    {0x18,0x0C,0x1E,0x33,0x33,0x33,0x1E,0x00}, /* 103: ó */
    {0x0C,0x12,0x1E,0x33,0x33,0x33,0x1E,0x00}, /* 104: ô */
    {0x16,0x2C,0x1E,0x33,0x33,0x33,0x1E,0x00}, /* 105: õ */
    {0x18,0x0C,0x33,0x33,0x33,0x33,0x6E,0x00}, /* 106: ú */
    {0x00,0x1E,0x33,0x03,0x33,0x1E,0x0C,0x06}, /* 107: ç */
    {0x18,0x0C,0x0C,0x1E,0x33,0x3F,0x33,0x33}, /* 108: Á */
    {0x06,0x0C,0x0C,0x1E,0x33,0x3F,0x33,0x33}, /* 109: À */
    {0x0C,0x12,0x0C,0x1E,0x33,0x3F,0x33,0x33}, /* 110: Â */
    {0x16,0x2C,0x0C,0x1E,0x33,0x3F,0x33,0x33}, /* 111: Ã */
    {0x18,0x0C,0x3F,0x06,0x1E,0x06,0x3F,0x00}, /* 112: É */
    {0x0C,0x12,0x3F,0x06,0x1E,0x06,0x3F,0x00}, /* 113: Ê */
    {0x18,0x0C,0x1E,0x0C,0x0C,0x0C,0x1E,0x00}, /* 114: Í */
    {0x18,0x0C,0x1C,0x36,0x36,0x36,0x1C,0x00}, /* 115: Ó */
    {0x0C,0x12,0x1C,0x36,0x36,0x36,0x1C,0x00}, /* 116: Ô */
    {0x16,0x2C,0x1C,0x36,0x36,0x36,0x1C,0x00}, /* 117: Õ */
    {0x18,0x0C,0x33,0x33,0x33,0x33,0x1E,0x00}, /* 118: Ú */
    {0x3C,0x66,0x03,0x03,0x66,0x3C,0x18,0x0C}, /* 119: Ç */
    {0x0C,0x12,0x12,0x0C,0x00,0x1E,0x00,0x00}, /* 120: º */
    {0x0C,0x12,0x1E,0x12,0x00,0x1E,0x00,0x00}, /* 121: ª */
    {0x0C,0x12,0x12,0x0C,0x00,0x00,0x00,0x00}, /* 122: ° */
    {0x00,0x00,0x0C,0x1E,0x1E,0x0C,0x00,0x00}, /* 123: • */
    {0x00,0x00,0x00,0x00,0x00,0x2A,0x2A,0x00}  /* 124: … */
};

static void build_font_atlas(void) {
    memset(font_atlas, 0, sizeof(font_atlas));
    for (int ch = 0; ch < FONT_GLYPH_CNT; ++ch) {
        int col = ch & 15;
        int row = ch >> 4;
        int base_x = col * 8;
        int base_y = row * 8;

        int min_x = 8;
        int max_x = -1;
        for (int py = 0; py < 8; ++py) {
            uint8_t bits = font8x8_glyphs[ch][py];
            for (int px = 0; px < 8; ++px) {
                int on = (bits & (1u << px)) != 0;
                if (on) {
                    if (px < min_x) min_x = px;
                    if (px > max_x) max_x = px;
                }
                font_atlas[(base_y + py) * FONT_ATLAS_W + (base_x + px)] =
                    on ? 0xFFFFFFFFu : 0x00FFFFFFu;
            }
        }

        if (max_x < min_x) {
            font_min_x[ch] = 0;
            font_draw_w[ch] = 0;
            font_adv_w[ch] = 4;
        } else {
            int w = max_x - min_x + 1;
            font_min_x[ch] = (uint8_t)min_x;
            font_draw_w[ch] = (uint8_t)w;
            font_adv_w[ch] = (uint8_t)(w + 1);
        }
    }
}

static uint32_t utf8_next_codepoint(const char **p) {
    const unsigned char *s = (const unsigned char *)(*p);
    unsigned char c = s[0];
    if (c < 0x80u) {
        *p += 1;
        return c;
    }
    if ((c & 0xE0u) == 0xC0u && (s[1] & 0xC0u) == 0x80u) {
        *p += 2;
        return ((uint32_t)(c & 0x1Fu) << 6) | (uint32_t)(s[1] & 0x3Fu);
    }
    if ((c & 0xF0u) == 0xE0u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u) {
        *p += 3;
        return ((uint32_t)(c & 0x0Fu) << 12) |
               ((uint32_t)(s[1] & 0x3Fu) << 6) |
               (uint32_t)(s[2] & 0x3Fu);
    }
    if ((c & 0xF8u) == 0xF0u && s[1] && s[2] && s[3]) {
        *p += 4;
        return '?';
    }
    *p += 1;
    return '?';
}

static int codepoint_to_glyph(uint32_t cp) {
    if (cp >= 32u && cp <= 127u) {
        return (int)(cp - 32u);
    }
    switch (cp) {
        case 0x00E1u: return 96;  /* á */
        case 0x00E0u: return 97;  /* à */
        case 0x00E2u: return 98;  /* â */
        case 0x00E3u: return 99;  /* ã */
        case 0x00E9u: return 100; /* é */
        case 0x00EAu: return 101; /* ê */
        case 0x00EDu: return 102; /* í */
        case 0x00F3u: return 103; /* ó */
        case 0x00F4u: return 104; /* ô */
        case 0x00F5u: return 105; /* õ */
        case 0x00FAu: return 106; /* ú */
        case 0x00E7u: return 107; /* ç */
        case 0x00C1u: return 108; /* Á */
        case 0x00C0u: return 109; /* À */
        case 0x00C2u: return 110; /* Â */
        case 0x00C3u: return 111; /* Ã */
        case 0x00C9u: return 112; /* É */
        case 0x00CAu: return 113; /* Ê */
        case 0x00CDu: return 114; /* Í */
        case 0x00D3u: return 115; /* Ó */
        case 0x00D4u: return 116; /* Ô */
        case 0x00D5u: return 117; /* Õ */
        case 0x00DAu: return 118; /* Ú */
        case 0x00C7u: return 119; /* Ç */
        case 0x00BAu: return 120; /* º */
        case 0x00AAu: return 121; /* ª */
        case 0x00B0u: return 122; /* ° */
        case 0x2022u: return 123; /* • */
        case 0x2026u: return 124; /* … */
        default:      return '?' - 32;
    }
}

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

static void logical_view_size(int rotated, float *vw, float *vh) {
    if (rotated) {
        *vw = (float)PSP_SCREEN_H;
        *vh = (float)PSP_SCREEN_W;
    } else {
        *vw = (float)PSP_SCREEN_W;
        *vh = (float)PSP_SCREEN_H;
    }
}

static void setup_screen_matrices(int rotated) {
    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumOrtho(0.0f, (float)PSP_SCREEN_W, (float)PSP_SCREEN_H, 0.0f, -1.0f, 1.0f);

    sceGumMatrixMode(GU_VIEW);
    sceGumLoadIdentity();

    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    if (rotated) {
        ScePspFVector3 tr = {(float)PSP_SCREEN_W, 0.0f, 0.0f};
        sceGumTranslate(&tr);
        sceGumRotateZ(PSP_PI_2);
    }
}

static uint32_t abgr_lerp(uint32_t r0, uint32_t g0, uint32_t b0,
                          uint32_t r1, uint32_t g1, uint32_t b1, uint32_t i) {
    uint32_t r = r0 + ((int32_t)(r1 - r0) * (int32_t)i + 127) / 255;
    uint32_t g = g0 + ((int32_t)(g1 - g0) * (int32_t)i + 127) / 255;
    uint32_t b = b0 + ((int32_t)(b1 - b0) * (int32_t)i + 127) / 255;
    return 0xFF000000u | (b << 16) | (g << 8) | r;
}

void renderer_init(void) {
    if (gu_initialized) return;

    for (uint32_t i = 0; i < 256; ++i) {
        /* 0: Branco (#000000 texto -> #FFFFFF fundo) */
        theme_cluts[PSPHQ_THEME_WHITE][i] = 0xFF000000u | (i << 16) | (i << 8) | i;
        /* 1: Sépia (#3A2E25 texto -> #F4ECD8 fundo) */
        theme_cluts[PSPHQ_THEME_SEPIA][i] = abgr_lerp(0x3A, 0x2E, 0x25, 0xF4, 0xEC, 0xD8, i);
        /* 2: Cinza (#E2E4E8 texto -> #26282C fundo) */
        theme_cluts[PSPHQ_THEME_GRAY][i]  = abgr_lerp(0xE2, 0xE4, 0xE8, 0x26, 0x28, 0x2C, i);
        /* 3: Preto Puro (#D8DCE2 texto -> #000000 fundo) */
        theme_cluts[PSPHQ_THEME_BLACK][i] = abgr_lerp(0xD8, 0xDC, 0xE2, 0x00, 0x00, 0x00, i);
    }
    build_font_atlas();
    sceKernelDcacheWritebackInvalidateAll();

    fbp0 = guGetStaticVramBuffer(PSP_BUF_W, PSP_SCREEN_H, GU_PSM_8888);
    fbp1 = guGetStaticVramBuffer(PSP_BUF_W, PSP_SCREEN_H, GU_PSM_8888);

    sceGuInit();
    sceGuStart(GU_DIRECT, gu_list);

    sceGuDrawBuffer(GU_PSM_8888, fbp0, PSP_BUF_W);
    sceGuDispBuffer(PSP_SCREEN_W, PSP_SCREEN_H, fbp1, PSP_BUF_W);
    sceGuOffset(2048 - (PSP_SCREEN_W / 2), 2048 - (PSP_SCREEN_H / 2));
    sceGuViewport(2048, 2048, PSP_SCREEN_W, PSP_SCREEN_H);
    sceGuScissor(0, 0, PSP_SCREEN_W, PSP_SCREEN_H);
    sceGuEnable(GU_SCISSOR_TEST);

    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_CULL_FACE);
    sceGuShadeModel(GU_SMOOTH);

    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);

    sceGuFinish();
    sceGuSync(0, 0);

    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
    gu_initialized = 1;
}

void renderer_shutdown(void) {
    if (!gu_initialized) return;
    sceGuTerm();
    gu_initialized = 0;
}

void renderer_begin_frame(uint32_t clear_color) {
    sceGuStart(GU_DIRECT, gu_list);
    sceGuClearColor(clear_color);
    sceGuClear(GU_COLOR_BUFFER_BIT);
}

void renderer_end_frame(void) {
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

float renderer_fit_width_zoom(const PsphqLoadedPage *page, int rotated) {
    if (!page || page->width == 0) return 1.0f;
    float vw, vh;
    logical_view_size(rotated, &vw, &vh);
    (void)vh;
    return vw / (float)page->width;
}

float renderer_fit_page_zoom(const PsphqLoadedPage *page, int rotated) {
    if (!page || page->width == 0 || page->height == 0) return 1.0f;
    float vw, vh;
    logical_view_size(rotated, &vw, &vh);
    float zw = vw / (float)page->width;
    float zh = vh / (float)page->height;
    return fminf(zw, zh);
}

void renderer_reset_camera(ReaderCamera *cam, const PsphqLoadedPage *page,
                           int keep_rotation, int keep_fit_mode) {
    if (!cam || !page) return;
    int rot = keep_rotation ? cam->rotated : 0;
    int fmode = keep_fit_mode ? cam->fit_mode : FIT_MODE_WIDTH;

    cam->rotated = rot;
    cam->fit_mode = fmode;
    cam->zoom_preset = 0;

    float vw, vh;
    logical_view_size(rot, &vw, &vh);

    if (fmode == FIT_MODE_PAGE) {
        cam->target_zoom = renderer_fit_page_zoom(page, rot);
        cam->target_cx = (float)page->width * 0.5f;
        cam->target_cy = (float)page->height * 0.5f;
    } else {
        float fit_w = renderer_fit_width_zoom(page, rot);
        cam->target_zoom = fit_w;
        cam->target_cx = (float)page->width * 0.5f;
        cam->target_cy = (vh * 0.5f) / fit_w;
    }

    renderer_clamp_camera(cam, page);
    cam->cx = cam->target_cx;
    cam->cy = cam->target_cy;
    cam->zoom = cam->target_zoom;
}

void renderer_toggle_fit_mode(ReaderCamera *cam, const PsphqLoadedPage *page) {
    if (!cam || !page) return;
    float vw, vh;
    logical_view_size(cam->rotated, &vw, &vh);

    if (cam->fit_mode == FIT_MODE_WIDTH) {
        cam->fit_mode = FIT_MODE_PAGE;
        cam->zoom_preset = 0;
        cam->target_zoom = renderer_fit_page_zoom(page, cam->rotated);
        cam->target_cx = (float)page->width * 0.5f;
        cam->target_cy = (float)page->height * 0.5f;
    } else {
        cam->fit_mode = FIT_MODE_WIDTH;
        cam->zoom_preset = 0;
        float fit_w = renderer_fit_width_zoom(page, cam->rotated);
        cam->target_zoom = fit_w;
        cam->target_cx = (float)page->width * 0.5f;
        cam->target_cy = (vh * 0.5f) / fit_w;
    }
    renderer_clamp_camera(cam, page);
}

void renderer_step_zoom(ReaderCamera *cam, const PsphqLoadedPage *page, int delta) {
    if (!cam || !page) return;
    float fit_w = renderer_fit_width_zoom(page, cam->rotated);

    float levels[5];
    levels[0] = fit_w;
    levels[1] = fmaxf(fit_w * 1.35f, 0.70f);
    levels[2] = fmaxf(1.00f, levels[1] + 0.10f);
    levels[3] = fmaxf(1.50f, levels[2] + 0.25f);
    levels[4] = fmaxf(2.00f, levels[3] + 0.35f);

    if (cam->fit_mode == FIT_MODE_PAGE && delta > 0) {
        cam->fit_mode = FIT_MODE_WIDTH;
        cam->zoom_preset = 0;
    } else {
        cam->fit_mode = FIT_MODE_WIDTH;
        cam->zoom_preset += delta;
        if (cam->zoom_preset < 0) cam->zoom_preset = 0;
        if (cam->zoom_preset > 4) cam->zoom_preset = 4;
    }

    cam->target_zoom = levels[cam->zoom_preset];
    renderer_clamp_camera(cam, page);
}

void renderer_clamp_camera(ReaderCamera *cam, const PsphqLoadedPage *page) {
    if (!cam || !page || page->width == 0 || page->height == 0) return;

    float vw, vh;
    logical_view_size(cam->rotated, &vw, &vh);

    float fit_p = renderer_fit_page_zoom(page, cam->rotated);
    float fit_w = renderer_fit_width_zoom(page, cam->rotated);
    float min_zoom = fminf(fit_p, fit_w);
    cam->target_zoom = clampf(cam->target_zoom, min_zoom, 2.50f);

    float half_vw = (vw * 0.5f) / cam->target_zoom;
    float half_vh = (vh * 0.5f) / cam->target_zoom;
    float pw = (float)page->width;
    float ph = (float)page->height;

    if (pw <= half_vw * 2.0f) {
        cam->target_cx = pw * 0.5f;
    } else {
        cam->target_cx = clampf(cam->target_cx, half_vw, pw - half_vw);
    }

    if (ph <= half_vh * 2.0f) {
        cam->target_cy = ph * 0.5f;
    } else {
        cam->target_cy = clampf(cam->target_cy, half_vh, ph - half_vh);
    }
}

void renderer_update_camera(ReaderCamera *cam, const PsphqLoadedPage *page, float dt_factor) {
    if (!cam || !page) return;
    renderer_clamp_camera(cam, page);

    float t = clampf(dt_factor, 0.05f, 1.0f);
    cam->cx = lerpf(cam->cx, cam->target_cx, t);
    cam->cy = lerpf(cam->cy, cam->target_cy, t);
    cam->zoom = lerpf(cam->zoom, cam->target_zoom, t);

    if (fabsf(cam->cx - cam->target_cx) < 0.05f) cam->cx = cam->target_cx;
    if (fabsf(cam->cy - cam->target_cy) < 0.05f) cam->cy = cam->target_cy;
    if (fabsf(cam->zoom - cam->target_zoom) < 0.0005f) cam->zoom = cam->target_zoom;
}

static void draw_textured_quad_sliced(float sx0, float sy0, float sx1, float sy1,
                                      float u0, float v0, float u1, float v1,
                                      float view_w) {
    float total_w = sx1 - sx0;
    if (total_w <= 0.0f || sy1 <= sy0) return;

    const float slice_w = 64.0f;
    float x = sx0;
    while (x < sx1) {
        float nx = x + slice_w;
        if (nx > sx1) nx = sx1;

        if (nx > 0.0f && x < view_w) {
            float t0 = (x - sx0) / total_w;
            float t1 = (nx - sx0) / total_w;
            float su0 = u0 + (u1 - u0) * t0;
            float su1 = u0 + (u1 - u0) * t1;

            TexVertex *v = (TexVertex *)sceGuGetMemory(4 * sizeof(TexVertex));
            v[0].u = su0; v[0].v = v0; v[0].x = x;  v[0].y = sy0; v[0].z = 0.0f;
            v[1].u = su1; v[1].v = v0; v[1].x = nx; v[1].y = sy0; v[1].z = 0.0f;
            v[2].u = su0; v[2].v = v1; v[2].x = x;  v[2].y = sy1; v[2].z = 0.0f;
            v[3].u = su1; v[3].v = v1; v[3].x = nx; v[3].y = sy1; v[3].z = 0.0f;

            sceGumDrawArray(
                GU_TRIANGLE_STRIP,
                GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                4,
                NULL,
                v
            );
        }
        x = nx;
    }
}

uint32_t renderer_theme_clear_color(const PsphqLoadedPage *page) {
    if (!page || page->is_color) return 0xFF101010u;
    switch (page->theme) {
        case PSPHQ_THEME_SEPIA: return 0xFFD8ECF4u; /* #F4ECD8 */
        case PSPHQ_THEME_GRAY:  return 0xFF2C2826u; /* #26282C */
        case PSPHQ_THEME_BLACK: return 0xFF000000u; /* #000000 Preto Puro */
        default:                return 0xFF101010u;
    }
}

void renderer_draw_page(const PsphqLoadedPage *page, const ReaderCamera *cam) {
    if (!page || !cam || !page->tiles) return;

    float vw, vh;
    logical_view_size(cam->rotated, &vw, &vh);

    setup_screen_matrices(cam->rotated);

    sceGuDisable(GU_BLEND);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);

    /* Texturas de página e overview são swizzled (GU_TRUE) */
    if (page->is_color) {
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexMode(GU_PSM_5650, 0, 0, GU_TRUE);
    } else {
        int tid = (page->theme >= 0 && page->theme <= 3) ? page->theme : 0;
        /* Nitidez no zoom: GU_NEAREST acima de 1.05x para não embaçar texto */
        int filter = (cam->zoom > 1.05f) ? GU_NEAREST : GU_LINEAR;
        sceGuTexFilter(filter, filter);
        sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
        sceGuClutLoad(256 / 8, theme_cluts[tid]);
        sceGuTexMode(GU_PSM_T8, 0, 0, GU_TRUE);
    }

    float half_scr_x = vw * 0.5f;
    float half_scr_y = vh * 0.5f;

    /* Usa textura única Overview 512x512 em Página Inteira ou zoom baixo */
    int use_overview = (page->overview != NULL) &&
                       (cam->fit_mode == FIT_MODE_PAGE || cam->zoom <= 0.45f);
    if (use_overview) {
        float sx0 = half_scr_x + (0.0f - cam->cx) * cam->zoom;
        float sy0 = half_scr_y + (0.0f - cam->cy) * cam->zoom;
        float sx1 = half_scr_x + ((float)page->width - cam->cx) * cam->zoom;
        float sy1 = half_scr_y + ((float)page->height - cam->cy) * cam->zoom;
        float u1 = (float)page->overview_w / (float)PSPHQ_OVERVIEW_SIZE;
        float v1 = (float)page->overview_h / (float)PSPHQ_OVERVIEW_SIZE;

        sceGuTexImage(0, PSPHQ_OVERVIEW_SIZE, PSPHQ_OVERVIEW_SIZE,
                      PSPHQ_OVERVIEW_SIZE, page->overview);
        draw_textured_quad_sliced(sx0, sy0, sx1, sy1, 0.0f, 0.0f, u1, v1, vw);
        return;
    }

    /* Frustum Culling 2D para tiles 256x256 em alta resolução */
    float half_vw = (vw * 0.5f) / cam->zoom;
    float half_vh = (vh * 0.5f) / cam->zoom;
    float vis_x0 = cam->cx - half_vw;
    float vis_x1 = cam->cx + half_vw;
    float vis_y0 = cam->cy - half_vh;
    float vis_y1 = cam->cy + half_vh;

    int tx_start = (int)floorf(vis_x0 / (float)PSPHQ_TILE_SIZE);
    int tx_end   = (int)floorf(vis_x1 / (float)PSPHQ_TILE_SIZE);
    int ty_start = (int)floorf(vis_y0 / (float)PSPHQ_TILE_SIZE);
    int ty_end   = (int)floorf(vis_y1 / (float)PSPHQ_TILE_SIZE);

    if (tx_start < 0) tx_start = 0;
    if (ty_start < 0) ty_start = 0;
    if (tx_end >= (int)page->tiles_x) tx_end = (int)page->tiles_x - 1;
    if (ty_end >= (int)page->tiles_y) ty_end = (int)page->tiles_y - 1;

    for (int ty = ty_start; ty <= ty_end; ++ty) {
        int py0_i = ty * (int)PSPHQ_TILE_SIZE;
        int valid_h = (int)page->height - py0_i;
        if (valid_h > (int)PSPHQ_TILE_SIZE) valid_h = (int)PSPHQ_TILE_SIZE;
        if (valid_h <= 0) continue;

        float sy0 = half_scr_y + ((float)py0_i - cam->cy) * cam->zoom;
        float sy1 = half_scr_y + ((float)(py0_i + valid_h) - cam->cy) * cam->zoom;
        if (sy1 <= 0.0f || sy0 >= vh) continue;

        float v1 = (float)valid_h / (float)PSPHQ_TILE_SIZE;

        for (int tx = tx_start; tx <= tx_end; ++tx) {
            uint32_t idx = (uint32_t)ty * (uint32_t)page->tiles_x + (uint32_t)tx;
            uint8_t *tex = page->tiles[idx];
            if (!tex) continue;

            int px0_i = tx * (int)PSPHQ_TILE_SIZE;
            int valid_w = (int)page->width - px0_i;
            if (valid_w > (int)PSPHQ_TILE_SIZE) valid_w = (int)PSPHQ_TILE_SIZE;
            if (valid_w <= 0) continue;

            float sx0 = half_scr_x + ((float)px0_i - cam->cx) * cam->zoom;
            float sx1 = half_scr_x + ((float)(px0_i + valid_w) - cam->cx) * cam->zoom;
            if (sx1 <= 0.0f || sx0 >= vw) continue;

            float u1 = (float)valid_w / (float)PSPHQ_TILE_SIZE;

            sceGuTexImage(0, PSPHQ_TILE_SIZE, PSPHQ_TILE_SIZE, PSPHQ_TILE_SIZE, tex);
            draw_textured_quad_sliced(sx0, sy0, sx1, sy1, 0.0f, 0.0f, u1, v1, vw);
        }
    }
}

void renderer_draw_rect(float x, float y, float w, float h, uint32_t abgr_color) {
    if (w <= 0.0f || h <= 0.0f) return;
    setup_screen_matrices(0);

    sceGuDisable(GU_TEXTURE_2D);
    sceGuEnable(GU_BLEND);

    ColorVertex *cv = (ColorVertex *)sceGuGetMemory(4 * sizeof(ColorVertex));
    cv[0].color = abgr_color; cv[0].x = x;     cv[0].y = y;     cv[0].z = 0.0f;
    cv[1].color = abgr_color; cv[1].x = x + w; cv[1].y = y;     cv[1].z = 0.0f;
    cv[2].color = abgr_color; cv[2].x = x;     cv[2].y = y + h; cv[2].z = 0.0f;
    cv[3].color = abgr_color; cv[3].x = x + w; cv[3].y = y + h; cv[3].z = 0.0f;

    sceGumDrawArray(
        GU_TRIANGLE_STRIP,
        GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
        4,
        NULL,
        cv
    );
}

void renderer_draw_rect_outline(float x, float y, float w, float h, float t, uint32_t abgr_color) {
    if (w <= 0.0f || h <= 0.0f || t <= 0.0f) return;
    renderer_draw_rect(x, y, w, t, abgr_color);
    renderer_draw_rect(x, y + h - t, w, t, abgr_color);
    renderer_draw_rect(x, y + t, t, h - 2.0f * t, abgr_color);
    renderer_draw_rect(x + w - t, y + t, t, h - 2.0f * t, abgr_color);
}

void renderer_draw_thumb(float x, float y, float w, float h,
                         const uint8_t *thumb_buf, uint16_t thumb_w, uint16_t thumb_h) {
    if (!thumb_buf || thumb_w == 0 || thumb_h == 0 || w <= 0.0f || h <= 0.0f) return;

    setup_screen_matrices(0);

    sceGuDisable(GU_BLEND);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexMode(GU_PSM_5650, 0, 0, GU_FALSE);
    sceGuTexImage(0, PSPHQ_THUMB_TEX_W, PSPHQ_THUMB_TEX_H, PSPHQ_THUMB_TEX_W, thumb_buf);

    float u1 = (float)thumb_w / (float)PSPHQ_THUMB_TEX_W;
    float v1 = (float)thumb_h / (float)PSPHQ_THUMB_TEX_H;

    TexVertex *v = (TexVertex *)sceGuGetMemory(4 * sizeof(TexVertex));
    v[0].u = 0.0f; v[0].v = 0.0f; v[0].x = x;     v[0].y = y;     v[0].z = 0.0f;
    v[1].u = u1;   v[1].v = 0.0f; v[1].x = x + w; v[1].y = y;     v[1].z = 0.0f;
    v[2].u = 0.0f; v[2].v = v1;   v[2].x = x;     v[2].y = y + h; v[2].z = 0.0f;
    v[3].u = u1;   v[3].v = v1;   v[3].x = x + w; v[3].y = y + h; v[3].z = 0.0f;

    sceGumDrawArray(
        GU_TRIANGLE_STRIP,
        GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
        4,
        NULL,
        v
    );
}

static void draw_thick_line(float x0, float y0, float x1, float y1,
                            float half_w, uint32_t abgr_color) {
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f) return;
    float nx = (-dy / len) * half_w;
    float ny = (dx / len) * half_w;

    ColorVertex *cv = (ColorVertex *)sceGuGetMemory(6 * sizeof(ColorVertex));
    cv[0].color = abgr_color; cv[0].x = x0 + nx; cv[0].y = y0 + ny; cv[0].z = 0.0f;
    cv[1].color = abgr_color; cv[1].x = x0 - nx; cv[1].y = y0 - ny; cv[1].z = 0.0f;
    cv[2].color = abgr_color; cv[2].x = x1 + nx; cv[2].y = y1 + ny; cv[2].z = 0.0f;

    cv[3].color = abgr_color; cv[3].x = x1 + nx; cv[3].y = y1 + ny; cv[3].z = 0.0f;
    cv[4].color = abgr_color; cv[4].x = x0 - nx; cv[4].y = y0 - ny; cv[4].z = 0.0f;
    cv[5].color = abgr_color; cv[5].x = x1 - nx; cv[5].y = y1 - ny; cv[5].z = 0.0f;

    sceGumDrawArray(
        GU_TRIANGLES,
        GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
        6,
        NULL,
        cv
    );
}

void renderer_draw_psp_icon(PspButtonIcon icon, float x, float y, float size) {
    if (size <= 2.0f) return;
    setup_screen_matrices(0);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuEnable(GU_BLEND);

    float m = 1.0f;
    float x0 = x + m;
    float y0 = y + m;
    float x1 = x + size - m;
    float y1 = y + size - m;
    float cx = x + size * 0.5f;
    float cy = y + size * 0.5f;

    switch (icon) {
        case PSP_ICON_CROSS: {
            const uint32_t col = 0xFFFFBA66u; /* Azul claro PSP */
            draw_thick_line(x0, y0, x1, y1, 0.85f, col);
            draw_thick_line(x1, y0, x0, y1, 0.85f, col);
            break;
        }
        case PSP_ICON_CIRCLE: {
            const uint32_t col = 0xFF7070FFu; /* Coral/Vermelho PSP */
            const int segs = 12;
            float r_out = (size * 0.5f) - 0.3f;
            float r_in  = r_out - 1.5f;
            if (r_in < 1.0f) r_in = 1.0f;
            ColorVertex *cv = (ColorVertex *)sceGuGetMemory((segs + 1) * 2 * sizeof(ColorVertex));
            for (int i = 0; i <= segs; ++i) {
                float ang = ((float)i / (float)segs) * 6.2831853f;
                float ca = cosf(ang);
                float sa = sinf(ang);
                cv[i * 2 + 0].color = col;
                cv[i * 2 + 0].x = cx + ca * r_out;
                cv[i * 2 + 0].y = cy + sa * r_out;
                cv[i * 2 + 0].z = 0.0f;
                cv[i * 2 + 1].color = col;
                cv[i * 2 + 1].x = cx + ca * r_in;
                cv[i * 2 + 1].y = cy + sa * r_in;
                cv[i * 2 + 1].z = 0.0f;
            }
            sceGumDrawArray(
                GU_TRIANGLE_STRIP,
                GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                (segs + 1) * 2,
                NULL,
                cv
            );
            break;
        }
        case PSP_ICON_TRIANGLE: {
            const uint32_t col = 0xFF70EE68u; /* Verde PSP */
            draw_thick_line(cx, y0, x1, y1, 0.78f, col);
            draw_thick_line(x1, y1, x0, y1, 0.78f, col);
            draw_thick_line(x0, y1, cx, y0, 0.78f, col);
            break;
        }
        case PSP_ICON_SQUARE: {
            const uint32_t col = 0xFFEE88EEu; /* Rosa PSP */
            renderer_draw_rect_outline(x0, y0, x1 - x0, y1 - y0, 1.35f, col);
            break;
        }
    }
}

void renderer_set_scissor(int x0, int y0, int x1, int y1) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > PSP_SCREEN_W) x1 = PSP_SCREEN_W;
    if (y1 > PSP_SCREEN_H) y1 = PSP_SCREEN_H;
    if (x1 <= x0) x1 = x0 + 1;
    if (y1 <= y0) y1 = y0 + 1;
    sceGuScissor(x0, y0, x1, y1);
}

void renderer_reset_scissor(void) {
    sceGuScissor(0, 0, PSP_SCREEN_W, PSP_SCREEN_H);
}

float renderer_measure_text(const char *text, float scale) {
    if (!text || !*text) return 0.0f;
    const char *p = text;
    float cur_x = 0.0f;
    float max_x = 0.0f;
    while (*p) {
        uint32_t cp = utf8_next_codepoint(&p);
        if (cp == '\n') {
            if (cur_x > max_x) max_x = cur_x;
            cur_x = 0.0f;
            continue;
        }
        int g = codepoint_to_glyph(cp);
        cur_x += (float)font_adv_w[g] * scale;
    }
    if (cur_x > max_x) max_x = cur_x;
    return max_x;
}

void renderer_draw_text(float x, float y, uint32_t abgr_color, const char *text, float scale) {
    if (!text || !*text) return;

    setup_screen_matrices(0);

    sceGuEnable(GU_TEXTURE_2D);
    sceGuEnable(GU_BLEND);
    sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
    sceGuTexImage(0, FONT_ATLAS_W, FONT_ATLAS_H, FONT_ATLAS_W, font_atlas);
    if (fabsf(scale - 1.0f) > 0.05f) {
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    } else {
        sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    }
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);

    float line_h = 10.0f * scale;
    float glyph_h = 8.0f * scale;
    float cur_x = x;
    float cur_y = y;

    const char *p = text;
    while (*p) {
        uint32_t cp = utf8_next_codepoint(&p);
        if (cp == '\n') {
            cur_x = x;
            cur_y += line_h;
            continue;
        }

        int glyph = codepoint_to_glyph(cp);
        float adv = (float)font_adv_w[glyph] * scale;
        float dw  = (float)font_draw_w[glyph] * scale;

        if (dw > 0.0f) {
            int col = glyph & 15;
            int row = glyph >> 4;
            int mx = font_min_x[glyph];
            int gw = font_draw_w[glyph];

            float u0 = ((float)(col * 8 + mx) + 0.05f) / (float)FONT_ATLAS_W;
            float v0 = ((float)(row * 8) + 0.05f) / (float)FONT_ATLAS_H;
            float u1 = ((float)(col * 8 + mx + gw) - 0.05f) / (float)FONT_ATLAS_W;
            float v1 = ((float)(row * 8 + 8) - 0.05f) / (float)FONT_ATLAS_H;

            FontVertex *fv = (FontVertex *)sceGuGetMemory(6 * sizeof(FontVertex));
            fv[0].u = u0; fv[0].v = v0; fv[0].color = abgr_color; fv[0].x = cur_x;      fv[0].y = cur_y;           fv[0].z = 0.0f;
            fv[1].u = u1; fv[1].v = v0; fv[1].color = abgr_color; fv[1].x = cur_x + dw; fv[1].y = cur_y;           fv[1].z = 0.0f;
            fv[2].u = u0; fv[2].v = v1; fv[2].color = abgr_color; fv[2].x = cur_x;      fv[2].y = cur_y + glyph_h; fv[2].z = 0.0f;

            fv[3].u = u1; fv[3].v = v0; fv[3].color = abgr_color; fv[3].x = cur_x + dw; fv[3].y = cur_y;           fv[3].z = 0.0f;
            fv[4].u = u1; fv[4].v = v1; fv[4].color = abgr_color; fv[4].x = cur_x + dw; fv[4].y = cur_y + glyph_h; fv[4].z = 0.0f;
            fv[5].u = u0; fv[5].v = v1; fv[5].color = abgr_color; fv[5].x = cur_x;      fv[5].y = cur_y + glyph_h; fv[5].z = 0.0f;

            sceGumDrawArray(
                GU_TRIANGLES,
                GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                6,
                NULL,
                fv
            );
        }

        cur_x += adv;
    }
}
