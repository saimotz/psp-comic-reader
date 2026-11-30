#include "reader.h"

#include <ctype.h>
#include <malloc.h>
#include <pspctrl.h>
#include <pspiofilemgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIST_VISIBLE_ROWS     10
#define CHAPTER_VISIBLE_ROWS  9

static int has_psphq_ext(const char *name) {
    size_t len = strlen(name);
    if (len < 6) return 0;
    const char *ext = name + len - 6;
    return (tolower((unsigned char)ext[0]) == '.' &&
            tolower((unsigned char)ext[1]) == 'p' &&
            tolower((unsigned char)ext[2]) == 's' &&
            tolower((unsigned char)ext[3]) == 'p' &&
            tolower((unsigned char)ext[4]) == 'h' &&
            tolower((unsigned char)ext[5]) == 'q');
}

static void safe_copy(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(src);
    if (n >= dst_sz) n = dst_sz - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void strip_psphq_ext(const char *name, char *out, size_t out_sz) {
    safe_copy(out, out_sz, name);
    size_t len = strlen(out);
    if (len >= 6 && has_psphq_ext(out)) {
        out[len - 6] = '\0';
    }
}

static int cmp_entries(const void *a, const void *b) {
    const BrowserEntry *ea = (const BrowserEntry *)a;
    const BrowserEntry *eb = (const BrowserEntry *)b;
    if (ea->is_dir != eb->is_dir) {
        return ea->is_dir ? -1 : 1;
    }
    return strcasecmp(ea->display_name, eb->display_name);
}

static void build_rel_path(const char *current_dir, const char *name,
                           char *out, size_t out_sz) {
    size_t root_len = strlen(PSPHQ_ROOT_DIR);
    if (strncmp(current_dir, PSPHQ_ROOT_DIR, root_len) == 0) {
        const char *sub = current_dir + root_len;
        while (*sub == '/') sub++;
        if (*sub == '\0') {
            safe_copy(out, out_sz, name);
        } else {
            snprintf(out, out_sz, "%.94s/%.94s", sub, name);
        }
    } else {
        safe_copy(out, out_sz, name);
    }
}

static void join_psp_path(const char *dir, const char *name,
                          char *out, size_t out_sz) {
    char clean_dir[PSPHQ_MAX_PATH];
    safe_copy(clean_dir, sizeof(clean_dir), dir);
    size_t dlen = strlen(clean_dir);
    while (dlen > 0 && clean_dir[dlen - 1] == '/') {
        if (dlen >= 5 && clean_dir[dlen - 2] == ':') break;
        clean_dir[--dlen] = '\0';
    }
    const char *clean_name = name ? name : "";
    while (*clean_name == '/') clean_name++;
    snprintf(out, out_sz, "%.127s/%.126s", clean_dir, clean_name);
}

static int count_dir_items(const char *dir_path) {
    SceUID dfd = sceIoDopen(dir_path);
    if (dfd < 0) return 0;

    int count = 0;
    SceIoDirent ent;
    for (;;) {
        memset(&ent, 0, sizeof(SceIoDirent));
        if (sceIoDread(dfd, &ent) <= 0) break;
        if (ent.d_name[0] == '\0' || ent.d_name[0] == '.') {
            continue;
        }
        int is_dir = FIO_S_ISDIR(ent.d_stat.st_mode);
        if (is_dir || has_psphq_ext(ent.d_name)) {
            count++;
        }
    }
    sceIoDclose(dfd);
    return count;
}

static int find_first_psphq_in_dir(const char *dir_path, char *out_path, size_t out_sz) {
    SceUID dfd = sceIoDopen(dir_path);
    if (dfd < 0) return 0;

    char best_name[128];
    best_name[0] = '\0';

    SceIoDirent ent;
    for (;;) {
        memset(&ent, 0, sizeof(SceIoDirent));
        if (sceIoDread(dfd, &ent) <= 0) break;
        if (ent.d_name[0] == '\0' || ent.d_name[0] == '.') {
            continue;
        }
        if (!FIO_S_ISDIR(ent.d_stat.st_mode) && has_psphq_ext(ent.d_name)) {
            if (best_name[0] == '\0' || strcasecmp(ent.d_name, best_name) < 0) {
                safe_copy(best_name, sizeof(best_name), ent.d_name);
            }
        }
    }
    sceIoDclose(dfd);

    if (best_name[0] != '\0') {
        join_psp_path(dir_path, best_name, out_path, out_sz);
        return 1;
    }
    return 0;
}

static int collect_utf8_offsets(const char *s, int *offsets, int max_offsets) {
    int count = 0;
    int pos = 0;
    while (s[pos] != '\0' && count < max_offsets - 1) {
        offsets[count++] = pos;
        unsigned char c = (unsigned char)s[pos];
        int step = 1;
        if (c < 0x80u) step = 1;
        else if ((c & 0xE0u) == 0xC0u) step = 2;
        else if ((c & 0xF0u) == 0xE0u) step = 3;
        else if ((c & 0xF8u) == 0xF0u) step = 4;
        for (int k = 0; k < step && s[pos] != '\0'; ++k) {
            pos++;
        }
    }
    offsets[count] = pos;
    return count;
}

static void format_middle_ellipsis(const char *src, float max_w, float scale,
                                   char *out, size_t out_sz) {
    if (!src || !out || out_sz == 0) return;
    if (renderer_measure_text(src, scale) <= max_w) {
        safe_copy(out, out_sz, src);
        return;
    }

    int off[160];
    int ncp = collect_utf8_offsets(src, off, 160);
    if (ncp <= 4) {
        safe_copy(out, out_sz, src);
        return;
    }

    float target_tail_w = max_w * 0.38f;
    int tail_start = ncp;
    char tail_buf[128];
    while (tail_start > 2) {
        int next_start = tail_start - 1;
        int len = off[ncp] - off[next_start];
        if (len >= (int)sizeof(tail_buf)) break;
        memcpy(tail_buf, src + off[next_start], (size_t)len);
        tail_buf[len] = '\0';
        if (renderer_measure_text(tail_buf, scale) > target_tail_w && tail_start < ncp) {
            break;
        }
        tail_start = next_start;
    }

    int tail_len = off[ncp] - off[tail_start];
    if (tail_len >= (int)sizeof(tail_buf)) tail_len = (int)sizeof(tail_buf) - 1;
    memcpy(tail_buf, src + off[tail_start], (size_t)tail_len);
    tail_buf[tail_len] = '\0';

    int head_end = 1;
    char best[256];
    safe_copy(best, sizeof(best), "...");
    while (head_end < tail_start) {
        int hlen = off[head_end] - off[0];
        if (hlen + 3 + tail_len >= (int)sizeof(best)) break;
        char cand[256];
        memcpy(cand, src, (size_t)hlen);
        memcpy(cand + hlen, "...", 3);
        memcpy(cand + hlen + 3, tail_buf, (size_t)tail_len + 1);
        if (renderer_measure_text(cand, scale) > max_w) {
            break;
        }
        safe_copy(best, sizeof(best), cand);
        head_end++;
    }

    safe_copy(out, out_sz, best);
}

static void draw_wrapped_2lines(float x, float y, float max_w, float scale,
                                uint32_t color, const char *text) {
    if (!text || !*text) return;
    if (renderer_measure_text(text, scale) <= max_w) {
        renderer_draw_text(x, y, color, text, scale);
        return;
    }

    int off[160];
    int ncp = collect_utf8_offsets(text, off, 160);

    int fit_cp = 0;
    int last_space_cp = -1;
    char line1[192];

    for (int i = 1; i <= ncp; ++i) {
        int len = off[i];
        if (len >= (int)sizeof(line1)) break;
        memcpy(line1, text, (size_t)len);
        line1[len] = '\0';
        if (renderer_measure_text(line1, scale) > max_w) {
            break;
        }
        fit_cp = i;
        if (text[off[i - 1]] == ' ') {
            last_space_cp = i - 1;
        }
    }

    if (fit_cp <= 0) fit_cp = 1;
    int split_cp = (last_space_cp > 0 && fit_cp < ncp) ? last_space_cp : fit_cp;

    int len1 = off[split_cp];
    if (len1 >= (int)sizeof(line1)) len1 = (int)sizeof(line1) - 1;
    memcpy(line1, text, (size_t)len1);
    line1[len1] = '\0';
    renderer_draw_text(x, y, color, line1, scale);

    const char *rest = text + off[split_cp];
    while (*rest == ' ') rest++;
    if (*rest != '\0') {
        char line2[192];
        format_middle_ellipsis(rest, max_w, scale, line2, sizeof(line2));
        renderer_draw_text(x, y + 10.5f * scale, color, line2, scale);
    }
}

void ui_browser_init(FileBrowser *browser, const ProgressStore *progress) {
    if (!browser) return;
    memset(browser, 0, sizeof(*browser));
    snprintf(browser->current_dir, sizeof(browser->current_dir), "%s", PSPHQ_ROOT_DIR);
    browser->view_mode = VIEW_MODE_GRID;
    browser->grid_window_start = -1;
    browser->preview.thumb_buf = (uint8_t *)memalign(16, PSPHQ_THUMB_BYTES);
    for (int i = 0; i < PSPHQ_GRID_SLOTS; ++i) {
        browser->grid_slots[i].thumb_buf = (uint8_t *)memalign(16, PSPHQ_THUMB_BYTES);
        browser->grid_slots[i].entry_index = -1;
    }
    ui_browser_scan(browser, progress);
}

void ui_browser_shutdown(FileBrowser *browser) {
    if (!browser) return;
    if (browser->preview.thumb_buf) {
        free(browser->preview.thumb_buf);
        browser->preview.thumb_buf = NULL;
    }
    for (int i = 0; i < PSPHQ_GRID_SLOTS; ++i) {
        if (browser->grid_slots[i].thumb_buf) {
            free(browser->grid_slots[i].thumb_buf);
            browser->grid_slots[i].thumb_buf = NULL;
        }
    }
}

int ui_browser_is_root(const FileBrowser *browser) {
    if (!browser) return 1;
    return strcmp(browser->current_dir, PSPHQ_ROOT_DIR) == 0;
}

void ui_browser_refresh_grid(FileBrowser *browser, const ProgressStore *progress) {
    if (!browser) return;
    int win_start = (browser->scroll / PSPHQ_GRID_COLS) * PSPHQ_GRID_COLS;
    if (win_start < 0) win_start = 0;

    for (int s = 0; s < PSPHQ_GRID_SLOTS; ++s) {
        GridThumbSlot *slot = &browser->grid_slots[s];
        uint8_t *tbuf = slot->thumb_buf;
        int idx = win_start + s;

        if (idx >= browser->count) {
            memset(slot, 0, sizeof(*slot));
            slot->thumb_buf = tbuf;
            slot->entry_index = -1;
            continue;
        }

        if (slot->valid && slot->entry_index == idx && browser->grid_window_start == win_start) {
            /* Atualiza apenas o progresso salvo caso tenha mudado durante a leitura */
            if (!browser->entries[idx].is_dir) {
                slot->saved_page = psphq_progress_get(progress, browser->entries[idx].rel_path);
            }
            continue;
        }

        memset(slot, 0, sizeof(*slot));
        slot->thumb_buf = tbuf;
        slot->entry_index = idx;
        slot->saved_page = -1;

        const BrowserEntry *e = &browser->entries[idx];
        slot->is_dir = e->is_dir;

        if (e->is_dir) {
            slot->valid = 1;
            char first_comic[PSPHQ_MAX_PATH];
            if (find_first_psphq_in_dir(e->full_path, first_comic, sizeof(first_comic))) {
                PsphqHeader hdr;
                int has_thumb = 0;
                if (psphq_load_preview(first_comic, tbuf, &hdr, &has_thumb) == 0 && has_thumb) {
                    slot->has_thumb = 1;
                    slot->thumb_w = hdr.thumb_w;
                    slot->thumb_h = hdr.thumb_h;
                }
            }
        } else {
            PsphqHeader hdr;
            int has_thumb = 0;
            if (psphq_load_preview(e->full_path, tbuf, &hdr, &has_thumb) == 0) {
                slot->valid = 1;
                slot->has_thumb = has_thumb;
                slot->thumb_w = hdr.thumb_w;
                slot->thumb_h = hdr.thumb_h;
                slot->page_count = hdr.page_count;
                slot->saved_page = psphq_progress_get(progress, e->rel_path);
            }
        }
    }
    browser->grid_window_start = win_start;
}

void ui_browser_update_preview(FileBrowser *browser, const ProgressStore *progress) {
    if (!browser) return;

    uint8_t *buf = browser->preview.thumb_buf;
    memset(&browser->preview, 0, sizeof(browser->preview));
    browser->preview.thumb_buf = buf;
    browser->preview.saved_page = -1;

    if (browser->count == 0 || browser->selected < 0 || browser->selected >= browser->count) {
        return;
    }

    const BrowserEntry *e = &browser->entries[browser->selected];
    if (e->is_dir) {
        browser->preview.loaded = 2;
        browser->preview.is_dir = 1;
        browser->preview.dir_item_count = count_dir_items(e->full_path);
        return;
    }

    PsphqHeader hdr;
    int has_thumb = 0;
    if (psphq_load_preview(e->full_path, buf, &hdr, &has_thumb) == 0) {
        browser->preview.loaded = 1;
        browser->preview.is_dir = 0;
        browser->preview.page_count = hdr.page_count;
        browser->preview.flags = hdr.flags;
        browser->preview.has_thumb = has_thumb;
        browser->preview.thumb_w = hdr.thumb_w;
        browser->preview.thumb_h = hdr.thumb_h;
        browser->preview.saved_page = psphq_progress_get(progress, e->rel_path);
    } else {
        browser->preview.loaded = -1;
    }
}

void ui_browser_scan(FileBrowser *browser, const ProgressStore *progress) {
    if (!browser) return;

    browser->count = 0;
    browser->selected = 0;
    browser->scroll = 0;
    browser->sel_idle_frames = 0;
    browser->grid_window_start = -1;
    browser->status_msg[0] = '\0';

    char cur_dir[PSPHQ_MAX_PATH];
    safe_copy(cur_dir, sizeof(cur_dir), browser->current_dir);
    size_t clen = strlen(cur_dir);
    while (clen > 5 && cur_dir[clen - 1] == '/') {
        cur_dir[--clen] = '\0';
    }

    sceIoMkdir(PSPHQ_ROOT_DIR, 0777);

    SceUID dfd = sceIoDopen(cur_dir);
    if (dfd < 0) {
        snprintf(browser->status_msg, sizeof(browser->status_msg),
                 "Erro ao abrir %.100s", cur_dir);
        ui_browser_refresh_grid(browser, progress);
        ui_browser_update_preview(browser, progress);
        return;
    }

    SceIoDirent ent;
    for (;;) {
        memset(&ent, 0, sizeof(SceIoDirent));
        if (sceIoDread(dfd, &ent) <= 0) break;

        if (ent.d_name[0] == '\0' || ent.d_name[0] == '.') {
            continue;
        }

        int is_dir = FIO_S_ISDIR(ent.d_stat.st_mode);
        int is_comic = (!is_dir && has_psphq_ext(ent.d_name));

        if ((is_dir || is_comic) && browser->count < PSPHQ_MAX_FILES) {
            BrowserEntry *e = &browser->entries[browser->count++];
            memset(e, 0, sizeof(*e));
            e->is_dir = is_dir;
            safe_copy(e->name, sizeof(e->name), ent.d_name);
            if (is_dir) {
                safe_copy(e->display_name, sizeof(e->display_name), ent.d_name);
            } else {
                strip_psphq_ext(ent.d_name, e->display_name, sizeof(e->display_name));
            }
            join_psp_path(cur_dir, ent.d_name, e->full_path, sizeof(e->full_path));
            build_rel_path(cur_dir, ent.d_name,
                           e->rel_path, sizeof(e->rel_path));
        }
    }
    sceIoDclose(dfd);

    if (browser->count > 1) {
        qsort(browser->entries, (size_t)browser->count, sizeof(BrowserEntry), cmp_entries);
    }

    if (browser->count == 0) {
        snprintf(browser->status_msg, sizeof(browser->status_msg), "Pasta vazia");
    }

    ui_browser_refresh_grid(browser, progress);
    ui_browser_update_preview(browser, progress);
}

void ui_browser_enter(FileBrowser *browser, const ProgressStore *progress) {
    if (!browser || browser->count == 0) return;
    const BrowserEntry *e = &browser->entries[browser->selected];
    if (!e->is_dir) return;

    char next_dir[PSPHQ_MAX_PATH];
    safe_copy(next_dir, sizeof(next_dir), e->full_path);
    safe_copy(browser->current_dir, sizeof(browser->current_dir), next_dir);
    ui_browser_scan(browser, progress);
}

void ui_browser_up(FileBrowser *browser, const ProgressStore *progress) {
    if (!browser || ui_browser_is_root(browser)) return;

    char *slash = strrchr(browser->current_dir, '/');
    if (slash && slash > browser->current_dir) {
        *slash = '\0';
        if (strlen(browser->current_dir) < strlen(PSPHQ_ROOT_DIR)) {
            safe_copy(browser->current_dir, sizeof(browser->current_dir), PSPHQ_ROOT_DIR);
        }
    } else {
        safe_copy(browser->current_dir, sizeof(browser->current_dir), PSPHQ_ROOT_DIR);
    }
    ui_browser_scan(browser, progress);
}

static void draw_folder_icon(float cx, float cy, float scale) {
    float w = 68.0f * scale;
    float h = 50.0f * scale;
    float x = cx - w * 0.5f;
    float y = cy - h * 0.5f;
    renderer_draw_rect(x + 2.0f * scale, y + 4.0f * scale, w, h, 0x66000000u);
    renderer_draw_rect(x, y, 26.0f * scale, 10.0f * scale, 0xFF3A88CCu);
    renderer_draw_rect(x, y + 8.0f * scale, w, 44.0f * scale, 0xFF3D96E0u);
    renderer_draw_rect(x + 6.0f * scale, y + 12.0f * scale, 56.0f * scale, 6.0f * scale, 0xFFEFEFEFu);
    renderer_draw_rect(x, y + 16.0f * scale, w, 36.0f * scale, 0xFF4FB0FFu);
    renderer_draw_rect(x, y + 16.0f * scale, w, 2.0f * scale, 0xFF88D4FFu);
}

static float draw_icon_label(PspButtonIcon icon, float x, float y,
                             float icon_sz, float text_scale,
                             uint32_t text_col, const char *label) {
    renderer_draw_psp_icon(icon, x, y, icon_sz);
    float tx = x + icon_sz + 4.0f;
    renderer_draw_text(tx, y + 1.0f, text_col, label, text_scale);
    return tx + renderer_measure_text(label, text_scale);
}

static void draw_marquee_or_ellipsis(float x, float y, float avail_w, float scale,
                                     uint32_t color, const char *text,
                                     int idle_frames, int scissor_y0, int scissor_y1) {
    float title_w = renderer_measure_text(text, scale);
    if (title_w > avail_w) {
        float scroll_x = 0.0f;
        if (idle_frames >= 60) {
            float max_off = title_w - avail_w + 8.0f;
            int scroll_frames = (int)(max_off / 0.75f);
            if (scroll_frames < 1) scroll_frames = 1;
            int pause_end = 45;
            int pause_start = 50;
            int cycle = scroll_frames + pause_end + pause_start;
            int t = (idle_frames - 60) % cycle;
            if (t < scroll_frames) {
                scroll_x = (float)t * 0.75f;
            } else if (t < scroll_frames + pause_end) {
                scroll_x = max_off;
            }
        }
        renderer_set_scissor((int)x, scissor_y0, (int)(x + avail_w), scissor_y1);
        renderer_draw_text(x - scroll_x, y, color, text, scale);
        renderer_reset_scissor();
    } else {
        renderer_draw_text(x, y, color, text, scale);
    }
}

static void draw_browser_grid(const FileBrowser *browser) {
    const uint32_t col_card_bg   = 0xFF201A15u;
    const uint32_t col_card_sel  = 0xFF3A2B1Eu;
    const uint32_t col_card_line = 0xFF42382Eu;
    const uint32_t col_accent    = 0xFF4CA8FFu;

    if (browser->count == 0) {
        renderer_draw_rect(12.0f, 34.0f, 456.0f, 180.0f, col_card_bg);
        renderer_draw_rect_outline(12.0f, 34.0f, 456.0f, 180.0f, 1.0f, col_card_line);
        renderer_draw_text(32.0f, 108.0f, 0xFF88CCFFu,
                           browser->status_msg[0] ? browser->status_msg : "Pasta vazia", 1.0f);
        renderer_draw_text(32.0f, 128.0f, 0xFFAAAAAAu,
                           "Envie arquivos .psphq para ms0:/HQ/", 0.90f);
    } else {
        int win_start = (browser->scroll / PSPHQ_GRID_COLS) * PSPHQ_GRID_COLS;
        for (int s = 0; s < PSPHQ_GRID_SLOTS; ++s) {
            int idx = win_start + s;
            if (idx >= browser->count) break;

            int col = s % PSPHQ_GRID_COLS;
            int row = s / PSPHQ_GRID_COLS;
            float cx = 12.0f + (float)col * 116.0f;
            float cy = 32.0f + (float)row * 92.0f;
            float cw = 110.0f;
            float ch = 88.0f;
            int is_sel = (idx == browser->selected);

            renderer_draw_rect(cx, cy, cw, ch, is_sel ? col_card_sel : col_card_bg);
            renderer_draw_rect_outline(
                cx, cy, cw, ch, is_sel ? 2.0f : 1.0f,
                is_sel ? col_accent : col_card_line
            );

            const GridThumbSlot *slot = &browser->grid_slots[s];
            const float box_w = 56.0f;
            const float box_h = 74.0f;
            const float box_cx = cx + cw * 0.5f;
            const float box_top = cy + 5.0f;

            if (slot->valid && slot->has_thumb && slot->thumb_buf &&
                slot->thumb_w > 0 && slot->thumb_h > 0) {
                float sw = box_w / (float)slot->thumb_w;
                float sh = box_h / (float)slot->thumb_h;
                float sc = (sw < sh) ? sw : sh;
                float dw = (float)slot->thumb_w * sc;
                float dh = (float)slot->thumb_h * sc;
                float dx = box_cx - dw * 0.5f;
                float dy = box_top + (box_h - dh) * 0.5f;

                renderer_draw_rect(dx + 2.0f, dy + 2.0f, dw, dh, 0x77000000u);
                renderer_draw_thumb(dx, dy, dw, dh, slot->thumb_buf,
                                    slot->thumb_w, slot->thumb_h);
                renderer_draw_rect_outline(dx - 1.0f, dy - 1.0f, dw + 2.0f, dh + 2.0f,
                                           1.0f, is_sel ? 0xFFFFFFFFu : 0xFF667788u);

                /* Barra fina de progresso na base da capa */
                if (!slot->is_dir && slot->page_count > 0 && slot->saved_page >= 0) {
                    float pct = (float)(slot->saved_page + 1) / (float)slot->page_count;
                    if (pct > 1.0f) pct = 1.0f;
                    renderer_draw_rect(dx, dy + dh - 3.0f, dw, 3.0f, 0xCC181818u);
                    renderer_draw_rect(dx, dy + dh - 3.0f, dw * pct, 3.0f, 0xFF80DE4Au);
                }
            } else if (browser->entries[idx].is_dir) {
                draw_folder_icon(box_cx, cy + 44.0f, 0.72f);
            } else {
                renderer_draw_rect(box_cx - 24.0f, box_top + 4.0f, 48.0f, 66.0f, 0xFF2D251Eu);
                renderer_draw_rect_outline(box_cx - 24.0f, box_top + 4.0f, 48.0f, 66.0f,
                                           1.0f, 0xFF665544u);
                renderer_draw_text(box_cx - 14.0f, cy + 40.0f, 0xFFAAAAAAu, "PHQ3", 0.85f);
            }

            if (browser->entries[idx].is_dir) {
                renderer_draw_rect(cx + 4.0f, cy + 4.0f, 30.0f, 12.0f, 0xDD1A1816u);
                renderer_draw_text(cx + 6.0f, cy + 6.0f, 0xFF55BBFFu, "PASTA", 0.75f);
            }
        }
    }

    /* Faixa inferior com título completo do item selecionado + progresso */
    renderer_draw_rect(8.0f, 218.0f, 464.0f, 24.0f, 0xFF221C16u);
    renderer_draw_rect_outline(8.0f, 218.0f, 464.0f, 24.0f, 1.0f, col_card_line);

    if (browser->count > 0 && browser->selected >= 0 && browser->selected < browser->count) {
        const BrowserEntry *sel = &browser->entries[browser->selected];
        const BrowserPreview *pv = &browser->preview;

        char right_meta[40];
        uint32_t meta_col = 0xFF88CCFFu;
        if (sel->is_dir) {
            snprintf(right_meta, sizeof(right_meta), "%d itens", pv->dir_item_count);
        } else if (pv->loaded == 1) {
            if (pv->saved_page >= 0 && (uint32_t)pv->saved_page < pv->page_count) {
                snprintf(right_meta, sizeof(right_meta), "Pág. %d/%u",
                         pv->saved_page + 1, (unsigned)pv->page_count);
                meta_col = 0xFF88EE99u;
            } else {
                snprintf(right_meta, sizeof(right_meta), "%u págs • Novo",
                         (unsigned)pv->page_count);
            }
        } else {
            right_meta[0] = '\0';
        }

        float mw = renderer_measure_text(right_meta, 0.88f);
        if (right_meta[0] != '\0') {
            renderer_draw_text(464.0f - mw, 226.0f, meta_col, right_meta, 0.88f);
        }
        float avail_w = 452.0f - (mw > 0.0f ? (mw + 14.0f) : 0.0f);
        draw_marquee_or_ellipsis(16.0f, 226.0f, avail_w, 0.95f, 0xFFFFFFFFu,
                                 sel->display_name, browser->sel_idle_frames, 219, 241);
    }
}

static void draw_browser_list(const FileBrowser *browser) {
    const uint32_t col_accent     = 0xFF4CA8FFu;
    const uint32_t col_panel_bg   = 0xFF221C16u;
    const uint32_t col_panel_line = 0xFF483D32u;
    const uint32_t col_sel_bg     = 0xFF6B431Eu;

    const float lx = 8.0f;
    const float ly = 34.0f;
    const float lw = 268.0f;
    const float lh = 206.0f;
    renderer_draw_rect(lx, ly, lw, lh, col_panel_bg);
    renderer_draw_rect_outline(lx, ly, lw, lh, 1.0f, col_panel_line);

    if (browser->count == 0) {
        renderer_draw_text(lx + 14.0f, ly + 74.0f, 0xFF88CCFFu,
                           browser->status_msg[0] ? browser->status_msg : "Pasta vazia", 1.0f);
        renderer_draw_text(lx + 14.0f, ly + 94.0f, 0xFFAAAAAAu,
                           "Envie .psphq para ms0:/HQ/", 0.90f);
    } else {
        int start = browser->scroll;
        if (start < 0) start = 0;
        int end = start + LIST_VISIBLE_ROWS;
        if (end > browser->count) end = browser->count;

        for (int i = start; i < end; ++i) {
            int row = i - start;
            float ry = ly + 6.0f + (float)row * 19.0f;
            int is_sel = (i == browser->selected);
            const BrowserEntry *e = &browser->entries[i];

            if (is_sel) {
                renderer_draw_rect(lx + 4.0f, ry, lw - 12.0f, 17.0f, col_sel_bg);
                renderer_draw_rect(lx + 4.0f, ry, 3.0f, 17.0f, col_accent);
            }

            float text_x = lx + 12.0f;
            if (e->is_dir) {
                renderer_draw_text(lx + 11.0f, ry + 5.0f, 0xFF55BBFFu, "[DIR]", 0.90f);
                text_x = lx + 46.0f;
            }

            float avail_w = (lx + lw - 12.0f) - text_x;
            if (is_sel) {
                draw_marquee_or_ellipsis(text_x, ry + 5.0f, avail_w, 0.95f,
                                         0xFFFFFFFFu, e->display_name,
                                         browser->sel_idle_frames, (int)ry, (int)(ry + 17.0f));
            } else {
                char disp[160];
                format_middle_ellipsis(e->display_name, avail_w, 0.95f, disp, sizeof(disp));
                renderer_draw_text(text_x, ry + 5.0f, 0xFFD4D4D4u, disp, 0.95f);
            }
        }

        if (browser->count > LIST_VISIBLE_ROWS) {
            float track_h = lh - 12.0f;
            float thumb_h = track_h * ((float)LIST_VISIBLE_ROWS / (float)browser->count);
            if (thumb_h < 14.0f) thumb_h = 14.0f;
            float max_scroll = (float)(browser->count - LIST_VISIBLE_ROWS);
            float thumb_y = ly + 6.0f +
                            ((float)browser->scroll / max_scroll) * (track_h - thumb_h);
            renderer_draw_rect(lx + lw - 6.0f, ly + 6.0f, 3.0f, track_h, 0xFF2E261Eu);
            renderer_draw_rect(lx + lw - 6.0f, thumb_y, 3.0f, thumb_h, col_accent);
        }
    }

    const float rx = 282.0f;
    const float ry = 34.0f;
    const float rw = 190.0f;
    const float rh = 206.0f;
    renderer_draw_rect(rx, ry, rw, rh, col_panel_bg);
    renderer_draw_rect_outline(rx, ry, rw, rh, 1.0f, col_panel_line);

    const BrowserPreview *pv = &browser->preview;
    if (pv->loaded == 2 && pv->is_dir) {
        const BrowserEntry *e = &browser->entries[browser->selected];
        draw_folder_icon(rx + rw * 0.5f, ry + 64.0f, 1.0f);
        draw_wrapped_2lines(rx + 10.0f, ry + 114.0f, rw - 20.0f, 0.90f,
                            0xFFFFFFFFu, e->display_name);
        char cnt_str[32];
        snprintf(cnt_str, sizeof(cnt_str), "%d itens dentro", pv->dir_item_count);
        renderer_draw_text(rx + 10.0f, ry + 148.0f, 0xFF88CCFFu, cnt_str, 0.90f);
        renderer_draw_text(rx + 10.0f, ry + 168.0f, 0xFFAAAAAAu, "Pressione X para abrir", 0.85f);
    } else if (pv->loaded == 1 && !pv->is_dir) {
        const BrowserEntry *e = &browser->entries[browser->selected];
        const float box_w = 96.0f;
        const float box_h = 110.0f;
        const float box_cx = rx + rw * 0.5f;
        const float box_top = ry + 8.0f;

        if (pv->has_thumb && pv->thumb_buf && pv->thumb_w > 0 && pv->thumb_h > 0) {
            float scale_w = box_w / (float)pv->thumb_w;
            float scale_h = box_h / (float)pv->thumb_h;
            float sc = (scale_w < scale_h) ? scale_w : scale_h;
            float dw = (float)pv->thumb_w * sc;
            float dh = (float)pv->thumb_h * sc;
            float dx = box_cx - dw * 0.5f;
            float dy = box_top + (box_h - dh) * 0.5f;

            renderer_draw_rect(dx + 3.0f, dy + 3.0f, dw, dh, 0x77000000u);
            renderer_draw_thumb(dx, dy, dw, dh, pv->thumb_buf, pv->thumb_w, pv->thumb_h);
            renderer_draw_rect_outline(dx - 1.0f, dy - 1.0f, dw + 2.0f, dh + 2.0f, 1.0f, 0xFF8899AAu);
        }

        draw_wrapped_2lines(rx + 10.0f, ry + 125.0f, rw - 20.0f, 0.88f,
                            0xFFFFFFFFu, e->display_name);

        char meta1[48];
        snprintf(meta1, sizeof(meta1), "Páginas: %u", (unsigned)pv->page_count);
        renderer_draw_text(rx + 10.0f, ry + 152.0f, 0xFFE0E0E0u, meta1, 0.88f);

        char meta2[48];
        snprintf(meta2, sizeof(meta2), "Modo: %s (%s)",
                 psphq_is_manga(pv->flags) ? "Mangá" : "HQ",
                 psphq_is_grayscale(pv->flags) ? "8-bit" : "Cor");
        renderer_draw_text(rx + 10.0f, ry + 167.0f, 0xFFCCCCCCu, meta2, 0.88f);

        char meta3[48];
        uint32_t prog_col;
        if (pv->saved_page >= 0 && (uint32_t)pv->saved_page < pv->page_count) {
            snprintf(meta3, sizeof(meta3), "Progresso: Pág. %d/%u",
                     pv->saved_page + 1, (unsigned)pv->page_count);
            prog_col = 0xFF88EE99u;
        } else {
            snprintf(meta3, sizeof(meta3), "Status: Novo");
            prog_col = 0xFF55BBFFu;
        }
        renderer_draw_text(rx + 10.0f, ry + 183.0f, prog_col, meta3, 0.88f);
    } else if (pv->loaded == -1) {
        renderer_draw_text(rx + 16.0f, ry + 86.0f, 0xFF6677FFu, "Formato inválido", 0.95f);
        renderer_draw_text(rx + 16.0f, ry + 104.0f, 0xFFAAAAAAu, "(requer PHQ3 v3)", 0.85f);
    } else {
        renderer_draw_text(rx + 28.0f, ry + 94.0f, 0xFF777777u, "Selecione um item", 0.90f);
    }
}

void ui_draw_browser(const FileBrowser *browser, int has_open_doc) {
    if (!browser) return;

    const uint32_t col_header     = 0xFF282018u;
    const uint32_t col_accent     = 0xFF4CA8FFu;
    const uint32_t col_panel_line = 0xFF483D32u;
    const uint32_t col_footer     = 0xFF1F1914u;

    renderer_draw_rect(0.0f, 0.0f, (float)PSP_SCREEN_W, 28.0f, col_header);
    renderer_draw_rect(0.0f, 27.0f, (float)PSP_SCREEN_W, 1.0f, col_accent);
    renderer_draw_text(10.0f, 10.0f, 0xFFFFFFFFu, "BIBLIOTECA", 1.0f);

    const char *view_tag = (browser->view_mode == VIEW_MODE_GRID) ? "[GRADE]" : "[LISTA]";
    renderer_draw_text(90.0f, 10.0f, 0xFF88EE99u, view_tag, 0.88f);

    char path_disp[128];
    format_middle_ellipsis(browser->current_dir, 310.0f, 0.88f, path_disp, sizeof(path_disp));
    float pw = renderer_measure_text(path_disp, 0.88f);
    renderer_draw_text(470.0f - pw, 10.0f, 0xFF99D0FFu, path_disp, 0.88f);

    if (browser->view_mode == VIEW_MODE_GRID) {
        draw_browser_grid(browser);
    } else {
        draw_browser_list(browser);
    }

    renderer_draw_rect(0.0f, 246.0f, (float)PSP_SCREEN_W, 26.0f, col_footer);
    renderer_draw_rect(0.0f, 246.0f, (float)PSP_SCREEN_W, 1.0f, col_panel_line);

    float fx = 10.0f;
    const float fy = 254.0f;
    const float fs = 0.88f;
    const float gap = 12.0f;

    fx = draw_icon_label(PSP_ICON_CROSS, fx, fy, 8.5f, fs, 0xFFE6E6E6u, "Abrir") + gap;
    if (!ui_browser_is_root(browser)) {
        fx = draw_icon_label(PSP_ICON_CIRCLE, fx, fy, 8.5f, fs, 0xFFE6E6E6u, "Voltar") + gap;
    }
    fx = draw_icon_label(PSP_ICON_SQUARE, fx, fy, 8.5f, fs, 0xFFE6E6E6u,
                         (browser->view_mode == VIEW_MODE_GRID) ? "Lista" : "Grade") + gap;
    fx = draw_icon_label(PSP_ICON_TRIANGLE, fx, fy, 8.5f, fs, 0xFFE6E6E6u, "Atualizar") + gap;

    if (has_open_doc) {
        renderer_draw_text(fx, fy + 1.0f, 0xFF99D0FFu, "Sel: Retomar", fs);
    } else if (ui_browser_is_root(browser)) {
        renderer_draw_text(fx, fy + 1.0f, 0xFFBBBBBBu, "HOME: Sair", fs);
    }
}

void ui_draw_hud(const PsphqDocument *doc, const PsphqLoadedPage *page,
                 const ReaderCamera *cam, int hud_visible) {
    if (!doc || !page || !cam || !hud_visible) return;

    renderer_draw_rect(6.0f, 6.0f, 468.0f, 20.0f, 0xB8000000u);

    char left_info[96];
    snprintf(left_info, sizeof(left_info), "Página %u/%u  •  %s  •  %.2fx",
             (unsigned)(page->page_index + 1),
             (unsigned)doc->header.page_count,
             psphq_is_manga(doc->header.flags) ? "Mangá" : "HQ",
             (double)cam->zoom);
    renderer_draw_text(14.0f, 12.0f, 0xFFFFFFFFu, left_info, 0.92f);

    char right_info[64];
    snprintf(right_info, sizeof(right_info), "%s  •  %s",
             cam->fit_mode == FIT_MODE_PAGE ? "Página Inteira" : "Ajustar Largura",
             cam->rotated ? "Vertical" : "Horizontal");
    float rw = renderer_measure_text(right_info, 0.92f);
    renderer_draw_text(466.0f - rw, 12.0f, 0xFF88EEFFu, right_info, 0.92f);

    renderer_draw_rect(6.0f, 248.0f, 468.0f, 18.0f, 0xB0000000u);

    const float s = 0.85f;
    const float icon_sz = 8.0f;
    const float fy = 253.0f;
    const float gap = 12.0f;

    float total_w =
        renderer_measure_text("L/R: Página", s) + gap +
        icon_sz + 2.0f + renderer_measure_text("/", s) + 2.0f + icon_sz + 4.0f +
        renderer_measure_text(": Zoom", s) + gap +
        icon_sz + 4.0f + renderer_measure_text(": Ajuste", s) + gap +
        icon_sz + 4.0f + renderer_measure_text(": Girar 90°", s) + gap +
        renderer_measure_text("Sel: Menu", s) + gap +
        renderer_measure_text("Start: HUD", s);

    float cx = 240.0f - total_w * 0.5f;
    if (cx < 12.0f) cx = 12.0f;

    renderer_draw_text(cx, fy + 1.0f, 0xFFDDDDDDu, "L/R: Página", s);
    cx += renderer_measure_text("L/R: Página", s) + gap;

    renderer_draw_psp_icon(PSP_ICON_CROSS, cx, fy, icon_sz);
    cx += icon_sz + 2.0f;
    renderer_draw_text(cx, fy + 1.0f, 0xFFDDDDDDu, "/", s);
    cx += renderer_measure_text("/", s) + 2.0f;
    renderer_draw_psp_icon(PSP_ICON_CIRCLE, cx, fy, icon_sz);
    cx += icon_sz + 4.0f;
    renderer_draw_text(cx, fy + 1.0f, 0xFFDDDDDDu, ": Zoom", s);
    cx += renderer_measure_text(": Zoom", s) + gap;

    cx = draw_icon_label(PSP_ICON_TRIANGLE, cx, fy, icon_sz, s, 0xFFDDDDDDu, ": Ajuste") + gap;
    cx = draw_icon_label(PSP_ICON_SQUARE, cx, fy, icon_sz, s, 0xFFDDDDDDu, ": Girar 90°") + gap;

    renderer_draw_text(cx, fy + 1.0f, 0xFFDDDDDDu, "Sel: Menu", s);
    cx += renderer_measure_text("Sel: Menu", s) + gap;
    renderer_draw_text(cx, fy + 1.0f, 0xFFDDDDDDu, "Start: HUD", s);
}

void ui_draw_reader_menu(const PsphqDocument *doc, int selected) {
    renderer_draw_rect(0.0f, 0.0f, (float)PSP_SCREEN_W, (float)PSP_SCREEN_H, 0x99000000u);

    const float mx = 110.0f;
    const float my = 70.0f;
    const float mw = 260.0f;
    const float mh = 132.0f;

    renderer_draw_rect(mx, my, mw, mh, 0xF01C1814u);
    renderer_draw_rect_outline(mx, my, mw, mh, 1.5f, 0xFF4CA8FFu);
    renderer_draw_text(mx + 16.0f, my + 12.0f, 0xFF99D0FFu, "MENU DE LEITURA", 0.95f);
    renderer_draw_rect(mx + 12.0f, my + 28.0f, mw - 24.0f, 1.0f, 0xFF483D32u);

    char cap_opt[64];
    uint16_t ch_cnt = doc ? doc->header.chapter_count : 0;
    if (ch_cnt > 0) {
        snprintf(cap_opt, sizeof(cap_opt), "Capítulos (%u)", (unsigned)ch_cnt);
    } else {
        snprintf(cap_opt, sizeof(cap_opt), "Capítulos (nenhum)");
    }

    const char *items[3] = {
        "Continuar leitura",
        cap_opt,
        "Voltar à Biblioteca"
    };

    for (int i = 0; i < 3; ++i) {
        float iy = my + 38.0f + (float)i * 22.0f;
        int is_sel = (i == selected);
        int disabled = (i == 1 && ch_cnt == 0);
        if (is_sel) {
            renderer_draw_rect(mx + 12.0f, iy, mw - 24.0f, 18.0f, 0xFF6B431Eu);
            renderer_draw_rect(mx + 12.0f, iy, 3.0f, 18.0f, 0xFF4CA8FFu);
        }
        uint32_t col = disabled ? 0xFF777777u : (is_sel ? 0xFFFFFFFFu : 0xFFDDDDDDu);
        renderer_draw_text(mx + 22.0f, iy + 5.0f, col, items[i], 0.95f);
    }

    float fx = mx + 16.0f;
    fx = draw_icon_label(PSP_ICON_CROSS, fx, my + 112.0f, 8.0f, 0.85f, 0xFFCCCCCCu, "Selecionar") + 16.0f;
    draw_icon_label(PSP_ICON_CIRCLE, fx, my + 112.0f, 8.0f, 0.85f, 0xFFCCCCCCu, "Fechar");
}

void ui_draw_chapters(const PsphqDocument *doc, int selected, int scroll) {
    renderer_draw_rect(0.0f, 0.0f, (float)PSP_SCREEN_W, (float)PSP_SCREEN_H, 0xA8000000u);

    const float mx = 42.0f;
    const float my = 26.0f;
    const float mw = 396.0f;
    const float mh = 220.0f;

    renderer_draw_rect(mx, my, mw, mh, 0xF21A1612u);
    renderer_draw_rect_outline(mx, my, mw, mh, 1.5f, 0xFF4CA8FFu);
    renderer_draw_text(mx + 14.0f, my + 10.0f, 0xFF99D0FFu, "SUMÁRIO DE CAPÍTULOS", 0.95f);
    renderer_draw_rect(mx + 10.0f, my + 26.0f, mw - 20.0f, 1.0f, 0xFF483D32u);

    int total = (doc && doc->chapters) ? (int)doc->header.chapter_count : 0;
    if (total == 0) {
        renderer_draw_text(mx + 20.0f, my + 90.0f, 0xFFAAAAAAu,
                           "Este arquivo não possui sumário.", 0.95f);
    } else {
        int start = scroll;
        if (start < 0) start = 0;
        int end = start + CHAPTER_VISIBLE_ROWS;
        if (end > total) end = total;

        for (int i = start; i < end; ++i) {
            int row = i - start;
            float ry = my + 32.0f + (float)row * 18.0f;
            int is_sel = (i == selected);

            if (is_sel) {
                renderer_draw_rect(mx + 10.0f, ry, mw - 26.0f, 16.0f, 0xFF6B431Eu);
                renderer_draw_rect(mx + 10.0f, ry, 3.0f, 16.0f, 0xFF4CA8FFu);
            }

            char pg_str[20];
            snprintf(pg_str, sizeof(pg_str), "Pág. %u",
                     (unsigned)(doc->chapters[i].page_index + 1));
            float pg_w = renderer_measure_text(pg_str, 0.85f);
            renderer_draw_text(mx + mw - 22.0f - pg_w, ry + 4.0f,
                               0xFF88EE99u, pg_str, 0.85f);

            char title_disp[96];
            float avail_w = (mw - 42.0f) - pg_w;
            format_middle_ellipsis(doc->chapters[i].title, avail_w, 0.90f,
                                   title_disp, sizeof(title_disp));
            renderer_draw_text(mx + 18.0f, ry + 4.0f,
                               is_sel ? 0xFFFFFFFFu : 0xFFE0E0E0u, title_disp, 0.90f);
        }

        if (total > CHAPTER_VISIBLE_ROWS) {
            float track_h = (float)CHAPTER_VISIBLE_ROWS * 18.0f;
            float thumb_h = track_h * ((float)CHAPTER_VISIBLE_ROWS / (float)total);
            if (thumb_h < 14.0f) thumb_h = 14.0f;
            float max_sc = (float)(total - CHAPTER_VISIBLE_ROWS);
            float thumb_y = my + 32.0f + ((float)scroll / max_sc) * (track_h - thumb_h);
            renderer_draw_rect(mx + mw - 12.0f, my + 32.0f, 3.0f, track_h, 0xFF2E261Eu);
            renderer_draw_rect(mx + mw - 12.0f, thumb_y, 3.0f, thumb_h, 0xFF4CA8FFu);
        }
    }

    renderer_draw_rect(mx + 10.0f, my + 196.0f, mw - 20.0f, 1.0f, 0xFF483D32u);
    float fx = mx + 16.0f;
    fx = draw_icon_label(PSP_ICON_CROSS, fx, my + 202.0f, 8.0f, 0.85f, 0xFFCCCCCCu, "Ir para capítulo") + 16.0f;
    draw_icon_label(PSP_ICON_CIRCLE, fx, my + 202.0f, 8.0f, 0.85f, 0xFFCCCCCCu, "Voltar");
}
