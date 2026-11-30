#ifndef PSPHQ_READER_H
#define PSPHQ_READER_H

#include <stdint.h>
#include <stdio.h>
#include "format.h"

#define PSP_SCREEN_W 480
#define PSP_SCREEN_H 272
#define PSP_BUF_W    512

#define PSPHQ_ROOT_DIR           "ms0:/HQ"
#define PSPHQ_PROGRESS_FILE      "ms0:/HQ/.progress.dat"
#define PSPHQ_MAX_FILES          256
#define PSPHQ_MAX_PATH           256
#define PSPHQ_MAX_REL_PATH       192
#define PSPHQ_MAX_PROGRESS       256
#define PSPHQ_HUD_TIMEOUT_FRAMES 150 /* 2.5 segundos a 60 FPS */
#define PSPHQ_OVERVIEW_SIZE      512u
#define PSPHQ_GRID_COLS          4
#define PSPHQ_GRID_ROWS          2
#define PSPHQ_GRID_SLOTS         (PSPHQ_GRID_COLS * PSPHQ_GRID_ROWS)

typedef enum {
    APP_STATE_FILE_BROWSER = 0,
    APP_STATE_READING      = 1,
    APP_STATE_READER_MENU  = 2,
    APP_STATE_CHAPTERS     = 3
} AppState;

typedef enum {
    VIEW_MODE_GRID = 0,
    VIEW_MODE_LIST = 1
} BrowserViewMode;

typedef enum {
    FIT_MODE_WIDTH = 0,
    FIT_MODE_PAGE  = 1
} FitMode;

typedef enum {
    PSP_ICON_CROSS    = 0,
    PSP_ICON_CIRCLE   = 1,
    PSP_ICON_TRIANGLE = 2,
    PSP_ICON_SQUARE   = 3
} PspButtonIcon;

typedef struct {
    FILE              *fp;
    PsphqHeader        header;
    PsphqPageEntry    *pages;
    PsphqChapterEntry *chapters;
    char               filepath[PSPHQ_MAX_PATH];
    char               rel_path[PSPHQ_MAX_REL_PATH];
    char               filename[128];
} PsphqDocument;

typedef struct {
    uint32_t  page_index;
    uint16_t  width;
    uint16_t  height;
    uint16_t  tiles_x;
    uint16_t  tiles_y;
    uint8_t **tiles;
    uint32_t  tile_count;
    uint8_t  *overview;   /* Textura swizzled 512x512 para zoom baixo/Página Inteira */
    uint16_t  overview_w; /* Largura útil dentro da overview (1..512) */
    uint16_t  overview_h; /* Altura útil dentro da overview (1..512) */
    int       is_color;   /* 1 = GU_PSM_5650 colorido, 0 = GU_PSM_T8 8-bit */
    int       theme;      /* PsphqTheme para páginas 8-bit */
} PsphqLoadedPage;

typedef struct {
    float cx;
    float cy;
    float zoom;
    float target_cx;
    float target_cy;
    float target_zoom;
    int   rotated;     /* 0 = Horizontal (480x272), 1 = Vertical (272x480) */
    int   fit_mode;    /* FIT_MODE_WIDTH ou FIT_MODE_PAGE */
    int   zoom_preset; /* Índice de zoom manual */
} ReaderCamera;

typedef struct {
    char name[128];
    char display_name[128];
    char full_path[PSPHQ_MAX_PATH];
    char rel_path[PSPHQ_MAX_REL_PATH];
    int  is_dir;
} BrowserEntry;

typedef struct {
    int      loaded; /* 0=vazio, 1=arquivo, 2=pasta, -1=erro */
    int      is_dir;
    uint32_t page_count;
    uint16_t flags;
    int      saved_page; /* -1 se Novo */
    int      dir_item_count;
    int      has_thumb;
    uint16_t thumb_w;
    uint16_t thumb_h;
    uint8_t *thumb_buf; /* Buffer único 64 KiB (128x256 BGR565) */
} BrowserPreview;

typedef struct {
    int      entry_index;
    int      valid;
    int      is_dir;
    int      has_thumb;
    uint16_t thumb_w;
    uint16_t thumb_h;
    uint32_t page_count;
    int      saved_page;
    uint8_t *thumb_buf; /* 64 KiB por slot visível na grade */
} GridThumbSlot;

typedef struct {
    char            current_dir[PSPHQ_MAX_PATH];
    BrowserEntry    entries[PSPHQ_MAX_FILES];
    int             count;
    int             selected;
    int             scroll;
    int             sel_idle_frames;
    int             view_mode; /* VIEW_MODE_GRID ou VIEW_MODE_LIST */
    char            status_msg[128];
    BrowserPreview  preview;
    GridThumbSlot   grid_slots[PSPHQ_GRID_SLOTS];
    int             grid_window_start;
} FileBrowser;

typedef struct {
    char     rel_path[PSPHQ_MAX_REL_PATH];
    uint32_t last_page;
    uint32_t total_pages;
} ProgressRecord;

typedef struct {
    ProgressRecord records[PSPHQ_MAX_PROGRESS];
    uint32_t       count;
} ProgressStore;

/* format_loader.c */
int  psphq_open_document(const char *path, const char *rel_path, PsphqDocument *doc);
void psphq_close_document(PsphqDocument *doc);
int  psphq_load_page(PsphqDocument *doc, uint32_t page_index, PsphqLoadedPage *out_page);
void psphq_free_page(PsphqLoadedPage *page);
int  psphq_load_preview(const char *path, uint8_t *thumb_buf,
                        PsphqHeader *out_hdr, int *out_has_thumb);

void psphq_progress_load(ProgressStore *store, const char *path);
int  psphq_progress_get(const ProgressStore *store, const char *rel_path);
void psphq_progress_set(ProgressStore *store, const char *rel_path,
                        uint32_t last_page, uint32_t total_pages,
                        const char *save_path);

/* renderer.c */
void     renderer_init(void);
void     renderer_shutdown(void);
void     renderer_begin_frame(uint32_t clear_color);
void     renderer_end_frame(void);
uint32_t renderer_theme_clear_color(const PsphqLoadedPage *page);

float renderer_fit_width_zoom(const PsphqLoadedPage *page, int rotated);
float renderer_fit_page_zoom(const PsphqLoadedPage *page, int rotated);
void  renderer_reset_camera(ReaderCamera *cam, const PsphqLoadedPage *page,
                            int keep_rotation, int keep_fit_mode);
void  renderer_toggle_fit_mode(ReaderCamera *cam, const PsphqLoadedPage *page);
void  renderer_step_zoom(ReaderCamera *cam, const PsphqLoadedPage *page, int delta);
void  renderer_clamp_camera(ReaderCamera *cam, const PsphqLoadedPage *page);
void  renderer_update_camera(ReaderCamera *cam, const PsphqLoadedPage *page, float dt_factor);
void  renderer_draw_page(const PsphqLoadedPage *page, const ReaderCamera *cam);

void  renderer_draw_rect(float x, float y, float w, float h, uint32_t abgr_color);
void  renderer_draw_rect_outline(float x, float y, float w, float h, float t, uint32_t abgr_color);
void  renderer_draw_psp_icon(PspButtonIcon icon, float x, float y, float size);
void  renderer_draw_thumb(float x, float y, float w, float h,
                          const uint8_t *thumb_buf, uint16_t thumb_w, uint16_t thumb_h);
void  renderer_set_scissor(int x0, int y0, int x1, int y1);
void  renderer_reset_scissor(void);
float renderer_measure_text(const char *text, float scale);
void  renderer_draw_text(float x, float y, uint32_t abgr_color, const char *text, float scale);

/* ui.c */
void ui_browser_init(FileBrowser *browser, const ProgressStore *progress);
void ui_browser_shutdown(FileBrowser *browser);
void ui_browser_scan(FileBrowser *browser, const ProgressStore *progress);
void ui_browser_update_preview(FileBrowser *browser, const ProgressStore *progress);
void ui_browser_refresh_grid(FileBrowser *browser, const ProgressStore *progress);
int  ui_browser_is_root(const FileBrowser *browser);
void ui_browser_enter(FileBrowser *browser, const ProgressStore *progress);
void ui_browser_up(FileBrowser *browser, const ProgressStore *progress);
void ui_draw_browser(const FileBrowser *browser, int has_open_doc);
void ui_draw_hud(const PsphqDocument *doc, const PsphqLoadedPage *page,
                 const ReaderCamera *cam, int hud_visible);
void ui_draw_reader_menu(const PsphqDocument *doc, int selected);
void ui_draw_chapters(const PsphqDocument *doc, int selected, int scroll);

#endif /* PSPHQ_READER_H */
