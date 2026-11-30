#include "reader.h"

#include <malloc.h>
#include <pspkernel.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define PROGRESS_MAGIC_0 'P'
#define PROGRESS_MAGIC_1 'R'
#define PROGRESS_MAGIC_2 'G'
#define PROGRESS_MAGIC_3 '2'

typedef struct PSPHQ_PACKED {
    char     magic[4];
    uint32_t count;
} ProgressHeader;

static void extract_basename(const char *path, char *out, size_t out_sz) {
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    const char *base = path;
    if (slash && (!bslash || slash > bslash)) {
        base = slash + 1;
    } else if (bslash) {
        base = bslash + 1;
    }
    snprintf(out, out_sz, "%s", base);
}

int psphq_open_document(const char *path, const char *rel_path, PsphqDocument *doc) {
    if (!path || !doc) return -1;
    memset(doc, 0, sizeof(*doc));

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return -1;
    }

    PsphqHeader hdr;
    if (fread(&hdr, sizeof(hdr), 1, fp) != 1) {
        fclose(fp);
        return -2;
    }

    if (!psphq_header_is_valid(&hdr)) {
        fclose(fp);
        return -3;
    }

    if (hdr.page_count > 10000u) {
        fclose(fp);
        return -4;
    }

    PsphqChapterEntry *chapters = NULL;
    uint16_t ch_cnt = hdr.chapter_count;
    if (ch_cnt > PSPHQ_MAX_CHAPTERS) ch_cnt = (uint16_t)PSPHQ_MAX_CHAPTERS;
    if (ch_cnt > 0 && hdr.chapter_table_offset >= sizeof(PsphqHeader)) {
        chapters = (PsphqChapterEntry *)calloc((size_t)ch_cnt, sizeof(PsphqChapterEntry));
        if (chapters) {
            if (fseek(fp, (long)hdr.chapter_table_offset, SEEK_SET) != 0 ||
                fread(chapters, sizeof(PsphqChapterEntry), ch_cnt, fp) != ch_cnt) {
                free(chapters);
                chapters = NULL;
                hdr.chapter_count = 0;
            } else {
                for (uint16_t c = 0; c < ch_cnt; ++c) {
                    chapters[c].title[PSPHQ_CHAPTER_TITLE_LEN - 1] = '\0';
                }
                hdr.chapter_count = ch_cnt;
            }
        } else {
            hdr.chapter_count = 0;
        }
    } else {
        hdr.chapter_count = 0;
    }

    PsphqPageEntry *pages = (PsphqPageEntry *)malloc(
        (size_t)hdr.page_count * sizeof(PsphqPageEntry)
    );
    if (!pages) {
        free(chapters);
        fclose(fp);
        return -5;
    }

    if (fseek(fp, (long)hdr.page_table_offset, SEEK_SET) != 0) {
        free(pages);
        free(chapters);
        fclose(fp);
        return -6;
    }

    if (fread(pages, sizeof(PsphqPageEntry), hdr.page_count, fp) != hdr.page_count) {
        free(pages);
        free(chapters);
        fclose(fp);
        return -7;
    }

    doc->fp = fp;
    doc->header = hdr;
    doc->pages = pages;
    doc->chapters = chapters;
    snprintf(doc->filepath, sizeof(doc->filepath), "%s", path);
    if (rel_path && rel_path[0] != '\0') {
        snprintf(doc->rel_path, sizeof(doc->rel_path), "%s", rel_path);
    } else {
        extract_basename(path, doc->rel_path, sizeof(doc->rel_path));
    }
    extract_basename(path, doc->filename, sizeof(doc->filename));
    return 0;
}

void psphq_close_document(PsphqDocument *doc) {
    if (!doc) return;
    if (doc->chapters) {
        free(doc->chapters);
        doc->chapters = NULL;
    }
    if (doc->pages) {
        free(doc->pages);
        doc->pages = NULL;
    }
    if (doc->fp) {
        fclose(doc->fp);
        doc->fp = NULL;
    }
    memset(&doc->header, 0, sizeof(doc->header));
    doc->filepath[0] = '\0';
    doc->rel_path[0] = '\0';
    doc->filename[0] = '\0';
}

void psphq_free_page(PsphqLoadedPage *page) {
    if (!page) return;

    if (page->overview) {
        free(page->overview);
        page->overview = NULL;
    }

    if (page->tiles) {
        for (uint32_t i = 0; i < page->tile_count; ++i) {
            if (page->tiles[i]) {
                free(page->tiles[i]);
                page->tiles[i] = NULL;
            }
        }
        free(page->tiles);
        page->tiles = NULL;
    }

    memset(page, 0, sizeof(*page));
}

typedef uint32_t __attribute__((may_alias)) psphq_u32_alias;

static void swizzle_fast(uint8_t *out, const uint8_t *in,
                         unsigned int width_bytes, unsigned int height) {
    unsigned int width_blocks = width_bytes / 16u;
    unsigned int height_blocks = height / 8u;
    unsigned int src_pitch = (width_bytes - 16u) / 4u;
    unsigned int src_row = width_bytes * 8u;

    const uint8_t *ysrc = in;
    psphq_u32_alias *dst = (psphq_u32_alias *)out;

    for (unsigned int blocky = 0; blocky < height_blocks; ++blocky) {
        const uint8_t *xsrc = ysrc;
        for (unsigned int blockx = 0; blockx < width_blocks; ++blockx) {
            const psphq_u32_alias *src = (const psphq_u32_alias *)xsrc;
            for (unsigned int j = 0; j < 8u; ++j) {
                *(dst++) = *(src++);
                *(dst++) = *(src++);
                *(dst++) = *(src++);
                *(dst++) = *(src++);
                src += src_pitch;
            }
            xsrc += 16u;
        }
        ysrc += src_row;
    }
}

static void sample_tile_to_overview(
    const uint8_t *raw_tile, uint32_t tx, uint32_t ty,
    uint16_t page_w, uint16_t page_h,
    uint8_t *ov_linear, uint16_t ov_w, uint16_t ov_h,
    const uint16_t *src_x_lut, const uint16_t *src_y_lut,
    int is_color
) {
    if (!ov_linear) return;

    uint32_t tile_x0 = tx * PSPHQ_TILE_SIZE;
    uint32_t tile_y0 = ty * PSPHQ_TILE_SIZE;
    uint32_t tile_x1 = tile_x0 + PSPHQ_TILE_SIZE;
    uint32_t tile_y1 = tile_y0 + PSPHQ_TILE_SIZE;
    int do_box2 = (page_w > (uint32_t)ov_w * 2u || page_h > (uint32_t)ov_h * 2u);

    for (uint16_t oy = 0; oy < ov_h; ++oy) {
        uint16_t sy = src_y_lut[oy];
        if (sy < tile_y0 || sy >= tile_y1) continue;
        uint32_t ly = sy - tile_y0;
        int can_y2 = do_box2 && (ly + 1u < PSPHQ_TILE_SIZE) && ((uint32_t)sy + 1u < page_h);

        if (!is_color) {
            const uint8_t *row0 = raw_tile + ly * PSPHQ_TILE_SIZE;
            const uint8_t *row1 = can_y2 ? (row0 + PSPHQ_TILE_SIZE) : row0;
            uint8_t *dst_row = ov_linear + (uint32_t)oy * PSPHQ_OVERVIEW_SIZE;

            for (uint16_t ox = 0; ox < ov_w; ++ox) {
                uint16_t sx = src_x_lut[ox];
                if (sx < tile_x0 || sx >= tile_x1) continue;
                uint32_t lx = sx - tile_x0;
                if (can_y2 && (lx + 1u < PSPHQ_TILE_SIZE) && ((uint32_t)sx + 1u < page_w)) {
                    uint32_t sum = (uint32_t)row0[lx] + (uint32_t)row0[lx + 1u] +
                                   (uint32_t)row1[lx] + (uint32_t)row1[lx + 1u] + 2u;
                    dst_row[ox] = (uint8_t)(sum >> 2);
                } else {
                    dst_row[ox] = row0[lx];
                }
            }
        } else {
            const uint16_t *row0 = (const uint16_t *)raw_tile + ly * PSPHQ_TILE_SIZE;
            const uint16_t *row1 = can_y2 ? (row0 + PSPHQ_TILE_SIZE) : row0;
            uint16_t *dst_row = (uint16_t *)ov_linear + (uint32_t)oy * PSPHQ_OVERVIEW_SIZE;

            for (uint16_t ox = 0; ox < ov_w; ++ox) {
                uint16_t sx = src_x_lut[ox];
                if (sx < tile_x0 || sx >= tile_x1) continue;
                uint32_t lx = sx - tile_x0;
                if (can_y2 && (lx + 1u < PSPHQ_TILE_SIZE) && ((uint32_t)sx + 1u < page_w)) {
                    uint16_t p00 = row0[lx];
                    uint16_t p10 = row0[lx + 1u];
                    uint16_t p01 = row1[lx];
                    uint16_t p11 = row1[lx + 1u];

                    uint32_t r = ((p00 & 0x1Fu) + (p10 & 0x1Fu) + (p01 & 0x1Fu) + (p11 & 0x1Fu) + 2u) >> 2;
                    uint32_t g = (((p00 >> 5) & 0x3Fu) + ((p10 >> 5) & 0x3Fu) +
                                  ((p01 >> 5) & 0x3Fu) + ((p11 >> 5) & 0x3Fu) + 2u) >> 2;
                    uint32_t b = (((p00 >> 11) & 0x1Fu) + ((p10 >> 11) & 0x1Fu) +
                                  ((p01 >> 11) & 0x1Fu) + ((p11 >> 11) & 0x1Fu) + 2u) >> 2;
                    dst_row[ox] = (uint16_t)((b << 11) | (g << 5) | r);
                } else {
                    dst_row[ox] = row0[lx];
                }
            }
        }
    }
}

int psphq_load_page(PsphqDocument *doc, uint32_t page_index, PsphqLoadedPage *out_page) {
    if (!doc || !doc->fp || !doc->pages || !out_page) return -1;
    if (page_index >= doc->header.page_count) return -2;

    psphq_free_page(out_page);

    const PsphqPageEntry *pe = &doc->pages[page_index];
    uint32_t tiles_x = pe->tiles_x;
    uint32_t tiles_y = pe->tiles_y;
    uint32_t tile_count = tiles_x * tiles_y;
    if (tile_count == 0 || tiles_x == 0 || tiles_y == 0) {
        return -3;
    }

    int is_color = (pe->is_color != 0);
    uint32_t tile_bytes = psphq_page_tile_bytes(pe->is_color);
    uint32_t bpp = is_color ? 2u : 1u;
    uint32_t tile_stride = PSPHQ_TILE_SIZE * bpp;

    PsphqTileEntry *tile_entries = (PsphqTileEntry *)malloc(
        (size_t)tile_count * sizeof(PsphqTileEntry)
    );
    if (!tile_entries) {
        return -4;
    }

    if (fseek(doc->fp, (long)pe->tiles_offset, SEEK_SET) != 0 ||
        fread(tile_entries, sizeof(PsphqTileEntry), tile_count, doc->fp) != tile_count) {
        free(tile_entries);
        return -5;
    }

    uint32_t max_comp_size = 0;
    for (uint32_t i = 0; i < tile_count; ++i) {
        if (tile_entries[i].compressed_size > max_comp_size) {
            max_comp_size = tile_entries[i].compressed_size;
        }
    }
    if (max_comp_size == 0 || max_comp_size > (tile_bytes * 2u + 1024u)) {
        free(tile_entries);
        return -6;
    }

    uint8_t *comp_buf = (uint8_t *)malloc(max_comp_size);
    uint8_t *raw_tile_buf = (uint8_t *)memalign(16, tile_bytes);
    uint8_t **tiles = (uint8_t **)calloc(tile_count, sizeof(uint8_t *));
    if (!comp_buf || !raw_tile_buf || !tiles) {
        free(comp_buf);
        free(raw_tile_buf);
        free(tiles);
        free(tile_entries);
        return -7;
    }

    /* Prepara textura Overview 512x512 para zoom baixo / Página Inteira */
    uint16_t ov_w = 1, ov_h = 1;
    if (pe->width <= PSPHQ_OVERVIEW_SIZE && pe->height <= PSPHQ_OVERVIEW_SIZE) {
        ov_w = pe->width;
        ov_h = pe->height;
    } else if (pe->width >= pe->height) {
        ov_w = (uint16_t)PSPHQ_OVERVIEW_SIZE;
        ov_h = (uint16_t)(((uint32_t)pe->height * PSPHQ_OVERVIEW_SIZE + (pe->width / 2u)) / pe->width);
    } else {
        ov_h = (uint16_t)PSPHQ_OVERVIEW_SIZE;
        ov_w = (uint16_t)(((uint32_t)pe->width * PSPHQ_OVERVIEW_SIZE + (pe->height / 2u)) / pe->height);
    }
    if (ov_w == 0) ov_w = 1;
    if (ov_h == 0) ov_h = 1;
    if (ov_w > PSPHQ_OVERVIEW_SIZE) ov_w = (uint16_t)PSPHQ_OVERVIEW_SIZE;
    if (ov_h > PSPHQ_OVERVIEW_SIZE) ov_h = (uint16_t)PSPHQ_OVERVIEW_SIZE;

    uint16_t src_x_lut[PSPHQ_OVERVIEW_SIZE];
    uint16_t src_y_lut[PSPHQ_OVERVIEW_SIZE];
    for (uint32_t ox = 0; ox < ov_w; ++ox) {
        uint32_t sx = (ox * pe->width) / ov_w;
        if (sx >= pe->width) sx = pe->width - 1u;
        src_x_lut[ox] = (uint16_t)sx;
    }
    for (uint32_t oy = 0; oy < ov_h; ++oy) {
        uint32_t sy = (oy * pe->height) / ov_h;
        if (sy >= pe->height) sy = pe->height - 1u;
        src_y_lut[oy] = (uint16_t)sy;
    }

    uint32_t ov_stride = PSPHQ_OVERVIEW_SIZE * bpp;
    uint32_t ov_bytes = ov_stride * PSPHQ_OVERVIEW_SIZE;
    uint8_t *ov_linear = (uint8_t *)memalign(16, ov_bytes);
    if (ov_linear) {
        memset(ov_linear, is_color ? 0x00 : 0xFF, ov_bytes);
    }

    for (uint32_t ty = 0; ty < tiles_y; ++ty) {
        for (uint32_t tx = 0; tx < tiles_x; ++tx) {
            uint32_t i = ty * tiles_x + tx;
            uint32_t comp_sz = tile_entries[i].compressed_size;
            uint32_t data_off = tile_entries[i].data_offset;

            if (comp_sz == 0 ||
                fseek(doc->fp, (long)data_off, SEEK_SET) != 0 ||
                fread(comp_buf, 1, comp_sz, doc->fp) != comp_sz) {
                goto fail;
            }

            uLongf dest_len = (uLongf)tile_bytes;
            int zret = uncompress(raw_tile_buf, &dest_len, comp_buf, (uLong)comp_sz);
            if (zret != Z_OK || dest_len != (uLongf)tile_bytes) {
                goto fail;
            }

            if (ov_linear) {
                sample_tile_to_overview(
                    raw_tile_buf, tx, ty,
                    pe->width, pe->height,
                    ov_linear, ov_w, ov_h,
                    src_x_lut, src_y_lut,
                    is_color
                );
            }

            uint8_t *swizzled_tile = (uint8_t *)memalign(16, tile_bytes);
            if (!swizzled_tile) {
                goto fail;
            }
            swizzle_fast(swizzled_tile, raw_tile_buf, tile_stride, PSPHQ_TILE_SIZE);
            tiles[i] = swizzled_tile;
        }
    }

    uint8_t *ov_swizzled = NULL;
    if (ov_linear) {
        ov_swizzled = (uint8_t *)memalign(16, ov_bytes);
        if (ov_swizzled) {
            swizzle_fast(ov_swizzled, ov_linear, ov_stride, PSPHQ_OVERVIEW_SIZE);
        }
        free(ov_linear);
        ov_linear = NULL;
    }

    free(raw_tile_buf);
    free(comp_buf);
    free(tile_entries);

    sceKernelDcacheWritebackInvalidateAll();

    out_page->page_index = page_index;
    out_page->width = pe->width;
    out_page->height = pe->height;
    out_page->tiles_x = pe->tiles_x;
    out_page->tiles_y = pe->tiles_y;
    out_page->tiles = tiles;
    out_page->tile_count = tile_count;
    out_page->overview = ov_swizzled;
    out_page->overview_w = ov_swizzled ? ov_w : 0;
    out_page->overview_h = ov_swizzled ? ov_h : 0;
    out_page->is_color = is_color;
    out_page->theme = psphq_get_theme(doc->header.flags);
    return 0;

fail:
    free(ov_linear);
    free(raw_tile_buf);
    free(comp_buf);
    free(tile_entries);
    for (uint32_t i = 0; i < tile_count; ++i) {
        free(tiles[i]);
    }
    free(tiles);
    return -8;
}

int psphq_load_preview(const char *path, uint8_t *thumb_buf,
                       PsphqHeader *out_hdr, int *out_has_thumb) {
    if (!path || !out_hdr || !out_has_thumb) return -1;
    *out_has_thumb = 0;

    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;

    PsphqHeader hdr;
    if (fread(&hdr, sizeof(hdr), 1, fp) != 1 || !psphq_header_is_valid(&hdr)) {
        fclose(fp);
        return -2;
    }
    *out_hdr = hdr;

    if (thumb_buf && hdr.thumb_offset > 0 &&
        hdr.thumb_compressed_size > 0 &&
        hdr.thumb_compressed_size <= PSPHQ_THUMB_BYTES * 2u &&
        hdr.thumb_w > 0 && hdr.thumb_w <= PSPHQ_THUMB_TEX_W &&
        hdr.thumb_h > 0 && hdr.thumb_h <= PSPHQ_THUMB_TEX_H) {
        uint8_t *comp = (uint8_t *)malloc(hdr.thumb_compressed_size);
        if (comp) {
            if (fseek(fp, (long)hdr.thumb_offset, SEEK_SET) == 0 &&
                fread(comp, 1, hdr.thumb_compressed_size, fp) == hdr.thumb_compressed_size) {
                uLongf dst_len = (uLongf)PSPHQ_THUMB_BYTES;
                if (uncompress(thumb_buf, &dst_len, comp, (uLong)hdr.thumb_compressed_size) == Z_OK &&
                    dst_len == (uLongf)PSPHQ_THUMB_BYTES) {
                    sceKernelDcacheWritebackInvalidateAll();
                    *out_has_thumb = 1;
                }
            }
            free(comp);
        }
    }

    fclose(fp);
    return 0;
}

void psphq_progress_load(ProgressStore *store, const char *path) {
    if (!store) return;
    memset(store, 0, sizeof(*store));
    if (!path) return;

    FILE *fp = fopen(path, "rb");
    if (!fp) return;

    ProgressHeader hdr;
    if (fread(&hdr, sizeof(hdr), 1, fp) != 1) {
        fclose(fp);
        return;
    }

    if (hdr.magic[0] != PROGRESS_MAGIC_0 ||
        hdr.magic[1] != PROGRESS_MAGIC_1 ||
        hdr.magic[2] != PROGRESS_MAGIC_2 ||
        hdr.magic[3] != PROGRESS_MAGIC_3) {
        fclose(fp);
        return;
    }

    uint32_t n = hdr.count;
    if (n > PSPHQ_MAX_PROGRESS) n = PSPHQ_MAX_PROGRESS;
    if (n > 0) {
        size_t got = fread(store->records, sizeof(ProgressRecord), n, fp);
        store->count = (uint32_t)got;
    }
    fclose(fp);
}

int psphq_progress_get(const ProgressStore *store, const char *rel_path) {
    if (!store || !rel_path || rel_path[0] == '\0') return -1;
    for (uint32_t i = 0; i < store->count; ++i) {
        if (strcmp(store->records[i].rel_path, rel_path) == 0) {
            return (int)store->records[i].last_page;
        }
    }
    return -1;
}

void psphq_progress_set(ProgressStore *store, const char *rel_path,
                        uint32_t last_page, uint32_t total_pages,
                        const char *save_path) {
    if (!store || !rel_path || rel_path[0] == '\0') return;

    int found = -1;
    for (uint32_t i = 0; i < store->count; ++i) {
        if (strcmp(store->records[i].rel_path, rel_path) == 0) {
            found = (int)i;
            break;
        }
    }

    if (found >= 0) {
        store->records[found].last_page = last_page;
        store->records[found].total_pages = total_pages;
    } else if (store->count < PSPHQ_MAX_PROGRESS) {
        ProgressRecord *rec = &store->records[store->count++];
        memset(rec, 0, sizeof(*rec));
        snprintf(rec->rel_path, sizeof(rec->rel_path), "%s", rel_path);
        rec->last_page = last_page;
        rec->total_pages = total_pages;
    }

    if (!save_path) return;
    FILE *fp = fopen(save_path, "wb");
    if (!fp) return;

    ProgressHeader hdr;
    hdr.magic[0] = PROGRESS_MAGIC_0;
    hdr.magic[1] = PROGRESS_MAGIC_1;
    hdr.magic[2] = PROGRESS_MAGIC_2;
    hdr.magic[3] = PROGRESS_MAGIC_3;
    hdr.count = store->count;

    fwrite(&hdr, sizeof(hdr), 1, fp);
    if (store->count > 0) {
        fwrite(store->records, sizeof(ProgressRecord), store->count, fp);
    }
    fclose(fp);
}
