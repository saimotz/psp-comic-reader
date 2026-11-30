#include "reader.h"

#include <math.h>
#include <pspctrl.h>
#include <pspkernel.h>
#include <psppower.h>
#include <stdio.h>
#include <string.h>

PSP_MODULE_INFO("PSPComicReader", 0, 3, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

static volatile int g_running = 1;

static int exit_callback(int arg1, int arg2, void *common) {
    (void)arg1;
    (void)arg2;
    (void)common;
    g_running = 0;
    return 0;
}

static int callback_thread(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

static int setup_callbacks(void) {
    int thid = sceKernelCreateThread(
        "update_thread", callback_thread, 0x11, 0xFA0, 0, NULL
    );
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, NULL);
    }
    return thid;
}

static void map_directional_input(int rotated, float in_x, float in_y,
                                  float *out_x, float *out_y) {
    if (rotated) {
        *out_x = in_y;
        *out_y = -in_x;
    } else {
        *out_x = in_x;
        *out_y = in_y;
    }
}

static int open_comic_at_progress(const BrowserEntry *entry, ProgressStore *progress,
                                  PsphqDocument *doc, PsphqLoadedPage *page,
                                  ReaderCamera *cam) {
    psphq_free_page(page);
    psphq_close_document(doc);

    if (psphq_open_document(entry->full_path, entry->rel_path, doc) != 0) {
        return -1;
    }

    uint32_t start_page = 0;
    int saved = psphq_progress_get(progress, entry->rel_path);
    if (saved >= 0 && (uint32_t)saved < doc->header.page_count) {
        start_page = (uint32_t)saved;
    }

    if (psphq_load_page(doc, start_page, page) != 0) {
        psphq_close_document(doc);
        return -2;
    }

    renderer_reset_camera(cam, page, 1, 0);
    psphq_progress_set(progress, doc->rel_path, start_page,
                       doc->header.page_count, PSPHQ_PROGRESS_FILE);
    return 0;
}

static int change_page(PsphqDocument *doc, PsphqLoadedPage *page,
                       ReaderCamera *cam, ProgressStore *progress,
                       int target_page) {
    if (!doc || !doc->fp) return -1;
    if (target_page < 0 || (uint32_t)target_page >= doc->header.page_count) {
        return -1;
    }
    if (psphq_load_page(doc, (uint32_t)target_page, page) != 0) {
        return -2;
    }

    renderer_reset_camera(cam, page, 1, 1);
    psphq_progress_set(progress, doc->rel_path, (uint32_t)target_page,
                       doc->header.page_count, PSPHQ_PROGRESS_FILE);
    return 0;
}

static void sync_browser_scroll(FileBrowser *browser) {
    if (!browser || browser->count <= 0) {
        if (browser) browser->scroll = 0;
        return;
    }
    if (browser->view_mode == VIEW_MODE_GRID) {
        int row_sel = browser->selected / PSPHQ_GRID_COLS;
        int row_top = browser->scroll / PSPHQ_GRID_COLS;
        if (row_sel < row_top) {
            row_top = row_sel;
        } else if (row_sel >= row_top + PSPHQ_GRID_ROWS) {
            row_top = row_sel - (PSPHQ_GRID_ROWS - 1);
        }
        browser->scroll = row_top * PSPHQ_GRID_COLS;
    } else {
        if (browser->selected < browser->scroll) {
            browser->scroll = browser->selected;
        } else if (browser->selected >= browser->scroll + 10) {
            browser->scroll = browser->selected - 9;
        }
    }
}

static void browser_move_selection(FileBrowser *browser, const ProgressStore *progress,
                                   int delta) {
    if (!browser || browser->count <= 0) return;
    int old_sel = browser->selected;
    int next_sel = old_sel + delta;
    if (next_sel < 0) next_sel = 0;
    if (next_sel >= browser->count) next_sel = browser->count - 1;
    if (next_sel == old_sel) return;

    browser->selected = next_sel;
    browser->sel_idle_frames = 0;
    sync_browser_scroll(browser);
    if (browser->view_mode == VIEW_MODE_GRID) {
        ui_browser_refresh_grid(browser, progress);
    }
    ui_browser_update_preview(browser, progress);
}

int main(void) {
    setup_callbacks();
    scePowerSetClockFrequency(333, 333, 166);

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    renderer_init();

    ProgressStore progress;
    psphq_progress_load(&progress, PSPHQ_PROGRESS_FILE);

    PsphqDocument doc;
    PsphqLoadedPage page;
    ReaderCamera cam;
    FileBrowser browser;

    memset(&doc, 0, sizeof(doc));
    memset(&page, 0, sizeof(page));
    memset(&cam, 0, sizeof(cam));

    ui_browser_init(&browser, &progress);

    AppState state = APP_STATE_FILE_BROWSER;
    int hud_visible = 1;
    int hud_timer = PSPHQ_HUD_TIMEOUT_FRAMES;
    uint32_t prev_buttons = 0;

    int nav_hold_dir = 0;
    int nav_hold_frames = 0;

    int reader_menu_sel = 0;
    int chapter_sel = 0;
    int chapter_scroll = 0;

    while (g_running) {
        SceCtrlData pad;
        sceCtrlReadBufferPositive(&pad, 1);
        uint32_t pressed = pad.Buttons & ~prev_buttons;
        uint32_t held = pad.Buttons;
        prev_buttons = pad.Buttons;

        if (state == APP_STATE_FILE_BROWSER) {
            if (browser.count > 0) {
                int step = 0;
                int v_step = (browser.view_mode == VIEW_MODE_GRID) ? PSPHQ_GRID_COLS : 1;

                if (pressed & PSP_CTRL_UP) {
                    step = -v_step;
                    nav_hold_dir = -v_step;
                    nav_hold_frames = 0;
                } else if (pressed & PSP_CTRL_DOWN) {
                    step = +v_step;
                    nav_hold_dir = +v_step;
                    nav_hold_frames = 0;
                } else if ((browser.view_mode == VIEW_MODE_GRID) && (pressed & PSP_CTRL_LEFT)) {
                    step = -1;
                    nav_hold_dir = -1;
                    nav_hold_frames = 0;
                } else if ((browser.view_mode == VIEW_MODE_GRID) && (pressed & PSP_CTRL_RIGHT)) {
                    step = +1;
                    nav_hold_dir = +1;
                    nav_hold_frames = 0;
                } else if ((held & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) && nav_hold_dir != 0) {
                    nav_hold_frames++;
                    if (nav_hold_frames >= 16 && (nav_hold_frames % 5) == 0) {
                        step = nav_hold_dir;
                    }
                } else {
                    nav_hold_dir = 0;
                    nav_hold_frames = 0;
                }

                if (step != 0) {
                    browser_move_selection(&browser, &progress, step);
                } else {
                    browser.sel_idle_frames++;
                }

                if (pressed & PSP_CTRL_CROSS) {
                    const BrowserEntry *sel = &browser.entries[browser.selected];
                    if (sel->is_dir) {
                        ui_browser_enter(&browser, &progress);
                    } else if (open_comic_at_progress(sel, &progress, &doc, &page, &cam) == 0) {
                        state = APP_STATE_READING;
                        hud_visible = 1;
                        hud_timer = PSPHQ_HUD_TIMEOUT_FRAMES;
                    } else {
                        snprintf(browser.status_msg, sizeof(browser.status_msg),
                                 "Erro ao abrir %.90s", sel->display_name);
                    }
                }
            }

            if (pressed & PSP_CTRL_CIRCLE) {
                if (!ui_browser_is_root(&browser)) {
                    ui_browser_up(&browser, &progress);
                }
            }

            if (pressed & PSP_CTRL_SQUARE) {
                browser.view_mode = (browser.view_mode == VIEW_MODE_GRID)
                                    ? VIEW_MODE_LIST
                                    : VIEW_MODE_GRID;
                browser.sel_idle_frames = 0;
                sync_browser_scroll(&browser);
                if (browser.view_mode == VIEW_MODE_GRID) {
                    ui_browser_refresh_grid(&browser, &progress);
                }
                ui_browser_update_preview(&browser, &progress);
            }

            if (pressed & PSP_CTRL_TRIANGLE) {
                ui_browser_scan(&browser, &progress);
            }

            if ((pressed & PSP_CTRL_SELECT) && doc.fp != NULL) {
                state = APP_STATE_READING;
                hud_visible = 1;
                hud_timer = PSPHQ_HUD_TIMEOUT_FRAMES;
            }

            renderer_begin_frame(0xFF14100Cu);
            ui_draw_browser(&browser, doc.fp != NULL);
            renderer_end_frame();
        } else if (state == APP_STATE_READING) {
            if (pressed & PSP_CTRL_SELECT) {
                state = APP_STATE_READER_MENU;
                reader_menu_sel = 0;
            }

            if (pressed & PSP_CTRL_START) {
                hud_visible = !hud_visible;
                hud_timer = hud_visible ? PSPHQ_HUD_TIMEOUT_FRAMES : 0;
            }

            int turned_page = 0;
            if (pressed & PSP_CTRL_LTRIGGER) {
                if (page.page_index > 0) {
                    if (change_page(&doc, &page, &cam, &progress, (int)page.page_index - 1) == 0) {
                        turned_page = 1;
                    }
                }
            }
            if (pressed & PSP_CTRL_RTRIGGER) {
                if (page.page_index + 1 < doc.header.page_count) {
                    if (change_page(&doc, &page, &cam, &progress, (int)page.page_index + 1) == 0) {
                        turned_page = 1;
                    }
                }
            }
            if (turned_page) {
                hud_visible = 0;
                hud_timer = 0;
            }

            if (pressed & PSP_CTRL_SQUARE) {
                cam.rotated = !cam.rotated;
                if (cam.fit_mode == FIT_MODE_PAGE) {
                    cam.target_zoom = renderer_fit_page_zoom(&page, cam.rotated);
                } else {
                    float fit_w = renderer_fit_width_zoom(&page, cam.rotated);
                    if (cam.zoom_preset == 0 || cam.target_zoom < fit_w) {
                        cam.target_zoom = fit_w;
                    }
                }
                renderer_clamp_camera(&cam, &page);
            }

            if (pressed & PSP_CTRL_TRIANGLE) {
                renderer_toggle_fit_mode(&cam, &page);
            }

            if (pressed & PSP_CTRL_CROSS) {
                renderer_step_zoom(&cam, &page, +1);
            }
            if (pressed & PSP_CTRL_CIRCLE) {
                renderer_step_zoom(&cam, &page, -1);
            }

            float dpad_raw_x = 0.0f;
            float dpad_raw_y = 0.0f;
            if (held & PSP_CTRL_LEFT)  dpad_raw_x -= 1.0f;
            if (held & PSP_CTRL_RIGHT) dpad_raw_x += 1.0f;
            if (held & PSP_CTRL_UP)    dpad_raw_y -= 1.0f;
            if (held & PSP_CTRL_DOWN)  dpad_raw_y += 1.0f;

            if (dpad_raw_x != 0.0f || dpad_raw_y != 0.0f) {
                float dpad_x = 0.0f, dpad_y = 0.0f;
                map_directional_input(cam.rotated, dpad_raw_x, dpad_raw_y, &dpad_x, &dpad_y);
                float dpad_speed = 9.0f / cam.zoom;
                cam.target_cx += dpad_x * dpad_speed;
                cam.target_cy += dpad_y * dpad_speed;
            }

            float ax = ((float)pad.Lx - 128.0f) / 128.0f;
            float ay = ((float)pad.Ly - 128.0f) / 128.0f;
            if (fabsf(ax) < 0.18f) ax = 0.0f;
            if (fabsf(ay) < 0.18f) ay = 0.0f;

            if (ax != 0.0f || ay != 0.0f) {
                float pan_x = 0.0f, pan_y = 0.0f;
                map_directional_input(cam.rotated, ax, ay, &pan_x, &pan_y);
                float analog_speed = 11.0f / cam.zoom;
                cam.target_cx += pan_x * analog_speed;
                cam.target_cy += pan_y * analog_speed;
            }

            if (hud_visible) {
                uint32_t activity_mask = PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT |
                                         PSP_CTRL_RIGHT | PSP_CTRL_CROSS | PSP_CTRL_CIRCLE |
                                         PSP_CTRL_SQUARE | PSP_CTRL_TRIANGLE;
                if ((held & activity_mask) || ax != 0.0f || ay != 0.0f) {
                    hud_timer = PSPHQ_HUD_TIMEOUT_FRAMES;
                } else if (hud_timer > 0) {
                    hud_timer--;
                    if (hud_timer == 0) {
                        hud_visible = 0;
                    }
                }
            }

            renderer_update_camera(&cam, &page, 0.22f);

            renderer_begin_frame(renderer_theme_clear_color(&page));
            renderer_draw_page(&page, &cam);
            ui_draw_hud(&doc, &page, &cam, hud_visible);
            renderer_end_frame();
        } else if (state == APP_STATE_READER_MENU) {
            if (pressed & PSP_CTRL_UP) {
                reader_menu_sel = (reader_menu_sel + 2) % 3;
            }
            if (pressed & PSP_CTRL_DOWN) {
                reader_menu_sel = (reader_menu_sel + 1) % 3;
            }
            if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_SELECT)) {
                state = APP_STATE_READING;
            }
            if (pressed & PSP_CTRL_CROSS) {
                if (reader_menu_sel == 0) {
                    state = APP_STATE_READING;
                } else if (reader_menu_sel == 1 && doc.header.chapter_count > 0) {
                    chapter_sel = 0;
                    chapter_scroll = 0;
                    /* Posiciona seleção inicial no capítulo correspondente à página atual */
                    for (uint16_t c = 0; c < doc.header.chapter_count; ++c) {
                        if (doc.chapters[c].page_index <= page.page_index) {
                            chapter_sel = (int)c;
                        }
                    }
                    if (chapter_sel >= 9) chapter_scroll = chapter_sel - 8;
                    state = APP_STATE_CHAPTERS;
                } else if (reader_menu_sel == 2) {
                    state = APP_STATE_FILE_BROWSER;
                    browser.sel_idle_frames = 0;
                    if (browser.view_mode == VIEW_MODE_GRID) {
                        ui_browser_refresh_grid(&browser, &progress);
                    }
                    ui_browser_update_preview(&browser, &progress);
                }
            }

            renderer_begin_frame(renderer_theme_clear_color(&page));
            renderer_draw_page(&page, &cam);
            ui_draw_reader_menu(&doc, reader_menu_sel);
            renderer_end_frame();
        } else {
            /* APP_STATE_CHAPTERS */
            int ch_total = (int)doc.header.chapter_count;
            if (ch_total > 0) {
                int step = 0;
                if (pressed & PSP_CTRL_UP) {
                    step = -1;
                    nav_hold_dir = -1;
                    nav_hold_frames = 0;
                } else if (pressed & PSP_CTRL_DOWN) {
                    step = +1;
                    nav_hold_dir = +1;
                    nav_hold_frames = 0;
                } else if ((held & (PSP_CTRL_UP | PSP_CTRL_DOWN)) && nav_hold_dir != 0) {
                    nav_hold_frames++;
                    if (nav_hold_frames >= 16 && (nav_hold_frames % 4) == 0) {
                        step = nav_hold_dir;
                    }
                } else {
                    nav_hold_dir = 0;
                    nav_hold_frames = 0;
                }

                if (step != 0) {
                    chapter_sel += step;
                    if (chapter_sel < 0) chapter_sel = 0;
                    if (chapter_sel >= ch_total) chapter_sel = ch_total - 1;
                    if (chapter_sel < chapter_scroll) chapter_scroll = chapter_sel;
                    if (chapter_sel >= chapter_scroll + 9) chapter_scroll = chapter_sel - 8;
                }

                if (pressed & PSP_CTRL_CROSS) {
                    uint32_t target = doc.chapters[chapter_sel].page_index;
                    change_page(&doc, &page, &cam, &progress, (int)target);
                    state = APP_STATE_READING;
                    hud_visible = 1;
                    hud_timer = PSPHQ_HUD_TIMEOUT_FRAMES;
                }
            }

            if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_SELECT)) {
                state = APP_STATE_READER_MENU;
            }

            renderer_begin_frame(renderer_theme_clear_color(&page));
            renderer_draw_page(&page, &cam);
            ui_draw_chapters(&doc, chapter_sel, chapter_scroll);
            renderer_end_frame();
        }
    }

    psphq_free_page(&page);
    psphq_close_document(&doc);
    ui_browser_shutdown(&browser);
    renderer_shutdown();
    sceKernelExitGame();
    return 0;
}
