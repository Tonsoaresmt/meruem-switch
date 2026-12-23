// Meruem - Leitor de CBZ para Nintendo Switch
//
// Etapa 1 de toque/retrato: orientacao RETRATO por padrao (render rotacionado),
// botao GIRAR na tela, e controle por TOQUE (tocar laterais vira pagina, tocar
// em linhas abre, botoes na tela pra voltar/girar). Os botoes do controle
// continuam funcionando (essenciais no modo dock, que nao tem toque).
//
// === PARAFUSOS DE CALIBRACAO (ajustar depois do 1o teste no hardware) ===
//   ROT_ANGLE: 90.0 ou 270.0  -> se a imagem aparecer de cabeca pra baixo, troque.
//   O mapeamento do toque acompanha o ROT_ANGLE automaticamente (screen_to_logical).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <ctype.h>
#include <stdint.h>
#include <time.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <zlib.h>
#include <curl/curl.h>
#include <limits.h>
#include <SDL.h>
#include <SDL_image.h>
#include <mupdf/fitz.h>
#include <switch.h>
#include "net.h"
#include "cJSON.h"
#include "text.h"
#include "store.h"
#include "update.h"
#include "other_apps.h"
#include "browse_job.h"
#include "catalog_view.h"
#include "catalog_cache.h"
#include "reading_choice.h"
#include "download_job.h"
#include "webtoon_scroll.h"
#include "page_image.h"

#define WIN_W 1280
#define WIN_H 720
#define ROT_ANGLE 90.0     // <-- calibrar: 90.0 ou 270.0
#define DEFAULT_SERVER "https://meruem.tonserverlocal.uk"

#define TB        58       // altura da barra de topo
#define LIST_Y    76
#define ROW_H     74
#define FOOTER_H  58
#define CAT_STATUS_H 48
#define PAGE_SIZE 40
#define DISCOVERY_MIN_SERIES 8
#define TAP_THRESH 24      // movimento (px logicos) abaixo disso = toque, acima = arrasto
#define COVER_CACHE_MAX 48
#define PAGE_CACHE_MAX 5
#define PAGE_TRANSFER_LIMIT (32u * 1024u * 1024u)
#define PAGE_TEXTURE_BUDGET (64u * 1024u * 1024u)
#define READER_ZOOM_MIN 1.0f
#define READER_ZOOM_MAX 4.0f
#define READER_PINCH_DEADZONE 0.12f
#define READER_OVERLAY_MS 2200
#define NEXT_CHAPTER_MS 5000
#define OFFLINE_DIR "sdmc:/switch/Meruem/offline"
#define BOOKS_DIR "sdmc:/switch/Meruem/books"
#define LOCAL_ROOT_DEFAULT "sdmc:/Mangas"
#define LOCAL_BOOKS_DEFAULT "sdmc:/Livros"
#define LOCAL_ROOT_LEGACY "sdmc:/switch/Meruem/local"
#define OFFLINE_COUNT_CACHE_MAX 128
#define LOCAL_MAX_ITEMS 220
#define LOCAL_MAX_PAGES 1000
#define LOCAL_PATH_MAX 512
#define QR_MAX_ROWS 96
#define QR_MAX_COLS 96
#define CBZ_MAX_IMAGE_BYTES (64u * 1024u * 1024u)
#define DOC_EPUB_EM_BASE 20
#define DOC_EPUB_EM_STEP 7
#define DOC_TEXT_SCALE_COUNT 4
#define DOC_TEXT_SCALE_DEFAULT 1
#define DOC_READER_BOTTOM_SAFE 22

#define JOY_A      0
#define JOY_B      1
#define JOY_X      2
#define JOY_Y      3
#define JOY_L      6
#define JOY_R      7
#define JOY_PLUS   10
#define JOY_MINUS  11
#define JOY_DLEFT  12
#define JOY_UP     13
#define JOY_DRIGHT 14
#define JOY_DOWN   15
#define JOY_ZL     8
#define JOY_ZR     9

typedef enum { SC_SERIES, SC_FAVORITES, SC_SETTINGS, SC_AREA_SETTINGS, SC_CONTINUE, SC_OFFLINE, SC_LOCAL, SC_LOCAL_PICKER, SC_CHAPTERS, SC_READER } Screen;
typedef enum { AREA_MANGA, AREA_COMICS, AREA_BOOKS, AREA_DOWNLOADED, AREA_LOCAL, AREA_COUNT } AreaType;
typedef enum { READER_SRC_REMOTE, READER_SRC_OFFLINE, READER_SRC_LOCAL, READER_SRC_CBZ, READER_SRC_DOC } ReaderSource;
typedef enum {
    PAGE_OK, PAGE_ERROR_LOCAL, PAGE_ERROR_SAVED_IMAGE, PAGE_ERROR_IMAGE,
    PAGE_ERROR_CONNECTION, PAGE_ERROR_SERVER, PAGE_ERROR_ACCESS, PAGE_ERROR_MISSING,
    PAGE_ERROR_LIMIT, PAGE_ERROR_STORAGE, PAGE_ERROR_OTHER
} PageError;

static SDL_Renderer *gRen = NULL;
static SDL_Texture  *gCanvas = NULL;
static int g_portrait = 1;

static char *g_token = NULL;
static char g_server[256] = {0};
static char g_username[96] = {0};
static int g_offline_mode = 0;
static const char *AREA_KEYS[AREA_COUNT] = { "manga", "comics", "books", "", "" };
static const char *AREA_LABELS[AREA_COUNT] = { "Mangas", "HQ", "Livros", "Baixados", "Local" };
static int areaIdx = AREA_MANGA;
static char g_search[96] = {0};
static int catViewMode = 0; // 0 = capas, 1 = lista compacta
static int catalogRandomizeNext = 1;
static int catalogTotalCache[AREA_COUNT] = {0};
// Cache de sessao do catalogo por area: torna a REVISITA de area instantanea
// (sem rede). 1a visita busca; voltar serve do cache ate o TTL expirar.
#define CAT_CACHE_TTL_MS 180000   // 3 min: depois re-busca (re-embaralha)
static cJSON *catCache[AREA_COUNT] = {0};
static Uint32 catCacheTime[AREA_COUNT] = {0};
static int catCachePage[AREA_COUNT] = {0};
static CatalogCache catalogPages;
// Cache da ultima serie aberta: re-abrir a mesma serie fica instantaneo (sem rede).
#define SER_CACHE_TTL_MS 120000
static char g_serCacheId[96] = {0};
static cJSON *g_serCache = NULL;
static Uint32 g_serCacheTime = 0;
static int g_area_hidden[AREA_COUNT] = {0};
static int settingsAreaSel = 0;

static Screen screen = SC_SERIES;
static int catalogFavorites = 0;
static int catalogLoadFailed = 0;
static int chaptersLoadFailed;
static BrowseJob catalogJob, chapterJob, favoriteJob;
static int catalogShownArea = -1, catalogShownFavorites, catalogShownPage;
static char catalogShownSearch[96];
static int catalogRetryPage;

static int profileLoaded = 0;
static int profileFailed = 0;
static char profileTier[32] = "";
static char profileAccess[128] = "";
static char profileChapters[128] = "";
static char profileBooks[128] = "";
static char profileCounts[160] = "";

static cJSON *g_cat = NULL;
static cJSON *catalogItems[PAGE_SIZE * 2];
static int catPage = 0, catTotal = 1, catCount = 0, catSel = 0, catScroll = 0;
static int catalogGesturePending;
static int catalogDragOrigin;

static cJSON *g_ser = NULL;
static int chapCount = 0, chapSel = 0, chapScroll = 0;
// Abas Capitulos/Volumes (igual ao site). chapCount continua sendo o total RAW;
// chapVisCount/chapVisMap controlam o que aparece na tela conforme a aba.
// chapTab: 0 = tudo, 1 = capitulos, 2 = volumes. Aparece so se ha MISTURA.
#define CHAP_VIS_MAX 4096
static int chapTab = 0;
static int chapVisCount = 0;
static int chapVisMap[CHAP_VIS_MAX];
static cJSON *chapterItems[CHAP_VIS_MAX];
static ReadingItem chapterReading[CHAP_VIS_MAX];
static unsigned char chapterVolume[CHAP_VIS_MAX];
static ReadingFilter chapterFilter;
static ReadingAction chapterAction;
static int chapterTarget = -1, chapterScan = -1;
static int chapterScanFocus = -1;
static DownloadJob downloadJob;
static DownloadJob downloadPaused, downloadPending[2];
static int downloadPendingCount;
static int downloadDiscardCurrent;
static int offlineRefreshPending;
static char downloadStatus[160];
static s64 offlineFreeBytes = -1;
static int chapHasVolumes = 0, chapHasChapters = 0;
static int chapVolCount = 0, chapChapCount = 0;
static char curSeriesTitle[256] = {0};
static char curSeriesId[96] = {0};
static char curSeriesCover[640] = {0};
static int curSeriesFavorite = -1;     // -1 = desconhecido, 0 = nao, 1 = sim
static int favoritesDirty = 0;
static int chapReversed = 0;              // 1 = mostrar do mais novo pro mais antigo
static Screen g_chapters_back = SC_SERIES;
static Screen g_reader_back = SC_CHAPTERS;   // pra onde o leitor volta no B

// "Continuar lendo"
static char contIds[60][96];
static int contN = 0, contSel = 0, contScroll = 0;

// Gerenciador de capitulos salvos no SD.
#define OFFLINE_LIST_MAX 4096
static char offlineIds[OFFLINE_LIST_MAX][96];
static int offlineN = 0, offlineSel = 0, offlineScroll = 0;
static int offlineSaved[OFFLINE_LIST_MAX];
static int offlinePages[OFFLINE_LIST_MAX];
static unsigned long long offlineBytes[OFFLINE_LIST_MAX];
static unsigned long long g_offlineTotalBytes = 0;   // total ocupado pelo offline no SD
static Screen g_offline_back = SC_CONTINUE;
static Screen g_local_back = SC_CONTINUE;

typedef struct {
    char name[160];
    char path[LOCAL_PATH_MAX];
    int isReadCurrent;
    int isCbz;
    int isDoc;
    int imageCount;
    int cbzCount;
    int docCount;
    int cbzPages;
    int dirCount;
    unsigned long long size;
} LocalItem;

typedef struct {
    char name[256];
    uint32_t method;
    uint32_t compSize;
    uint32_t uncompSize;
    uint32_t localHeaderOffset;
} CbzPageEntry;

static char g_local_root[LOCAL_PATH_MAX] = LOCAL_ROOT_DEFAULT;
static char g_local_cwd[LOCAL_PATH_MAX] = LOCAL_ROOT_DEFAULT;
static char g_picker_cwd[LOCAL_PATH_MAX] = LOCAL_ROOT_DEFAULT;
static LocalItem localItems[LOCAL_MAX_ITEMS];
static int localN = 0, localSel = 0, localScroll = 0;
static int localLoadFailed = 0, localTruncated = 0;
static char localStatus[192] = {0};
static char localPagePaths[LOCAL_MAX_PAGES][LOCAL_PATH_MAX];
static int localPageN = 0;
static CbzPageEntry localCbzPages[LOCAL_MAX_PAGES];
static char localCbzPath[LOCAL_PATH_MAX] = {0};
static int localCbzPageN = 0;

static char pageBase[512] = {0};
static char curChapLabel[64] = {0};
static char curBookId[96] = {0};
static int pageCount = 1, curPage = 1;
static ReaderSource g_reader_source = READER_SRC_REMOTE;
static SDL_Texture *pageTex = NULL;
static int pageTexPage = 0;
static fz_context *g_doc_ctx = NULL;
static fz_document *g_doc = NULL;
static SDL_Texture *g_doc_page_tex = NULL;
static int g_doc_reflowable = 0;
static int g_doc_failed_page = 0;
static int g_doc_text_scale = DOC_TEXT_SCALE_DEFAULT;   // 0 P, 1 M, 2 G, 3 XG
static int g_doc_page_fill_view = 0;
static int g_doc_night_mode = 0;
static int reader_pending_view_reset = 0;
static char g_self_path[512] = {0};
static int curChapIndex = -1;
static float rd_zoom = READER_ZOOM_MIN;
static float rd_pan_x = 0.0f, rd_pan_y = 0.0f;
// Modo de ajuste da pagina (imagens). Auto = comportamento inteligente por
// orientacao; os demais forcam um encaixe. Persistido por serie no store.
#define FIT_AUTO    0
#define FIT_CONTAIN 1
#define FIT_WIDTH   2
#define FIT_COUNT   3
static int g_fit_mode = FIT_AUTO;
static SDL_Joystick *g_joy = NULL;   // controle p/ ler analogicos (zoom/pan no reader)
static int g_joy_axes = 0;           // >=4 = dois sticks (Pro/2 Joy-Con); 2 = 1 Joy-Con
static Uint32 rd_lastTapTime = 0;   // p/ detectar toque duplo (zoom)
static int rd_lastTapX = 0, rd_lastTapY = 0;
static Uint32 reader_overlay_until = 0;
static int next_prompt_cancelled = 0;
static Uint32 next_prompt_started = 0;

typedef struct {
    char id[96];
    char url[640];
    char token[512];
    SDL_Texture *tex;
    SDL_Thread *thread;
    SDL_Surface *surface;
    SDL_atomic_t ready, cancel;
    int failed;
    Uint32 failedAt;
    uint64_t used;
    int wanted;
} CoverCacheEntry;

static CoverCacheEntry g_cover_cache[COVER_CACHE_MAX];
// Limit both starts per frame and outstanding thumbnails.
#define COVER_STARTS_PER_FRAME 3
#define COVER_WORKERS_MAX 4
static int g_cover_started_this_frame = 0;
static uint64_t g_cover_clock;

typedef struct {
    char bookId[96];
    char baseUrl[512];
    char localPath[LOCAL_PATH_MAX];
    char cbzName[256];
    uint32_t cbzMethod;
    uint32_t cbzCompSize;
    uint32_t cbzUncompSize;
    uint32_t cbzLocalHeaderOffset;
    char token[512];
    int page;
    int source;
    int offlineMode;
    int skipOffline;
    int fromOffline;
    int retrying;
    int deferred;
    SDL_Texture *tex;
    SDL_Thread *thread;
    SDL_Surface *surface;
    size_t textureBytes;
    int maxHeight;
    SDL_atomic_t ready, cancel;
    PageError failed;
    Uint32 lastUsed;
} PageCacheEntry;

static PageCacheEntry g_page_cache[PAGE_CACHE_MAX];
static SDL_mutex *pageDecodeLock;

typedef struct {
    char id[96];
    int pages;
    int count;
} OfflineCountEntry;

static OfflineCountEntry g_offline_counts[OFFLINE_COUNT_CACHE_MAX];

// estado do toque
static int  fingerDown = 0;
static int  downLX = 0, downLY = 0, lastLY = 0, movedMax = 0;
static float dragAccum = 0.0f;
static Uint32 g_last_activity = 0;   // ultima interacao (p/ render preguicoso/bateria)

typedef struct {
    int active;
    SDL_FingerID id;
    int x, y;
    int startX, startY;
} TouchSlot;

static TouchSlot readerTouches[2];
static int readerSwipeMoved = 0;
static int readerPinching = 0;
static int readerPinchLive = 0;
static float readerPinchBaseDist = 0.0f;
static float readerPinchBaseZoom = 1.0f;

static void enter_reader(int idx);
static void enter_reader_raw(int raw);
static void open_chapter_shortcut(void);
static void chap_refresh_reading(void);
static int tick_chapter_scan(void);
static void chap_download_status_changed(void);
static void wait_download_cancel(void);
static int apps_prompt(const char *title, const char *line1, const char *line2, const char *confirmLabel);
static void load_catalog(void);
static void clamp_catalog_scroll_to_selection(void);
static void catalog_cache_clear_all(void);
static void load_favorites(void);
static void load_offline_manager(void);
static void load_continue(void);
static void load_local_browser(const char *path);
static void load_local_picker(const char *path);
static const char *local_start_path(void);
static int local_root_has_visible_content(const char *path);
static void switch_area_to(int nextArea);
static void draw_area_hint_line(void);
static int message_screen(const char *l1, const char *l2);
static void reader_reset_view(void);
static void reader_start_next_prompt(void);
static int webtoon_at_page_end(void);
static void reader_mark_visible(void);
static float webtoon_current_limit(void);
static void reader_show_overlay(void);
static void reader_clamp_pan(void);
static void reader_open_next_chapter_now(void);
static int reader_has_next_chapter(void);
static int doc_open_file(const char *path);
static void doc_close(void);
static void doc_free_page_texture(void);
static void doc_load_saved_scale(void);
static int doc_render_current_page(void);
static void doc_on_orientation_changed(void);
static void reader_leave(void);
static void offline_download_current_chapter(void);

static const SDL_Color COL_TEXT = { 220, 220, 228, 255 };
static const SDL_Color COL_SEL  = { 255, 255, 255, 255 };
static const SDL_Color COL_HEAD = { 250, 215, 120, 255 };
static const SDL_Color COL_DIM  = { 150, 150, 162, 255 };
static const SDL_Color COL_SOFT = { 178, 196, 222, 255 };

typedef struct { int x, y, w, h; const char *label; } Btn;

// ---------------- dimensoes logicas ----------------
static int LW(void) { return g_portrait ? 720 : 1280; }
static int LH(void) { return g_portrait ? 1280 : 720; }
static int visible_rows(void) {
    int v = (LH() - LIST_Y - FOOTER_H - 12) / ROW_H;
    return v < 1 ? 1 : v;
}
static int catalog_list_bottom(void) { return LH() - FOOTER_H - CAT_STATUS_H; }
static int catalog_visible_rows(void) {
    int v = (catalog_list_bottom() - LIST_Y) / ROW_H;
    return v < 1 ? 1 : v;
}
// Forward declarations p/ as abas Volumes/Capitulos (definidas em render_chapters).
static int chap_tab_extra_space(void);
// Y inicial da lista de capitulos (desce qd ha abas Volumes/Capitulos).
static int chap_list_y(void) { return LIST_Y + chap_tab_extra_space(); }
static int chap_visible_rows(void) {
    int v = (LH() - chap_list_y() - FOOTER_H - 12) / ROW_H;
    return v < 1 ? 1 : v;
}
// ---- grade de capas (tela de series) ----
static int grid_cols(void) { return g_portrait ? 3 : 5; }
static int grid_gap(void) { return 14; }
static int grid_card_w(void) { int cols = grid_cols(); return (LW() - grid_gap() * (cols + 1)) / cols; }
static int grid_cover_h(void) { return (int)(grid_card_w() * 1.45f); }
static int grid_cell_h(void) { return grid_cover_h() + 42; }
static int catalog_view_top(void) { return LIST_Y + (catViewMode ? 0 : 4); }
static CatalogView catalog_view(void) {
    return (CatalogView){catCount, catViewMode ? 1 : grid_cols(),
        catViewMode ? ROW_H : grid_cell_h(), catalog_list_bottom() - catalog_view_top()};
}

// ---------------- JSON ----------------
static int json_int(cJSON *o, const char *k, int fb) {
    cJSON *it = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(it) ? it->valueint : fb;
}
static unsigned long long json_ull(cJSON *o, const char *k, unsigned long long fb) {
    cJSON *it = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(it) && it->valuedouble > 0.0 ? (unsigned long long)it->valuedouble : fb;
}
static const char *json_str(cJSON *o, const char *k, const char *fb) {
    cJSON *it = cJSON_GetObjectItemCaseSensitive(o, k);
    return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : fb;
}

// Numero de exibicao do capitulo: prefere displayNumber (parseado do titulo no
// backend, igual ao site — "chapter 1" => "1") e cai pro number cru do Komga
// so se ausente/vazio. Evita o "#9" na frente de "chapter 1".
static const char *chap_num(cJSON *c) {
    const char *d = json_str(c, "displayNumber", "");
    if (d && d[0]) return d;
    return json_str(c, "number", "?");
}
static cJSON *cat_series_at(int i) { return i >= 0 && i < catCount ? catalogItems[i] : NULL; }
static cJSON *chap_at_raw(int i) { return g_ser && i >= 0 && i < chapCount ? chapterItems[i] : NULL; }
// Heuristica do site (isVolumeBook em app.js):
//   /\bvol(?:ume)?s?\.?\s*\d/i
// Detecta "vol", "volume", "vols", "vol." seguido (com possivel espaco) de digito.
static int chap_title_is_volume(const char *title) {
    if (!title || !title[0]) return 0;
    for (const char *p = title; *p; p++) {
        // word boundary: comeco da string ou char nao-alfanumerico anterior
        if (p != title) {
            char b = p[-1];
            if ((b >= '0' && b <= '9') || (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || b == '_') continue;
        }
        if (!strncasecmp(p, "vol", 3)) {
            const char *q = p + 3;
            if (!strncasecmp(q, "ume", 3)) q += 3;
            if (q[0] == 's' || q[0] == 'S') q++;
            if (q[0] == '.') q++;
            while (*q == ' ' || *q == '\t') q++;
            if (*q >= '0' && *q <= '9') return 1;
        }
    }
    return 0;
}
static int chap_is_volume(cJSON *c) {
    if (!c) return 0;
    cJSON *v = cJSON_GetObjectItemCaseSensitive(c, "isVolume");
    if (cJSON_IsBool(v)) return cJSON_IsTrue(v);
    return chap_title_is_volume(json_str(c, "title", ""));
}

// Reconstroi chapVisMap (espaco visivel -> indice raw) a partir de chapTab e
// chapReversed. Chamado em enter_series, ao alternar ordem, ao alternar aba e
// ao recarregar a serie.
static void chap_rebuild_visible_from(int focused) {
    chapVisCount = 0;
    int newFocus = -1;
    for (int i = 0; i < chapCount; i++) {
        int raw = chapReversed ? (chapCount - 1 - i) : i;
        if (chapTab == 1 && chapterVolume[raw]) continue;
        if (chapTab == 2 && !chapterVolume[raw]) continue;
        if (!reading_matches(chapterReading[raw], chapterFilter)) continue;
        if (raw == focused) newFocus = chapVisCount;
        chapVisMap[chapVisCount++] = raw;
    }
    if (newFocus >= 0) chapSel = newFocus;
    else if (chapSel >= chapVisCount) chapSel = chapVisCount > 0 ? chapVisCount - 1 : 0;
    if (chapSel < 0) chapSel = 0;
    int max = chapVisCount - chap_visible_rows();
    if (chapScroll > max) chapScroll = max;
    if (chapScroll < 0) chapScroll = 0;
    if (chapSel < chapScroll) chapScroll = chapSel;
    if (chapSel >= chapScroll + chap_visible_rows()) chapScroll = chapSel - chap_visible_rows() + 1;
}

static void chap_rebuild_visible(void) {
    int focused = chapSel >= 0 && chapSel < chapVisCount ? chapVisMap[chapSel] : -1;
    chap_rebuild_visible_from(focused);
}

static void refresh_chapter_scroll(void) {
    int max = chapVisCount - chap_visible_rows();
    if (max < 0) max = 0;
    if (chapScroll > max) chapScroll = max;
    if (chapSel < chapScroll) chapScroll = chapSel;
    if (chapSel >= chapScroll + chap_visible_rows()) chapScroll = chapSel - chap_visible_rows() + 1;
}

// Indice visivel -> objeto cJSON, respeitando filtro de aba + ordem.
static cJSON *chap_at(int i) {
    if (i < 0 || i >= chapVisCount) return NULL;
    return chap_at_raw(chapVisMap[i]);
}

// ---------------- canvas / frame / rotacao ----------------
static void ensure_canvas(void) {
    SDL_SetRenderTarget(gRen, NULL);
    if (gCanvas) { SDL_DestroyTexture(gCanvas); gCanvas = NULL; }
    gCanvas = SDL_CreateTexture(gRen, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, LW(), LH());
    SDL_SetTextureBlendMode(gCanvas, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(gCanvas, SDL_ScaleModeLinear);
}
static void begin_frame(void) { SDL_SetRenderTarget(gRen, gCanvas); }
static void end_frame(void) {
    SDL_SetRenderTarget(gRen, NULL);
    SDL_SetRenderDrawColor(gRen, 0, 0, 0, 255);
    SDL_RenderClear(gRen);
    if (g_portrait) {
        SDL_Rect dst = { (WIN_W - 720) / 2, (WIN_H - 1280) / 2, 720, 1280 };
        SDL_RenderCopyEx(gRen, gCanvas, NULL, &dst, ROT_ANGLE, NULL, SDL_FLIP_NONE);
    } else {
        SDL_RenderCopy(gRen, gCanvas, NULL, NULL);
    }
    SDL_RenderPresent(gRen);
}
static void present_color(Uint8 r, Uint8 g, Uint8 b) {
    SDL_SetRenderTarget(gRen, NULL);
    SDL_SetRenderDrawColor(gRen, r, g, b, 255);
    SDL_RenderClear(gRen);
    SDL_RenderPresent(gRen);
}
static void toggle_orientation(void) {
    g_portrait = !g_portrait;
    store_save_orientation(g_portrait);   // lembra a escolha entre sessoes
    ensure_canvas();
    doc_on_orientation_changed();
    clamp_catalog_scroll_to_selection();
    if (screen == SC_CHAPTERS) refresh_chapter_scroll();
}

// converte toque (normalizado) -> coordenadas logicas do canvas
static void screen_to_logical(float nx, float ny, int *lx, int *ly) {
    int px = (int)(nx * WIN_W), py = (int)(ny * WIN_H);
    if (!g_portrait) { *lx = px; *ly = py; return; }
    if (ROT_ANGLE == 90.0) { *lx = py;         *ly = 1280 - px; }
    else                   { *lx = 720 - py;   *ly = px;        }
}

static void render_copy_clipped(SDL_Texture *tex, const SDL_Rect *dst, int maxW) {
    if (!tex || !dst || maxW <= 0) return;
    if (dst->w > maxW) {
        SDL_Rect src = {0, 0, maxW, dst->h};
        SDL_Rect fitted = {dst->x, dst->y, maxW, dst->h};
        SDL_RenderCopy(gRen, tex, &src, &fitted);
    } else {
        SDL_RenderCopy(gRen, tex, NULL, dst);
    }
}

static int text_draw_fit(SDL_Renderer *ren, const char *utf8, int x, int y,
                         int maxW, SDL_Color color, int big) {
    int w = 0, h = 0;
    if (maxW <= 0) return 0;
    SDL_Texture *t = text_cached(ren, utf8, color, big, &w, &h);
    if (!t) return 0;
    if (w <= maxW) {
        SDL_Rect dst = { x, y, w, h };
        SDL_RenderCopy(gRen, t, NULL, &dst);
        return w;
    }
    // Nao cabe: corta reservando espaco e desenha "..." no fim.
    int ew = 0, eh = 0;
    SDL_Texture *ell = text_cached(ren, "...", color, big, &ew, &eh);
    int clipW = maxW - ew;
    if (!ell || clipW < 10) {                 // estreito demais: so clipa
        SDL_Rect dst = { x, y, w, h };
        render_copy_clipped(t, &dst, maxW);
        return maxW;
    }
    SDL_Rect dst = { x, y, w, h };
    render_copy_clipped(t, &dst, clipW);
    SDL_Rect edst = { x + clipW, y, ew, eh };
    SDL_RenderCopy(gRen, ell, NULL, &edst);
    return maxW;
}

static void catalog_draw_title(const char *title, int x, int y, int width, SDL_Color color) {
    char line[160];
    size_t n = strnlen(title, sizeof(line) - 4);
    if (!title[n]) {
        text_draw_fit(gRen, title, x, y, width, color, 0);
        return;
    }
    while (n && ((unsigned char)title[n] & 0xc0) == 0x80) n--;
    memcpy(line, title, n);
    memcpy(line + n, "...", 4);
    text_draw_fit(gRen, line, x, y, width, color, 0);
}

// ---------------- desenho de botoes ----------------
static void btn_draw(Btn b) {
    SDL_SetRenderDrawColor(gRen, 12, 16, 26, 160);
    SDL_Rect sh = { b.x + 2, b.y + 3, b.w, b.h };
    SDL_RenderFillRect(gRen, &sh);
    SDL_SetRenderDrawColor(gRen, 40, 62, 96, 255);
    SDL_Rect r = { b.x, b.y, b.w, b.h };
    SDL_RenderFillRect(gRen, &r);
    SDL_SetRenderDrawColor(gRen, 84, 116, 160, 255);
    SDL_RenderDrawRect(gRen, &r);
    int tw = 0, th = 0;
    SDL_Texture *t = text_cached(gRen, b.label, COL_SEL, 0, &tw, &th);
    if (t) {
        int maxW = b.w - 14;
        int dx = tw <= maxW ? b.x + (b.w - tw) / 2 : b.x + 7;
        SDL_Rect d = { dx, b.y + (b.h - th) / 2, tw, th };
        render_copy_clipped(t, &d, maxW);
    }
}
static int btn_hit(Btn b, int lx, int ly) {
    return lx >= b.x && lx < b.x + b.w && ly >= b.y && ly < b.y + b.h;
}
static Btn btn_back(void)   { Btn b = { 6, 8, 150, TB - 14, "< Voltar" }; return b; }
static Btn btn_exit(void)   { Btn b = { 6, 8, 110, TB - 14, "Sair" };     return b; }
static Btn btn_rotate(void) { Btn b = { LW() - 130, 8, 124, TB - 14, "Girar" }; return b; }
static const char *doc_text_button_label(void) {
    if (g_doc_text_scale <= 0) return "Texto P";
    if (g_doc_text_scale == 1) return "Texto M";
    if (g_doc_text_scale == 2) return "Texto G";
    return "Texto XG";
}
static Btn btn_doc_text(void) { Btn b = { LW() - 276, 8, 136, TB - 14, doc_text_button_label() }; return b; }
static Btn btn_doc_night(void) { Btn b = { LW() - 416, 8, 130, TB - 14, g_doc_night_mode ? "Claro" : "Noite" }; return b; }
static const char *fit_button_label(void) {
    if (g_fit_mode == FIT_CONTAIN) return "Aj: Conter";
    if (g_fit_mode == FIT_WIDTH)   return "Aj: Largura";
    return "Aj: Auto";
}
static Btn btn_fit(void) { Btn b = { LW() - 276, 8, 136, TB - 14, fit_button_label() }; return b; }
static Btn btn_continue(void) { Btn b = { 124, 8, 150, TB - 14, "Continuar" }; return b; }
static Btn btn_favorites(void) { Btn b = { 282, 8, 140, TB - 14, "Favoritos" }; return b; }
static Btn btn_catalog_home(void) { Btn b = { 282, 8, 140, TB - 14, "Biblioteca" }; return b; }
static Btn btn_settings(void) { Btn b = { 430, 8, 120, TB - 14, "Conta" }; return b; }
static Btn btn_library(void)  { Btn b = { 6, 8, 160, TB - 14, "Biblioteca" }; return b; }
static Btn btn_areas_top(void) { Btn b = { LW() - 276, 8, 136, TB - 14, "Areas" }; return b; }
static Btn btn_area(void)   { Btn b = { LW()/2 - 170, LH() - 50, 110, 40, "Area" };  return b; }
static Btn btn_search(void) { Btn b = { LW()/2 - 50, LH() - 50, 120, 40, "Buscar" }; return b; }
static Btn btn_view_mode(void) { Btn b = { LW()/2 + 80, LH() - 50, 120, 40, catViewMode ? "Capas" : "Lista" }; return b; }
static Btn btn_clear_search(void) { Btn b = { LW()/2 + 80, LH() - 50, 120, 40, "Limpar" }; return b; }
static Btn btn_refresh_list(void) {
    Btn b = { (LW() - 240) / 2, LIST_Y + 180, 240, 48, "Tentar novamente" };
    return b;
}
static Btn btn_refresh_catalog(void) {
    if (!catCount) return btn_refresh_list();
    Btn b = { LW() - 240, LH() - FOOTER_H - 43, 218, 40, "Tentar novamente" };
    return b;
}
static Btn btn_use_folder(void) { Btn b = { 12, LH() - 50, 210, 40, "Usar esta pasta" }; return b; }
static Btn btn_parent_folder(void) { Btn b = { 232, LH() - 50, 210, 40, "Voltar pasta" }; return b; }
static Btn btn_prev(void)   { Btn b = { 6, LH() - 50, 110, 40, "< Pag" };  return b; }
static Btn btn_next(void)   { Btn b = { LW() - 116, LH() - 50, 110, 40, "Pag >" }; return b; }
static Btn btn_chap_order(void) { Btn b = { LW() - 312, 8, 170, TB - 14, chapReversed ? "Mais antigos" : "Mais novos" }; return b; }
static const char *favorite_button_label(void) {
    if (curSeriesFavorite == 1) return "Favorito";
    return "Favoritar";
}
static Btn btn_favorite_series(void) {
    Btn back = btn_back();
    Btn order = btn_chap_order();
    int x = back.x + back.w + 12;
    int w = order.x - x - 12;
    if (w > 150) w = 150;
    if (w < 112) w = 112;
    Btn b = { x, 8, w, TB - 14, favorite_button_label() };
    return b;
}
static Btn btn_download_all(void) {
    int st = store_get_series_offline(curSeriesId);
    const char *lbl = st == 2 ? "Baixada (rebaixar)" : (st == 1 ? "Completar download" : "Baixar tudo (offline)");
    Btn b = { 12, LH() - 50, 304, 40, lbl };
    return b;
}
static Btn btn_next_open(void) { Btn b = { LW()/2 - 210, LH()/2 + 44, 190, 46, "Abrir agora" }; return b; }
static Btn btn_next_cancel(void) { Btn b = { LW()/2 + 20, LH()/2 + 44, 170, 46, "Cancelar" }; return b; }
static Btn btn_page_retry(void) { Btn b = { LW()/2 - 122, LH()/2 + 18, 244, 46, "A: Tentar novamente" }; return b; }
static Btn btn_reader_nav(void) {
    Btn b = { btn_back().x + btn_back().w + 8, 8, 112, TB - 14, "Pagina" };
    return b;
}
static Btn btn_switch_account(void) { Btn b = { 22, LH() - FOOTER_H - 72, 160, 50, "Trocar conta" }; return b; }
static Btn btn_qr_login(void) { Btn b = { 190, LH() - FOOTER_H - 72, 150, 50, "QR login" }; return b; }
static Btn btn_other_apps(void) { Btn b = { 170, 8, 250, TB - 14, "Outros apps" }; return b; }
static Btn btn_pick_local(void) { Btn b = { 350, LH() - FOOTER_H - 72, 170, 50, "Escolher local" }; return b; }
static Btn btn_default_local(void) { Btn b = { 530, LH() - FOOTER_H - 72, 180, 50, "Usar padrao" }; return b; }
static Btn btn_offline(void) { Btn b = { LW() - 432, 8, 146, TB - 14, "Offline" }; return b; }
static Btn btn_downloads(void) { Btn b = { LW() - 286, 8, 146, TB - 14, "Baixados" }; return b; }
static Btn btn_local_top(void) { Btn b = { LW() - 440, 8, 146, TB - 14, "Local" }; return b; }
static Btn btn_delete_offline(void) { Btn b = { LW() - 286, 8, 146, TB - 14, "Apagar" }; return b; }
static Btn btn_hide_continue(int y) { Btn b = { LW() - 170, y + 14, 136, 46, "Remover" }; return b; }
static Btn btn_delete_all(void) { Btn b = { 12, LH() - 50, 150, 40, "Apagar tudo" }; return b; }
static Btn btn_download_progress(void) {
    const char *label = downloadJob.thread ? "Pausar" : downloadPaused.chapters ? "Retomar" : "Iniciar proximo";
    return (Btn){ 18, LH() - FOOTER_H - 43, 180, 39, label };
}
static Btn btn_clear_download_queue(void) { return (Btn){ LW()-155, LH()-FOOTER_H-43, 137, 39, "Limpar fila" }; }
static int offline_visible_rows(void) { return catalog_visible_rows(); }

static int is_catalog_screen(void) {
    return screen == SC_SERIES || screen == SC_FAVORITES;
}

static int area_is_online(int area) {
    return area == AREA_MANGA || area == AREA_COMICS || area == AREA_BOOKS;
}

static const char *current_area_label(void) {
    if (areaIdx < 0 || areaIdx >= AREA_COUNT) return "Mangas";
    return AREA_LABELS[areaIdx];
}

static const char *area_storage_key(int area) {
    switch (area) {
        case AREA_MANGA: return "manga";
        case AREA_COMICS: return "comics";
        case AREA_BOOKS: return "books";
        case AREA_DOWNLOADED: return "downloaded";
        case AREA_LOCAL: return "local";
        default: return "manga";
    }
}

static int area_from_storage_key(const char *key) {
    if (!key || !key[0]) return AREA_MANGA;
    if (!strcasecmp(key, "comics") || !strcasecmp(key, "hq")) return AREA_COMICS;
    if (!strcasecmp(key, "books") || !strcasecmp(key, "livros")) return AREA_BOOKS;
    if (!strcasecmp(key, "downloaded") || !strcasecmp(key, "baixados")) return AREA_DOWNLOADED;
    if (!strcasecmp(key, "local")) return AREA_LOCAL;
    return AREA_MANGA;
}

static unsigned area_hidden_mask(void) {
    unsigned mask = 0;
    for (int i = 0; i < AREA_COUNT; i++) {
        if (g_area_hidden[i]) mask |= (1u << i);
    }
    return mask;
}

static int area_visible_pref_count(void) {
    int n = 0;
    for (int i = 0; i < AREA_COUNT; i++) if (!g_area_hidden[i]) n++;
    return n;
}

static void area_apply_hidden_mask(unsigned mask) {
    unsigned all = (1u << AREA_COUNT) - 1u;
    mask &= all;
    if (mask == all) mask = 0; // arquivo corrompido ou tudo oculto: restaura seguranca
    for (int i = 0; i < AREA_COUNT; i++) g_area_hidden[i] = (mask & (1u << i)) ? 1 : 0;
}

static void load_area_visibility(void) {
    unsigned mask = 0;
    if (store_load_area_hidden_mask(&mask)) area_apply_hidden_mask(mask);
    else area_apply_hidden_mask(0);
}

static void save_area_visibility(void) {
    store_save_area_hidden_mask(area_hidden_mask());
}

static int area_user_visible(int area) {
    return area >= 0 && area < AREA_COUNT && !g_area_hidden[area];
}

static int area_available_for_cycle(int area) {
    if (!area_user_visible(area)) return 0;
    if (area == AREA_LOCAL && !local_root_has_visible_content(g_local_root)) {
        return area_visible_pref_count() <= 1; // se so Local sobrou, mostra a tela vazia/configuravel
    }
    return 1;
}

static int first_visible_area(int preferred) {
    if (area_available_for_cycle(preferred)) return preferred;
    for (int i = 0; i < AREA_COUNT; i++) {
        int a = (preferred + i + AREA_COUNT) % AREA_COUNT;
        if (area_available_for_cycle(a)) return a;
    }
    area_apply_hidden_mask(0);
    save_area_visibility();
    return AREA_MANGA;
}

static int toggle_area_hidden(int area) {
    if (area < 0 || area >= AREA_COUNT) return 0;
    if (!g_area_hidden[area] && area_visible_pref_count() <= 1) {
        message_screen("Mantenha ao menos uma area visivel.", "Assim o Meruem sempre tem uma tela inicial para abrir.");
        return 0;
    }
    g_area_hidden[area] = !g_area_hidden[area];
    save_area_visibility();
    if (!area_user_visible(areaIdx)) {
        areaIdx = first_visible_area(areaIdx);
        store_save_last_area(area_storage_key(areaIdx));
    }
    return 1;
}

static void save_current_area(void) {
    store_save_last_area(area_storage_key(areaIdx));
}

static int json_array_has_string(cJSON *arr, const char *needle) {
    int n;
    if (!cJSON_IsArray(arr) || !needle) return 0;
    n = cJSON_GetArraySize(arr);
    for (int i = 0; i < n; i++) {
        cJSON *it = cJSON_GetArrayItem(arr, i);
        if (cJSON_IsString(it) && it->valuestring && !strcasecmp(it->valuestring, needle)) return 1;
    }
    return 0;
}

static void apply_login_user_area_access(cJSON *user) {
    cJSON *allowed = cJSON_GetObjectItemCaseSensitive(user, "allowedAreas");
    if (!cJSON_IsArray(allowed)) return; // null/ausente = navegacao liberada pelo servidor.

    g_area_hidden[AREA_MANGA] = !json_array_has_string(allowed, "manga");
    g_area_hidden[AREA_COMICS] = !json_array_has_string(allowed, "comics");
    g_area_hidden[AREA_BOOKS] = !json_array_has_string(allowed, "books");
    if (area_visible_pref_count() <= 0) g_area_hidden[AREA_LOCAL] = 0;
    save_area_visibility();
    if (!area_user_visible(areaIdx)) {
        areaIdx = first_visible_area(areaIdx);
        save_current_area();
    }
}

static int catalog_discovery_page(int totalPages) {
    // Page 0 is the fallback; the tail can have just one result.
    return totalPages > 2 ? 1 + rand() % (totalPages - 2) : 0;
}

static const char *catalog_search_guide(void) {
    if (areaIdx == AREA_BOOKS) return "Buscar livro/obra (vazio = limpar)";
    if (areaIdx == AREA_COMICS) return "Buscar HQ (vazio = limpar)";
    return "Buscar manga (vazio = limpar)";
}

static void clear_catalog_search(void) {
    if (!g_search[0]) return;
    g_search[0] = '\0';
    catPage = 0;
    catSel = 0;
    catScroll = 0;
    catalogRandomizeNext = 1;
    if (catalogFavorites) load_favorites();
    else load_catalog();
}

static int is_local_id(const char *id) {
    return id && strncmp(id, "local:", 6) == 0;
}

static int is_local_base(const char *pb) {
    return pb && strncmp(pb, "local:", 6) == 0;
}

static int is_cbz_base(const char *pb) {
    return pb && strncmp(pb, "cbz:", 4) == 0;
}

static int is_doc_base(const char *pb) {
    return pb && strncmp(pb, "doc:", 4) == 0;
}

static void return_to_library(void) {
    catalogFavorites = 0;
    catPage = 0;
    catSel = 0;
    catScroll = 0;
    catalogRandomizeNext = 1;
    load_catalog();
    screen = SC_SERIES;
}

static void draw_background(void) {
    SDL_SetRenderDrawColor(gRen, 13, 16, 26, 255);
    SDL_RenderClear(gRen);
    SDL_SetRenderDrawColor(gRen, 20, 28, 43, 255);
    SDL_Rect top = { 0, 0, LW(), LH() / 3 };
    SDL_RenderFillRect(gRen, &top);
    SDL_SetRenderDrawColor(gRen, 18, 22, 34, 255);
    SDL_Rect mid = { 0, LH() / 3, LW(), LH() / 3 };
    SDL_RenderFillRect(gRen, &mid);
    SDL_SetRenderDrawColor(gRen, 11, 13, 20, 255);
    SDL_Rect bot = { 0, (LH() * 2) / 3, LW(), LH() / 3 + 2 };
    SDL_RenderFillRect(gRen, &bot);
    SDL_SetRenderDrawColor(gRen, 238, 187, 92, 34);
    SDL_Rect glow = { 0, 0, LW(), 5 };
    SDL_RenderFillRect(gRen, &glow);
}

static void draw_footer(const char *hint) {
    SDL_SetRenderDrawColor(gRen, 10, 12, 19, 232);
    SDL_Rect r = { 0, LH() - FOOTER_H, LW(), FOOTER_H };
    SDL_RenderFillRect(gRen, &r);
    SDL_SetRenderDrawColor(gRen, 52, 67, 92, 255);
    SDL_RenderDrawLine(gRen, 0, r.y, LW(), r.y);
    if (hint) text_draw_fit(gRen, hint, 18, LH() - 41, LW() - 36, COL_DIM, 0);
}

static void draw_empty_state(const char *title, const char *subtitle) {
    SDL_SetRenderDrawColor(gRen, 25, 32, 48, 220);
    SDL_Rect box = { 18, LIST_Y + 16, LW() - 36, 150 };
    SDL_RenderFillRect(gRen, &box);
    SDL_SetRenderDrawColor(gRen, 68, 84, 112, 255);
    SDL_RenderDrawRect(gRen, &box);
    if (title) text_draw_fit(gRen, title, box.x + 24, box.y + 32, box.w - 48, COL_SEL, 1);
    if (subtitle) text_draw_fit(gRen, subtitle, box.x + 24, box.y + 88, box.w - 48, COL_DIM, 0);
}

static void draw_row_shell(int y, int selected) {
    SDL_SetRenderDrawColor(gRen, selected ? 47 : 24, selected ? 74 : 31, selected ? 116 : 47, 242);
    SDL_Rect row = { 12, y, LW() - 24, ROW_H - 6 };
    SDL_RenderFillRect(gRen, &row);
    SDL_SetRenderDrawColor(gRen, selected ? 248 : 52, selected ? 199 : 64, selected ? 91 : 84, 255);
    SDL_RenderDrawRect(gRen, &row);
    if (selected) {
        SDL_SetRenderDrawColor(gRen, 250, 215, 120, 255);
        SDL_Rect accent = { row.x, row.y, 5, row.h };
        SDL_RenderFillRect(gRen, &accent);
    }
}

static void draw_cover_placeholder(int x, int y, int w, int h, const char *title) {
    SDL_SetRenderDrawColor(gRen, 31, 38, 54, 255);
    SDL_Rect r = { x, y, w, h };
    SDL_RenderFillRect(gRen, &r);
    SDL_SetRenderDrawColor(gRen, 79, 96, 125, 255);
    SDL_RenderDrawRect(gRen, &r);
    SDL_SetRenderDrawColor(gRen, 250, 215, 120, 160);
    SDL_Rect mark = { x + w / 2 - 9, y + h / 2 - 13, 18, 26 };
    SDL_RenderDrawRect(gRen, &mark);
    if (title && title[0]) {
        char letter[2] = { title[0], 0 };
        text_draw(gRen, letter, x + 8, y + h - 28, COL_DIM, 0);
    }
}

// Selo de "baixado" no canto da capa/linha. state: 1 = parcial, 2 = inteira.
static void draw_offline_badge(int x, int y, int state) {
    if (state <= 0) return;
    SDL_SetRenderDrawColor(gRen, 8, 10, 16, 235);
    SDL_Rect sh = { x - 2, y - 2, 54, 24 };
    SDL_RenderFillRect(gRen, &sh);
    if (state >= 2) SDL_SetRenderDrawColor(gRen, 70, 190, 110, 255);
    else            SDL_SetRenderDrawColor(gRen, 232, 180, 70, 255);
    SDL_Rect bg = { x, y, 50, 20 };
    SDL_RenderFillRect(gRen, &bg);
    SDL_Color dark = { 8, 10, 16, 255 };
    text_draw(gRen, state >= 2 ? "OFF" : "1/2", x + 6, y + 1, dark, 0);
}

static void draw_cover_texture(SDL_Texture *tex, int x, int y, int w, int h) {
    int tw = 0, th = 0;
    SDL_QueryTexture(tex, NULL, NULL, &tw, &th);
    if (tw <= 0 || th <= 0) return;
    float scale = (float)w / tw;
    float sh = (float)h / th;
    if (sh > scale) scale = sh;
    int sw = (int)(w / scale);
    int sheight = (int)(h / scale);
    if (sw > tw) sw = tw;
    if (sheight > th) sheight = th;
    SDL_Rect src = { (tw - sw) / 2, (th - sheight) / 2, sw, sheight };
    SDL_Rect dst = { x, y, w, h };
    SDL_RenderCopy(gRen, tex, &src, &dst);
    SDL_SetRenderDrawColor(gRen, 250, 215, 120, 90);
    SDL_RenderDrawRect(gRen, &dst);
}

static void draw_scrollbar_at(int scroll, int count, int vis, int unitH, int y) {
    if (count <= vis) return;
    int trackH = vis * unitH - 8;
    int trackY = y + 2;
    int trackX = LW() - 10;
    int thumbH = (trackH * vis) / count;
    int maxScroll = count - vis;
    int thumbY;
    if (thumbH < 24) thumbH = 24;
    thumbY = trackY + ((trackH - thumbH) * scroll) / (maxScroll > 0 ? maxScroll : 1);
    SDL_SetRenderDrawColor(gRen, 66, 74, 92, 130);
    SDL_Rect track = { trackX, trackY, 4, trackH };
    SDL_RenderFillRect(gRen, &track);
    SDL_SetRenderDrawColor(gRen, 250, 215, 120, 220);
    SDL_Rect thumb = { trackX - 1, thumbY, 6, thumbH };
    SDL_RenderFillRect(gRen, &thumb);
}

static void draw_scrollbar(int scroll, int count, int vis) {
    draw_scrollbar_at(scroll, count, vis, ROW_H, LIST_Y);
}

static void draw_more_hint(int scroll, int count, int vis) {
    if (count <= vis) return;
    const char *hint = scroll <= 0 ? "Mais abaixo v" : (scroll + vis >= count ? "^ Mais acima" : "^ Mais  v");
    int tw = 0, th = 0;
    SDL_Texture *t = text_make(gRen, hint, COL_HEAD, 0, &tw, &th);
    if (!t) return;
    int x = LW() - tw - 24;
    int y = LH() - FOOTER_H - th - 8;
    SDL_SetRenderDrawColor(gRen, 10, 12, 19, 205);
    SDL_Rect bg = { x - 10, y - 6, tw + 20, th + 12 };
    SDL_RenderFillRect(gRen, &bg);
    SDL_SetRenderDrawColor(gRen, 250, 215, 120, 130);
    SDL_RenderDrawRect(gRen, &bg);
    SDL_Rect d = { x, y, tw, th };
    SDL_RenderCopy(gRen, t, NULL, &d);
    SDL_DestroyTexture(t);
}

static void draw_selected_card_focus(int x, int y, int w, int h) {
    SDL_SetRenderDrawColor(gRen, 250, 215, 120, 42);
    SDL_Rect glow = { x - 8, y - 8, w + 16, h + 54 };
    SDL_RenderFillRect(gRen, &glow);
    SDL_SetRenderDrawColor(gRen, 250, 215, 120, 255);
    for (int i = 0; i < 4; i++) {
        SDL_Rect b = { x - 4 - i, y - 4 - i, w + 8 + i * 2, h + 8 + i * 2 };
        SDL_RenderDrawRect(gRen, &b);
    }
    SDL_SetRenderDrawColor(gRen, 10, 12, 19, 224);
    SDL_Rect chip = { x + 10, y + h - 36, 92, 28 };
    SDL_RenderFillRect(gRen, &chip);
    SDL_SetRenderDrawColor(gRen, 250, 215, 120, 190);
    SDL_RenderDrawRect(gRen, &chip);
    text_draw(gRen, "A Abrir", chip.x + 12, chip.y + 5, COL_HEAD, 0);
}

// ---------------- rede ----------------
static char *login_request(const char *user, const char *pass) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "username", user);
    cJSON_AddStringToObject(o, "password", pass);
    char *body = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!body) return NULL;
    struct membuf resp = {0};
    char url[512];
    snprintf(url, sizeof(url), "%s/auth/login", g_server);
    long code = net_request_timeout(url, "POST", body, NULL, &resp, NULL, 8L, 20L);
    free(body);
    char *token = NULL;
    if (code == 200 && resp.data) {
        cJSON *root = cJSON_Parse(resp.data);
        if (root) {
            cJSON *t = cJSON_GetObjectItemCaseSensitive(root, "token");
            if (cJSON_IsString(t) && t->valuestring) token = strdup(t->valuestring);
            cJSON_Delete(root);
        }
    }
    membuf_free(&resp);
    return token;
}
// Retorna 1 = ok, 0 = token recusado, -1 = servidor/rede indisponivel.
static int token_status(const char *token) {
    struct membuf r = {0};
    char url[512];
    snprintf(url, sizeof(url), "%s/switch/ping", g_server);
    long c = net_request_timeout(url, "GET", NULL, token, &r, NULL, 4L, 8L);
    membuf_free(&r);
    if (c == 200) return 1;
    if (c <= 0 || c >= 500) return -1;
    return 0;
}

static int response_looks_like_html(const char *s) {
    if (!s) return 0;
    while (*s && isspace((unsigned char)*s)) s++;
    return !strncasecmp(s, "<!doctype", 9) || !strncasecmp(s, "<html", 5);
}

typedef struct {
    char id[64];
    char secret[128];
    char code[24];
    char loginUrl[512];
    char status[160];
    char rows[QR_MAX_ROWS][QR_MAX_COLS + 1];
    int rowCount;
    int colCount;
    int pollMs;
    int expiresIn;
    Uint32 createdAt;
    Uint32 lastPoll;
} QrLoginState;

static int qr_login_start(QrLoginState *st) {
    if (!st) return 0;
    memset(st, 0, sizeof(*st));
    snprintf(st->status, sizeof(st->status), "Gerando QR...");
    st->pollMs = 2000;
    st->createdAt = SDL_GetTicks();

    char url[512];
    snprintf(url, sizeof(url), "%s/switch/auth/qr/start", g_server);
    struct membuf r = {0};
    long code = net_request_timeout(url, "POST", "{}", NULL, &r, NULL, 6L, 14L);
    if (code != 200 || !r.data) {
        snprintf(st->status, sizeof(st->status), "Servidor nao respondeu ao QR.");
        membuf_free(&r);
        return 0;
    }

    if (response_looks_like_html(r.data)) {
        snprintf(st->status, sizeof(st->status), "Proxy sem QR. Atualize o servidor Meruem.");
        membuf_free(&r);
        return 0;
    }

    cJSON *root = cJSON_Parse(r.data);
    membuf_free(&r);
    if (!root) {
        snprintf(st->status, sizeof(st->status), "Resposta QR invalida no servidor.");
        return 0;
    }

    snprintf(st->id, sizeof(st->id), "%s", json_str(root, "id", ""));
    snprintf(st->secret, sizeof(st->secret), "%s", json_str(root, "secret", ""));
    snprintf(st->code, sizeof(st->code), "%s", json_str(root, "code", ""));
    snprintf(st->loginUrl, sizeof(st->loginUrl), "%s", json_str(root, "loginUrl", ""));
    st->expiresIn = json_int(root, "expiresInSeconds", 300);
    st->pollMs = json_int(root, "pollSeconds", 2) * 1000;
    if (st->pollMs < 1000) st->pollMs = 2000;

    cJSON *qr = cJSON_GetObjectItemCaseSensitive(root, "qr");
    cJSON *rows = cJSON_GetObjectItemCaseSensitive(qr, "rows");
    if (cJSON_IsArray(rows)) {
        int n = cJSON_GetArraySize(rows);
        if (n > QR_MAX_ROWS) n = QR_MAX_ROWS;
        for (int i = 0; i < n; i++) {
            cJSON *row = cJSON_GetArrayItem(rows, i);
            if (!cJSON_IsString(row) || !row->valuestring) continue;
            snprintf(st->rows[st->rowCount], sizeof(st->rows[st->rowCount]), "%.*s", QR_MAX_COLS, row->valuestring);
            int cols = (int)strlen(st->rows[st->rowCount]);
            if (cols > st->colCount) st->colCount = cols;
            st->rowCount++;
        }
    }
    cJSON_Delete(root);

    if (!st->id[0] || !st->secret[0] || st->rowCount <= 0) {
        snprintf(st->status, sizeof(st->status), "Proxy sem QR. Atualize o servidor Meruem.");
        return 0;
    }
    snprintf(st->status, sizeof(st->status), "Escaneie com o celular e entre na sua conta.");
    return 1;
}

static int qr_login_poll(QrLoginState *st) {
    if (!st || !st->id[0] || !st->secret[0]) return -1;
    char idEnc[160], secEnc[280], url[900];
    net_urlencode(st->id, idEnc, sizeof(idEnc));
    net_urlencode(st->secret, secEnc, sizeof(secEnc));
    snprintf(url, sizeof(url), "%s/switch/auth/qr/status?id=%s&secret=%s", g_server, idEnc, secEnc);

    struct membuf r = {0};
    long code = net_request_timeout(url, "GET", NULL, NULL, &r, NULL, 4L, 8L);
    if (code <= 0 || !r.data) {
        snprintf(st->status, sizeof(st->status), "Aguardando servidor...");
        membuf_free(&r);
        return 0;
    }

    cJSON *root = cJSON_Parse(r.data);
    membuf_free(&r);
    if (!root) {
        snprintf(st->status, sizeof(st->status), "Resposta QR invalida.");
        return 0;
    }

    const char *status = json_str(root, "status", "pending");
    if (!strcmp(status, "approved")) {
        const char *token = json_str(root, "token", "");
        cJSON *user = cJSON_GetObjectItemCaseSensitive(root, "user");
        if (!token[0]) {
            cJSON_Delete(root);
            snprintf(st->status, sizeof(st->status), "Login aprovado sem token.");
            return -1;
        }
        if (g_token) {
            free(g_token);
            g_token = NULL;
        }
        g_token = strdup(token);
        if (!g_token) {
            cJSON_Delete(root);
            snprintf(st->status, sizeof(st->status), "Sem memoria para salvar token.");
            return -1;
        }
        store_save_token(g_token);
        if (cJSON_IsObject(user)) {
            const char *username = json_str(user, "username", "");
            const char *email = json_str(user, "email", "");
            snprintf(g_username, sizeof(g_username), "%s", username[0] ? username : email);
            if (g_username[0]) store_save_user(g_username);
            apply_login_user_area_access(user);
        }
        g_offline_mode = 0;
        profileLoaded = 0;
        profileFailed = 0;
        cJSON_Delete(root);
        return 1;
    }
    if (!strcmp(status, "expired") || code == 410) {
        cJSON_Delete(root);
        snprintf(st->status, sizeof(st->status), "Codigo expirou. Gere outro QR.");
        return -1;
    }
    if (code == 403 || !strcmp(status, "denied")) {
        cJSON_Delete(root);
        snprintf(st->status, sizeof(st->status), "Sessao QR recusada.");
        return -1;
    }

    int remaining = json_int(root, "expiresInSeconds", -1);
    if (remaining >= 0) snprintf(st->status, sizeof(st->status), "Aguardando login no celular... %ds", remaining);
    else snprintf(st->status, sizeof(st->status), "Aguardando login no celular...");
    cJSON_Delete(root);
    return 0;
}

static void draw_qr_matrix(const QrLoginState *st, int cx, int y, int maxSize) {
    if (!st || st->rowCount <= 0 || st->colCount <= 0) return;
    int dim = st->colCount > st->rowCount ? st->colCount : st->rowCount;
    int cell = maxSize / dim;
    if (cell < 2) cell = 2;
    if (cell > 9) cell = 9;
    int size = cell * dim;
    int x = cx - size / 2;

    SDL_SetRenderDrawColor(gRen, 245, 248, 252, 255);
    SDL_Rect bg = { x - cell, y - cell, size + cell * 2, size + cell * 2 };
    SDL_RenderFillRect(gRen, &bg);
    SDL_SetRenderDrawColor(gRen, 5, 7, 12, 255);
    for (int r = 0; r < st->rowCount; r++) {
        for (int c = 0; st->rows[r][c] && c < st->colCount; c++) {
            if (st->rows[r][c] != '1') continue;
            SDL_Rect m = { x + c * cell, y + r * cell, cell, cell };
            SDL_RenderFillRect(gRen, &m);
        }
    }
}

static int switch_access_load(QrLoginState *st, char plans[][160], int *planCount, char *summary, size_t summaryCap) {
    if (!st) return 0;
    memset(st, 0, sizeof(*st));
    if (planCount) *planCount = 0;
    if (summary && summaryCap) summary[0] = '\0';
    snprintf(st->status, sizeof(st->status), "Carregando cadastro e planos...");

    char url[512];
    snprintf(url, sizeof(url), "%s/switch/access/info", g_server);
    struct membuf r = {0};
    long code = net_request_timeout(url, "GET", NULL, NULL, &r, NULL, 6L, 14L);
    if (code != 200 || !r.data || response_looks_like_html(r.data)) {
        snprintf(st->loginUrl, sizeof(st->loginUrl), "%s/switch-access", g_server[0] ? g_server : DEFAULT_SERVER);
        snprintf(st->status, sizeof(st->status), "Abra este link no celular.");
        membuf_free(&r);
        return 0;
    }

    cJSON *root = cJSON_Parse(r.data);
    membuf_free(&r);
    if (!root) {
        snprintf(st->status, sizeof(st->status), "Resposta de acesso invalida.");
        return 0;
    }

    snprintf(st->loginUrl, sizeof(st->loginUrl), "%s", json_str(root, "accessUrl", ""));
    if (summary && summaryCap) snprintf(summary, summaryCap, "%s", json_str(root, "summary", ""));
    cJSON *qr = cJSON_GetObjectItemCaseSensitive(root, "qr");
    cJSON *rows = cJSON_GetObjectItemCaseSensitive(qr, "rows");
    if (cJSON_IsArray(rows)) {
        int n = cJSON_GetArraySize(rows);
        if (n > QR_MAX_ROWS) n = QR_MAX_ROWS;
        for (int i = 0; i < n; i++) {
            cJSON *row = cJSON_GetArrayItem(rows, i);
            if (!cJSON_IsString(row) || !row->valuestring) continue;
            snprintf(st->rows[st->rowCount], sizeof(st->rows[st->rowCount]), "%.*s", QR_MAX_COLS, row->valuestring);
            int cols = (int)strlen(st->rows[st->rowCount]);
            if (cols > st->colCount) st->colCount = cols;
            st->rowCount++;
        }
    }
    cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "plans");
    if (cJSON_IsArray(arr) && plans && planCount) {
        int n = cJSON_GetArraySize(arr);
        if (n > 4) n = 4;
        for (int i = 0; i < n; i++) {
            cJSON *p = cJSON_GetArrayItem(arr, i);
            const char *name = json_str(p, "name", "Plano");
            const char *price = json_str(p, "price", "");
            const char *duration = json_str(p, "duration", "");
            snprintf(plans[*planCount], 160, "%s: %s%s%s",
                     name, price[0] ? price : "valor no site",
                     duration[0] ? " / " : "", duration);
            (*planCount)++;
        }
    }
    cJSON_Delete(root);

    if (!st->loginUrl[0]) snprintf(st->loginUrl, sizeof(st->loginUrl), "%s/switch-access", g_server[0] ? g_server : DEFAULT_SERVER);
    snprintf(st->status, sizeof(st->status), "Escaneie para criar conta gratis ou liberar premium.");
    return st->rowCount > 0 ? 1 : 0;
}

static int switch_access_screen(void) {
    QrLoginState st;
    char plans[4][160];
    char summary[180];
    int planCount = 0;
    present_color(20, 20, 40);
    int hasQr = switch_access_load(&st, plans, &planCount, summary, sizeof(summary));

    SDL_Event e;
    Uint32 shown = SDL_GetTicks();
    while (appletMainLoop()) {
        int ready = (SDL_GetTicks() - shown) > 350;
        int bw = LW() - 56;
        int bx = 28, by = 78;
        int bh = LH() - 156;
        if (bh > 680) bh = 680;
        int qrMax = bw - 120;
        if (qrMax > 300) qrMax = 300;
        if (qrMax < 160) qrMax = 160;
        int qrY = by + 218;
        Btn login = { bx + 28, by + bh - 118, bw - 56, 46, "Ja criei: entrar com QR" };
        Btn back = { bx + 28, by + bh - 64, bw - 56, 42, "Voltar" };

        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) return 0;
            if (!ready) continue;
            if (e.type == SDL_FINGERUP) {
                int lx, ly;
                screen_to_logical(e.tfinger.x, e.tfinger.y, &lx, &ly);
                if (btn_hit(login, lx, ly)) return 1;
                if (btn_hit(back, lx, ly)) return 0;
            }
            if (e.type == SDL_JOYBUTTONDOWN) {
                if (e.jbutton.button == JOY_A) return 1;
                if (e.jbutton.button == JOY_B || e.jbutton.button == JOY_PLUS) return 0;
            }
        }

        begin_frame();
        draw_background();
        SDL_SetRenderDrawColor(gRen, 22, 30, 46, 244);
        SDL_Rect box = { bx, by, bw, bh };
        SDL_RenderFillRect(gRen, &box);
        SDL_SetRenderDrawColor(gRen, 126, 217, 87, 220);
        SDL_RenderDrawRect(gRen, &box);
        SDL_Rect stripe = { bx, by, bw, 7 };
        SDL_RenderFillRect(gRen, &stripe);

        text_draw_fit(gRen, "Criar conta / liberar acesso", bx + 28, by + 24, bw - 56, COL_HEAD, 1);
        text_draw_fit(gRen, "No celular: crie uma conta gratis para testar.", bx + 28, by + 72, bw - 56, COL_TEXT, 0);
        text_draw_fit(gRen, "Premium libera Mangas, HQ e Livros sem limite.", bx + 28, by + 108, bw - 56, COL_SOFT, 0);
        if (summary[0]) text_draw_fit(gRen, summary, bx + 28, by + 146, bw - 56, COL_DIM, 0);

        int py = by + 174;
        for (int i = 0; i < planCount && i < 3; i++) {
            text_draw_fit(gRen, plans[i], bx + 28, py + i * 28, bw - 56, i == planCount - 1 ? COL_HEAD : COL_SEL, 0);
        }

        if (hasQr) draw_qr_matrix(&st, bx + bw / 2, qrY, qrMax);
        else text_draw_fit(gRen, st.loginUrl, bx + 28, qrY + 52, bw - 56, COL_SEL, 0);
        text_draw_fit(gRen, st.status, bx + 28, by + bh - 160, bw - 56, COL_SOFT, 0);
        btn_draw(login);
        btn_draw(back);
        text_draw_fit(gRen, "A: entrar com QR depois do cadastro    B/+: voltar", bx + 28, by + bh - 18, bw - 56, COL_DIM, 0);
        end_frame();
        SDL_Delay(16);
    }
    return 0;
}

static int qr_login_screen(void) {
    QrLoginState st;
    present_color(20, 20, 40);
    if (!qr_login_start(&st)) {
        message_screen("Nao consegui gerar o QR.", st.status[0] ? st.status : "Verifique internet/servidor.");
        return 0;
    }

    SDL_Event e;
    Uint32 shown = SDL_GetTicks();
    while (appletMainLoop()) {
        Uint32 now = SDL_GetTicks();
        int ready = (now - shown) > 350;
        int bw = LW() - 56;
        int bx = 28, by = 78;
        int bh = LH() - 156;
        if (bh > 660) bh = 660;
        int qrMax = bw - 120;
        if (qrMax > bh - 270) qrMax = bh - 270;
        if (qrMax > 430) qrMax = 430;
        if (qrMax < 180) qrMax = 180;
        int qrY = by + 176;
        Btn cancel = { bx + 28, by + bh - 66, bw - 56, 46, "Cancelar" };

        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) return 0;
            if (!ready) continue;
            if (e.type == SDL_FINGERUP) {
                int lx, ly;
                screen_to_logical(e.tfinger.x, e.tfinger.y, &lx, &ly);
                if (btn_hit(cancel, lx, ly)) return 0;
            }
            if (e.type == SDL_JOYBUTTONDOWN) {
                if (e.jbutton.button == JOY_B || e.jbutton.button == JOY_PLUS) return 0;
            }
        }

        if (now - st.createdAt > (Uint32)(st.expiresIn > 0 ? st.expiresIn * 1000 : 300000)) {
            message_screen("QR expirou.", "Volte e gere outro codigo.");
            return 0;
        }
        if (now - st.lastPoll >= (Uint32)st.pollMs) {
            st.lastPoll = now;
            int pr = qr_login_poll(&st);
            if (pr == 1) {
                message_screen("Login QR concluido.", "Conta conectada ao Meruem Switch.");
                return 1;
            }
            if (pr < 0) {
                message_screen("QR nao concluido.", st.status[0] ? st.status : "Tente gerar outro codigo.");
                return 0;
            }
        }

        begin_frame();
        draw_background();
        SDL_SetRenderDrawColor(gRen, 22, 30, 46, 244);
        SDL_Rect box = { bx, by, bw, bh };
        SDL_RenderFillRect(gRen, &box);
        SDL_SetRenderDrawColor(gRen, 96, 154, 232, 210);
        SDL_RenderDrawRect(gRen, &box);
        SDL_SetRenderDrawColor(gRen, 126, 217, 87, 255);
        SDL_Rect stripe = { bx, by, bw, 7 };
        SDL_RenderFillRect(gRen, &stripe);

        text_draw_fit(gRen, "Entrar com QR", bx + 28, by + 28, bw - 56, COL_HEAD, 1);
        text_draw_fit(gRen, "Escaneie no celular, faca login e volte ao Switch.", bx + 28, by + 78, bw - 56, COL_TEXT, 0);
        char codeLine[80];
        snprintf(codeLine, sizeof(codeLine), "Codigo: %s", st.code[0] ? st.code : "------");
        text_draw_fit(gRen, codeLine, bx + 28, by + 118, bw - 56, COL_SEL, 1);
        if (st.rowCount > 0) draw_qr_matrix(&st, bx + bw / 2, qrY, qrMax);
        else {
            text_draw_fit(gRen, st.loginUrl, bx + 28, qrY + 40, bw - 56, COL_SEL, 0);
        }
        text_draw_fit(gRen, st.status, bx + 28, by + bh - 118, bw - 56, COL_SOFT, 0);
        btn_draw(cancel);
        text_draw_fit(gRen, "B/+ cancela. O QR nao contem sua senha nem token.", bx + 28, by + bh - 18, bw - 56, COL_DIM, 0);
        end_frame();
        SDL_Delay(16);
    }
    return 0;
}

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static unsigned long long file_size_bytes(const char *path) {
    FILE *f = fopen(path, "rb");
    long n;
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fclose(f);
    return n > 0 ? (unsigned long long)n : 0;
}

static void offline_safe_id(const char *id, char *out, size_t cap) {
    size_t j = 0;
    if (!out || cap == 0) return;
    if (!id) id = "";
    for (size_t i = 0; id[i] && j + 1 < cap; i++) {
        char c = id[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '-' || c == '_';
        out[j++] = ok ? c : '_';
    }
    out[j] = '\0';
}

static void offline_chapter_dir(const char *bookId, char *out, size_t cap) {
    char safe[128];
    offline_safe_id(bookId, safe, sizeof(safe));
    snprintf(out, cap, "%s/%s", OFFLINE_DIR, safe[0] ? safe : "unknown");
}

static void offline_page_path(const char *bookId, int page, char *out, size_t cap) {
    char dir[256];
    offline_chapter_dir(bookId, dir, sizeof(dir));
    snprintf(out, cap, "%s/%04d.img", dir, page);
}

static int offline_ensure_dirs(const char *bookId) {
    char dir[256];
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/Meruem", 0777);
    mkdir(OFFLINE_DIR, 0777);
    offline_chapter_dir(bookId, dir, sizeof(dir));
    if (mkdir(dir, 0777) == 0) return 1;
    struct stat st;
    return !stat(dir, &st) && S_ISDIR(st.st_mode);
}

static void books_ensure_dir(void) {
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/Meruem", 0777);
    mkdir(BOOKS_DIR, 0777);
}

static const char *book_ext_from_format(const char *fmt) {
    return (fmt && strcasecmp(fmt, "epub") == 0) ? "epub" : "pdf";
}

static void book_file_path(const char *id, const char *fmt, char *out, size_t cap) {
    char safe[128];
    offline_safe_id(id, safe, sizeof(safe));
    snprintf(out, cap, "%s/%s.%s", BOOKS_DIR, safe[0] ? safe : "unknown", book_ext_from_format(fmt));
}

static void offline_count_invalidate(const char *bookId) {
    if (!bookId || !bookId[0]) return;
    for (int i = 0; i < OFFLINE_COUNT_CACHE_MAX; i++) {
        if (g_offline_counts[i].id[0] && strcmp(g_offline_counts[i].id, bookId) == 0) {
            g_offline_counts[i].id[0] = '\0';
            g_offline_counts[i].pages = 0;
            g_offline_counts[i].count = 0;
        }
    }
}

static int offline_file_page(const char *name, int pages) {
    int page = 0, digits = 0;
    while (digits < 10 && name[digits] >= '0' && name[digits] <= '9') {
        int digit = name[digits++] - '0';
        if (page > (INT_MAX - digit) / 10) return 0;
        page = page * 10 + digit;
    }
    if (page < 1 || page > pages || digits < 4 || strcmp(name + digits, ".img")) return 0;
    if (digits > 4 && name[0] == '0') return 0;
    return page;
}

static int offline_page_name_size(const char *dir, const char *name, unsigned long long *size) {
    char path[320];
    int bytes = snprintf(path,sizeof(path),"%s/%s",dir,name);
    struct stat st;
    if (bytes < 1 || (size_t)bytes >= sizeof(path) || stat(path,&st) || !S_ISREG(st.st_mode) || st.st_size <= 0) return 0;
    if (size) *size = (unsigned long long)st.st_size;
    return 1;
}

static int offline_count_pages_scan(const char *bookId, int pages) {
    int n = 0;
    if (!bookId || !bookId[0] || pages <= 0) return 0;
    char dir[256];
    offline_chapter_dir(bookId, dir, sizeof(dir));
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
        if (entry->d_type == DT_DIR || !offline_file_page(entry->d_name, pages)) continue;
        n += offline_page_name_size(dir,entry->d_name,NULL);
    }
    closedir(d);
    return n;
}

static int offline_count_pages(const char *bookId, int pages) {
    int empty = -1;
    if (!bookId || !bookId[0] || pages <= 0) return 0;
    for (int i = 0; i < OFFLINE_COUNT_CACHE_MAX; i++) {
        if (g_offline_counts[i].id[0] && strcmp(g_offline_counts[i].id, bookId) == 0 &&
            g_offline_counts[i].pages == pages) {
            return g_offline_counts[i].count;
        }
        if (empty < 0 && !g_offline_counts[i].id[0]) empty = i;
    }
    if (empty < 0) empty = 0;
    snprintf(g_offline_counts[empty].id, sizeof(g_offline_counts[empty].id), "%s", bookId);
    g_offline_counts[empty].pages = pages;
    g_offline_counts[empty].count = offline_count_pages_scan(bookId, pages);
    return g_offline_counts[empty].count;
}

static unsigned long long offline_chapter_size(const char *bookId, int pages) {
    unsigned long long total = 0;
    char dir[256];
    if (!bookId || !bookId[0] || pages <= 0) return 0;
    offline_chapter_dir(bookId, dir, sizeof(dir));
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
        unsigned long long size;
        if (entry->d_type != DT_DIR && offline_file_page(entry->d_name,pages) &&
            offline_page_name_size(dir,entry->d_name,&size)) total += size;
    }
    closedir(d);
    return total;
}

static int offline_delete_chapter_files(const char *bookId, int pages) {
    int removed = 0;
    char path[320];
    char dir[256];
    if (!bookId || !bookId[0] || pages <= 0) return 0;
    offline_chapter_dir(bookId, dir, sizeof(dir));
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
        int page = offline_file_page(entry->d_name, pages);
        if (!page || entry->d_type == DT_DIR) continue;
        offline_page_path(bookId, page, path, sizeof(path));
        if (remove(path) == 0) removed++;
    }
    closedir(d);
    remove(dir);
    offline_count_invalidate(bookId);
    return removed;
}

// Soma recursiva do tamanho de uma pasta (ou arquivo).
static unsigned long long dir_total_size(const char *path) {
    DIR *d = opendir(path);
    if (!d) return file_size_bytes(path);   // nao e pasta -> trata como arquivo
    unsigned long long total = 0;
    struct dirent *e;
    char child[512];
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
        total += dir_total_size(child);
    }
    closedir(d);
    return total;
}

// Remove recursivamente uma pasta e todo o conteudo.
static void rmrf(const char *path) {
    DIR *d = opendir(path);
    if (!d) { remove(path); return; }
    struct dirent *e;
    char child[512];
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
        rmrf(child);
    }
    closedir(d);
    rmdir(path);
}

// Reduz uma vez paginas muito grandes para ~1600px no lado maior, via GPU (bilinear).
// Resultado: menos serrilhado (duas reducoes suaves em vez de uma forte por frame),
// menos VRAM, e ainda nitido com zoom moderado. Capas (pequenas) passam intactas.
#define IMG_MAX_W 1600
// Teto de altura seguro da GPU (consultado uma vez). Webtoons/manhwa sao tiras altas.
static int reader_max_tex_h(void) {
    static int cached = 0;
    if (cached == 0) {
        SDL_RendererInfo info;
        if (SDL_GetRendererInfo(gRen, &info) == 0 && info.max_texture_height > 0)
            cached = info.max_texture_height;
        else
            cached = 16384;            // sem limite informado: usa um teto alto
        if (cached > 16384) cached = 16384;
    }
    return cached;
}

static SDL_Surface *page_decode(const unsigned char *data, size_t len, int maxWidth, int maxHeight) {
    uint32_t w, h;
    int dw, dh;
    if (len > CBZ_MAX_IMAGE_BYTES || !page_image_size(data, len, &w, &h) ||
        !page_image_target(w, h, maxWidth, maxHeight, &dw, &dh)) return NULL;
    SDL_RWops *rw = SDL_RWFromConstMem(data, (int)len);
    if (!rw) return NULL;
    SDL_Surface *surface = IMG_Load_RW(rw, 1);
    if (!surface) return NULL;
    if (surface->w != (int)w || surface->h != (int)h) {
        SDL_FreeSurface(surface);
        return NULL;
    }
    if ((int)w == dw && (int)h == dh) return surface;
    SDL_Surface *rgba = surface;
    if (surface->format->BytesPerPixel != 4) {
        rgba = SDL_ConvertSurfaceFormat(surface, SDL_PIXELFORMAT_RGBA32, 0);
        SDL_FreeSurface(surface);
        if (!rgba) return NULL;
    }
    SDL_Surface *scaled = SDL_CreateRGBSurfaceWithFormat(0, dw, dh, 32, rgba->format->format);
    if (scaled && SDL_SoftStretchLinear(rgba, NULL, scaled, NULL) != 0) {
        SDL_FreeSurface(scaled);
        scaled = NULL;
    }
    SDL_FreeSurface(rgba);
    return scaled;
}

static int read_file_bytes(const char *path, unsigned char **out, size_t *len) {
    FILE *f;
    long n;
    unsigned char *buf;
    size_t rd;
    if (out) *out = NULL;
    if (len) *len = 0;
    if (!path || !out || !len) return 0;
    f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 64 * 1024 * 1024) {
        fclose(f);
        return 0;
    }
    buf = (unsigned char *)malloc((size_t)n);
    if (!buf) {
        fclose(f);
        return 0;
    }
    rd = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (rd != (size_t)n) {
        free(buf);
        return 0;
    }
    *out = buf;
    *len = rd;
    return 1;
}

static int ascii_tolower_int(int c) {
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

static void copy_trunc(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    if (!dst || cap == 0) return;
    if (!src) src = "";
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int set_doc_page_base(const char *path) {
    if (!path || !path[0] || strlen(path) + 4 >= sizeof(pageBase)) return 0;
    memcpy(pageBase, "doc:", 4);
    copy_trunc(pageBase + 4, sizeof(pageBase) - 4, path);
    return 1;
}

static int contains_ascii_ci(const char *hay, const char *needle) {
    size_t hn, nn;
    if (!needle || !needle[0]) return 1;
    if (!hay) return 0;
    hn = strlen(hay);
    nn = strlen(needle);
    if (nn > hn) return 0;
    for (size_t i = 0; i + nn <= hn; i++) {
        size_t j = 0;
        while (j < nn && ascii_tolower_int((unsigned char)hay[i + j]) == ascii_tolower_int((unsigned char)needle[j])) j++;
        if (j == nn) return 1;
    }
    return 0;
}

static int natural_cmp_str(const char *a, const char *b) {
    const unsigned char *pa = (const unsigned char *)(a ? a : "");
    const unsigned char *pb = (const unsigned char *)(b ? b : "");
    while (*pa || *pb) {
        if (isdigit(*pa) && isdigit(*pb)) {
            unsigned long va = 0, vb = 0;
            while (*pa == '0') pa++;
            while (*pb == '0') pb++;
            while (isdigit(*pa)) { va = va * 10 + (unsigned long)(*pa - '0'); pa++; }
            while (isdigit(*pb)) { vb = vb * 10 + (unsigned long)(*pb - '0'); pb++; }
            if (va < vb) return -1;
            if (va > vb) return 1;
            continue;
        }
        int ca = ascii_tolower_int(*pa);
        int cb = ascii_tolower_int(*pb);
        if (ca < cb) return -1;
        if (ca > cb) return 1;
        if (*pa) pa++;
        if (*pb) pb++;
    }
    return 0;
}

static const char *path_basename(const char *path) {
    const char *s;
    if (!path || !path[0]) return "";
    s = strrchr(path, '/');
    return s && s[1] ? s + 1 : path;
}

// Mostra o FIM do caminho: ".../penultima/ultima" (ou o caminho todo se curto).
static void path_short(const char *path, char *out, size_t cap) {
    if (!out || cap == 0) return;
    if (!path || !path[0]) { out[0] = '\0'; return; }
    size_t len = strlen(path);
    while (len > 1 && path[len - 1] == '/') len--;     // ignora barra final
    int slashes = 0;
    size_t i = len;
    while (i > 0) {
        i--;
        if (path[i] == '/' && ++slashes == 2) break;
    }
    if (slashes == 2 && i > 0) snprintf(out, cap, "...%.*s", (int)(len - i), path + i);
    else                       snprintf(out, cap, "%.*s", (int)len, path);
}

static void path_parent(const char *path, char *out, size_t cap) {
    char tmp[LOCAL_PATH_MAX];
    char *s;
    if (!out || cap == 0) return;
    snprintf(tmp, sizeof(tmp), "%s", path && path[0] ? path : "sdmc:/");
    size_t len = strlen(tmp);
    while (len > 6 && tmp[len - 1] == '/') tmp[--len] = '\0';
    s = strrchr(tmp, '/');
    if (!s || s <= tmp + 5) {
        snprintf(out, cap, "sdmc:/");
        return;
    }
    *s = '\0';
    snprintf(out, cap, "%s", tmp);
}

static int path_join(char *out, size_t cap, const char *base, const char *name) {
    int n;
    if (!out || cap == 0 || !base || !name) return 0;
    n = snprintf(out, cap, "%s%s%s", base, (base[0] && base[strlen(base) - 1] == '/') ? "" : "/", name);
    return n > 0 && (size_t)n < cap;
}

static int path_is_dir(const char *path) {
    DIR *d = opendir(path);
    if (!d) return 0;
    closedir(d);
    return 1;
}

static int is_image_file_name(const char *name) {
    const char *dot = strrchr(name ? name : "", '.');
    if (!dot) return 0;
    return !strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg") ||
           !strcasecmp(dot, ".png") || !strcasecmp(dot, ".webp") ||
           !strcasecmp(dot, ".bmp");
}

static int is_cbz_file_name(const char *name) {
    const char *dot = strrchr(name ? name : "", '.');
    if (!dot) return 0;
    return !strcasecmp(dot, ".cbz") || !strcasecmp(dot, ".zip");
}

static int is_doc_file_name(const char *name) {
    const char *dot = strrchr(name ? name : "", '.');
    if (!dot) return 0;
    return !strcasecmp(dot, ".pdf") || !strcasecmp(dot, ".epub");
}

static unsigned long fnv1a_path(const char *s) {
    unsigned long h = 2166136261u;
    if (!s) s = "";
    while (*s) {
        unsigned char c = (unsigned char)ascii_tolower_int((unsigned char)*s++);
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

static void local_make_book_id(const char *path, char *out, size_t cap) {
    snprintf(out, cap, "local:%08lx", fnv1a_path(path));
}

static int local_item_cmp(const void *a, const void *b) {
    const LocalItem *ia = (const LocalItem *)a;
    const LocalItem *ib = (const LocalItem *)b;
    if (ia->isReadCurrent != ib->isReadCurrent) return ib->isReadCurrent - ia->isReadCurrent;
    return natural_cmp_str(ia->name, ib->name);
}

static int local_page_cmp(const void *a, const void *b) {
    const char *pa = (const char *)a;
    const char *pb = (const char *)b;
    return natural_cmp_str(path_basename(pa), path_basename(pb));
}

static uint16_t zip_rd16(const unsigned char *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t zip_rd32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int cbz_page_cmp(const void *a, const void *b) {
    const CbzPageEntry *pa = (const CbzPageEntry *)a;
    const CbzPageEntry *pb = (const CbzPageEntry *)b;
    return natural_cmp_str(pa->name, pb->name);
}

static int cbz_scan_pages(const char *path, CbzPageEntry *out, int maxOut, int *truncated) {
    FILE *f = NULL;
    unsigned char *tail = NULL;
    long fileSize, tailSize, tailStart;
    unsigned char *eocd = NULL;
    int count = 0;
    if (truncated) *truncated = 0;
    if (!path || !path[0]) return 0;
    f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    fileSize = ftell(f);
    if (fileSize < 22) {
        fclose(f);
        return 0;
    }
    tailSize = fileSize > 66000 ? 66000 : fileSize;
    tailStart = fileSize - tailSize;
    tail = (unsigned char *)malloc((size_t)tailSize);
    if (!tail) {
        fclose(f);
        return 0;
    }
    fseek(f, tailStart, SEEK_SET);
    if (fread(tail, 1, (size_t)tailSize, f) != (size_t)tailSize) {
        free(tail);
        fclose(f);
        return 0;
    }
    for (long i = tailSize - 22; i >= 0; i--) {
        if (tail[i] == 0x50 && tail[i + 1] == 0x4b && tail[i + 2] == 0x05 && tail[i + 3] == 0x06) {
            eocd = tail + i;
            break;
        }
    }
    if (!eocd) {
        free(tail);
        fclose(f);
        return 0;
    }

    uint16_t totalEntries = zip_rd16(eocd + 10);
    uint32_t cdOffset = zip_rd32(eocd + 16);
    if (totalEntries == 0xffffu || cdOffset == 0xffffffffu || cdOffset >= (uint32_t)fileSize) {
        free(tail);
        fclose(f);
        return 0; // ZIP64 ainda fica fora da v1 para manter previsivel no Switch.
    }
    free(tail);
    tail = NULL;

    if (fseek(f, (long)cdOffset, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    for (uint16_t i = 0; i < totalEntries; i++) {
        unsigned char h[46];
        char name[512];
        if (fread(h, 1, sizeof(h), f) != sizeof(h)) break;
        if (zip_rd32(h) != 0x02014b50u) break;
        uint16_t flags = zip_rd16(h + 8);
        uint16_t method = zip_rd16(h + 10);
        uint32_t compSize = zip_rd32(h + 20);
        uint32_t uncompSize = zip_rd32(h + 24);
        uint16_t nameLen = zip_rd16(h + 28);
        uint16_t extraLen = zip_rd16(h + 30);
        uint16_t commentLen = zip_rd16(h + 32);
        uint32_t localOffset = zip_rd32(h + 42);
        if (nameLen == 0 || nameLen >= sizeof(name)) {
            fseek(f, (long)nameLen + extraLen + commentLen, SEEK_CUR);
            continue;
        }
        if (fread(name, 1, nameLen, f) != nameLen) break;
        name[nameLen] = '\0';
        fseek(f, (long)extraLen + commentLen, SEEK_CUR);
        if (name[nameLen - 1] == '/' || !is_image_file_name(name)) continue;
        if ((flags & 1) != 0) continue;
        if (!(method == 0 || method == 8)) continue;
        if (compSize == 0 || uncompSize == 0 || compSize > CBZ_MAX_IMAGE_BYTES ||
            uncompSize > CBZ_MAX_IMAGE_BYTES || localOffset >= (uint32_t)fileSize) {
            continue;
        }
        if (maxOut > 0 && count >= maxOut) {
            if (truncated) *truncated = 1;
            continue;
        }
        if (out) {
            copy_trunc(out[count].name, sizeof(out[count].name), name);
            out[count].method = method;
            out[count].compSize = compSize;
            out[count].uncompSize = uncompSize;
            out[count].localHeaderOffset = localOffset;
        }
        count++;
    }
    fclose(f);
    if (out && count > 1) qsort(out, count, sizeof(CbzPageEntry), cbz_page_cmp);
    return count;
}

static int cbz_count_pages_file(const char *path) {
    int truncated = 0;
    return cbz_scan_pages(path, NULL, LOCAL_MAX_PAGES, &truncated);
}

static int cbz_extract_page_data(const char *path, const CbzPageEntry *ent, unsigned char **out, size_t *len) {
    FILE *f;
    unsigned char h[30];
    unsigned char *comp = NULL;
    unsigned char *buf = NULL;
    uint16_t nameLen, extraLen;
    if (out) *out = NULL;
    if (len) *len = 0;
    if (!path || !ent || !out || !len) return 0;
    if (ent->compSize == 0 || ent->uncompSize == 0 ||
        ent->compSize > CBZ_MAX_IMAGE_BYTES || ent->uncompSize > CBZ_MAX_IMAGE_BYTES) {
        return 0;
    }
    f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, (long)ent->localHeaderOffset, SEEK_SET) != 0 ||
        fread(h, 1, sizeof(h), f) != sizeof(h) ||
        zip_rd32(h) != 0x04034b50u) {
        fclose(f);
        return 0;
    }
    nameLen = zip_rd16(h + 26);
    extraLen = zip_rd16(h + 28);
    if (fseek(f, (long)nameLen + extraLen, SEEK_CUR) != 0) {
        fclose(f);
        return 0;
    }
    comp = (unsigned char *)malloc(ent->compSize);
    if (!comp) {
        fclose(f);
        return 0;
    }
    if (fread(comp, 1, ent->compSize, f) != ent->compSize) {
        free(comp);
        fclose(f);
        return 0;
    }
    fclose(f);

    if (ent->method == 0) {
        *out = comp;
        *len = ent->compSize;
        return 1;
    }
    if (ent->method != 8) {
        free(comp);
        return 0;
    }

    buf = (unsigned char *)malloc(ent->uncompSize);
    if (!buf) {
        free(comp);
        return 0;
    }
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    zs.next_in = comp;
    zs.avail_in = (uInt)ent->compSize;
    zs.next_out = buf;
    zs.avail_out = (uInt)ent->uncompSize;
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        free(comp);
        free(buf);
        return 0;
    }
    int ret = inflate(&zs, Z_FINISH);
    inflateEnd(&zs);
    free(comp);
    if (ret != Z_STREAM_END) {
        free(buf);
        return 0;
    }
    *out = buf;
    *len = (size_t)zs.total_out;
    return *len > 0;
}

static void cbz_display_name(const char *pathOrName, char *out, size_t cap) {
    const char *base = path_basename(pathOrName);
    if (!out || cap == 0) return;
    copy_trunc(out, cap, base && base[0] ? base : "CBZ");
    char *dot = strrchr(out, '.');
    if (dot && is_cbz_file_name(dot)) *dot = '\0';
}

static void doc_display_name(const char *pathOrName, char *out, size_t cap) {
    const char *base = path_basename(pathOrName);
    if (!out || cap == 0) return;
    copy_trunc(out, cap, base && base[0] ? base : "Livro");
    char *dot = strrchr(out, '.');
    if (dot && is_doc_file_name(dot)) *dot = '\0';
}

static const char *doc_format_from_path(const char *path) {
    const char *dot = strrchr(path ? path : "", '.');
    return (dot && !strcasecmp(dot, ".epub")) ? "epub" : "pdf";
}

static int local_count_cbz_in_dir(const char *path, unsigned long long *bytes) {
    DIR *d = opendir(path);
    if (!d) return -1;
    int count = 0;
    struct dirent *e;
    char child[LOCAL_PATH_MAX];
    if (bytes) *bytes = 0;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!is_cbz_file_name(e->d_name)) continue;
        if (!path_join(child, sizeof(child), path, e->d_name)) continue;
        if (path_is_dir(child)) continue;
        if (count >= LOCAL_MAX_ITEMS) {
            localTruncated = 1;
            break;
        }
        count++;
        if (bytes) *bytes += file_size_bytes(child);
    }
    closedir(d);
    return count;
}

static int local_count_docs_in_dir(const char *path, unsigned long long *bytes) {
    DIR *d = opendir(path);
    if (!d) return -1;
    int count = 0;
    struct dirent *e;
    char child[LOCAL_PATH_MAX];
    if (bytes) *bytes = 0;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!is_doc_file_name(e->d_name)) continue;
        if (!path_join(child, sizeof(child), path, e->d_name)) continue;
        if (path_is_dir(child)) continue;
        if (count >= LOCAL_MAX_ITEMS) {
            localTruncated = 1;
            break;
        }
        count++;
        if (bytes) *bytes += file_size_bytes(child);
    }
    closedir(d);
    return count;
}

static int local_dir_has_direct_content(const char *path) {
    DIR *d = opendir(path);
    if (!d) return 0;
    struct dirent *e;
    char child[LOCAL_PATH_MAX];
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!is_image_file_name(e->d_name) && !is_cbz_file_name(e->d_name) && !is_doc_file_name(e->d_name)) continue;
        if (!path_join(child, sizeof(child), path, e->d_name)) continue;
        if (!path_is_dir(child)) {
            closedir(d);
            return 1;
        }
    }
    closedir(d);
    return 0;
}

static int local_dir_has_visible_content_depth(const char *path, int depth) {
    DIR *d;
    struct dirent *e;
    char child[LOCAL_PATH_MAX];
    int scanned = 0;
    if (local_dir_has_direct_content(path)) return 1;
    if (depth <= 0) return 0;
    d = opendir(path);
    if (!d) return 0;
    while ((e = readdir(d)) != NULL && scanned < LOCAL_MAX_ITEMS) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!path_join(child, sizeof(child), path, e->d_name)) continue;
        if (!path_is_dir(child)) continue;
        scanned++;
        if (local_dir_has_visible_content_depth(child, depth - 1)) {
            closedir(d);
            return 1;
        }
    }
    closedir(d);
    return 0;
}

static int local_root_has_visible_content(const char *path) {
    if (local_dir_has_visible_content_depth(path, 2)) return 1;
    if (path && strcmp(path, LOCAL_BOOKS_DEFAULT) != 0 &&
        local_dir_has_visible_content_depth(LOCAL_BOOKS_DEFAULT, 2)) return 1;
    return 0;
}

static int local_count_images_in_dir(const char *path, unsigned long long *bytes) {
    DIR *d = opendir(path);
    if (!d) return -1;
    int count = 0;
    struct dirent *e;
    char child[LOCAL_PATH_MAX];
    if (bytes) *bytes = 0;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!is_image_file_name(e->d_name)) continue;
        if (!path_join(child, sizeof(child), path, e->d_name)) continue;
        if (path_is_dir(child)) continue;
        if (count >= LOCAL_MAX_PAGES) {
            localTruncated = 1;
            break;
        }
        count++;
        if (bytes) *bytes += file_size_bytes(child);
    }
    closedir(d);
    return count;
}

static int local_count_dirs_in_dir(const char *path) {
    DIR *d = opendir(path);
    if (!d) return 0;
    int count = 0;
    struct dirent *e;
    char child[LOCAL_PATH_MAX];
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!path_join(child, sizeof(child), path, e->d_name)) continue;
        if (path_is_dir(child)) count++;
    }
    closedir(d);
    return count;
}

static int local_load_pages_from_dir(const char *path) {
    DIR *d = opendir(path);
    if (!d) return 0;
    struct dirent *e;
    char child[LOCAL_PATH_MAX];
    localPageN = 0;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!is_image_file_name(e->d_name)) continue;
        if (!path_join(child, sizeof(child), path, e->d_name)) continue;
        if (path_is_dir(child)) continue;
        if (localPageN >= LOCAL_MAX_PAGES) {
            localTruncated = 1;
            break;
        }
        snprintf(localPagePaths[localPageN], sizeof(localPagePaths[localPageN]), "%s", child);
        localPageN++;
    }
    closedir(d);
    qsort(localPagePaths, localPageN, sizeof(localPagePaths[0]), local_page_cmp);
    return localPageN;
}

static void local_root_load_config(void) {
    if (!store_load_local_root(g_local_root, sizeof(g_local_root))) {
        snprintf(g_local_root, sizeof(g_local_root), "%s", LOCAL_ROOT_DEFAULT);
        store_save_local_root(g_local_root);
    }
    if (strcmp(g_local_root, LOCAL_ROOT_LEGACY) == 0 && !local_root_has_visible_content(g_local_root)) {
        snprintf(g_local_root, sizeof(g_local_root), "%s", LOCAL_ROOT_DEFAULT);
        store_save_local_root(g_local_root);
    }
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/Meruem", 0777);
    mkdir(LOCAL_ROOT_DEFAULT, 0777);
    mkdir(LOCAL_BOOKS_DEFAULT, 0777);
    if (strcmp(g_local_root, LOCAL_ROOT_LEGACY) == 0) mkdir(LOCAL_ROOT_LEGACY, 0777);
    snprintf(g_local_cwd, sizeof(g_local_cwd), "%s", g_local_root);
}

static void local_root_save(const char *path) {
    if (!path || !path[0]) return;
    snprintf(g_local_root, sizeof(g_local_root), "%s", path);
    snprintf(g_local_cwd, sizeof(g_local_cwd), "%s", path);
    store_save_local_root(g_local_root);
}

static const char *local_start_path(void) {
    if (path_is_dir(g_local_root)) return g_local_root;
    if (path_is_dir(LOCAL_BOOKS_DEFAULT)) return LOCAL_BOOKS_DEFAULT;
    return g_local_root;
}

static void load_local_browser(const char *path) {
    DIR *d;
    struct dirent *e;
    char child[LOCAL_PATH_MAX];
    unsigned long long hereBytes = 0;
    unsigned long long hereCbzBytes = 0;
    unsigned long long hereDocBytes = 0;
    int hereImages, hereCbz, hereDocs;
    localN = 0;
    localSel = 0;
    localScroll = 0;
    localLoadFailed = 0;
    localTruncated = 0;
    localStatus[0] = '\0';
    if (path && path[0]) snprintf(g_local_cwd, sizeof(g_local_cwd), "%s", path);
    d = opendir(g_local_cwd);
    if (!d) {
        localLoadFailed = 1;
        snprintf(localStatus, sizeof(localStatus), "Pasta nao encontrada: %.120s", g_local_cwd);
        return;
    }
    hereImages = local_count_images_in_dir(g_local_cwd, &hereBytes);
    hereCbz = local_count_cbz_in_dir(g_local_cwd, &hereCbzBytes);
    hereDocs = local_count_docs_in_dir(g_local_cwd, &hereDocBytes);
    if (hereImages > 0 && contains_ascii_ci(path_basename(g_local_cwd), g_search)) {
        LocalItem *it = &localItems[localN++];
        memset(it, 0, sizeof(*it));
        snprintf(it->name, sizeof(it->name), "Ler imagens desta pasta");
        snprintf(it->path, sizeof(it->path), "%s", g_local_cwd);
        it->isReadCurrent = 1;
        it->isCbz = 0;
        it->isDoc = 0;
        it->imageCount = hereImages;
        it->cbzCount = hereCbz > 0 ? hereCbz : 0;
        it->docCount = hereDocs > 0 ? hereDocs : 0;
        it->cbzPages = 0;
        it->dirCount = local_count_dirs_in_dir(g_local_cwd);
        it->size = hereBytes;
    }
    if (strcmp(g_local_cwd, g_local_root) == 0 && strcmp(g_local_cwd, LOCAL_BOOKS_DEFAULT) != 0 &&
        localN < LOCAL_MAX_ITEMS && path_is_dir(LOCAL_BOOKS_DEFAULT) &&
        (!g_search[0] || contains_ascii_ci("Livros do dispositivo", g_search) || contains_ascii_ci("Livros", g_search))) {
        unsigned long long docBytes = 0;
        int docCount = local_count_docs_in_dir(LOCAL_BOOKS_DEFAULT, &docBytes);
        int dirCount = local_count_dirs_in_dir(LOCAL_BOOKS_DEFAULT);
        if (docCount > 0 || dirCount > 0 || !local_root_has_visible_content(g_local_root)) {
            LocalItem *it = &localItems[localN++];
            memset(it, 0, sizeof(*it));
            snprintf(it->name, sizeof(it->name), "Livros do dispositivo");
            snprintf(it->path, sizeof(it->path), "%s", LOCAL_BOOKS_DEFAULT);
            it->dirCount = dirCount;
            it->docCount = docCount > 0 ? docCount : 0;
            it->size = docBytes;
        }
    }
    while ((e = readdir(d)) != NULL) {
        unsigned long long imageBytes = 0;
        unsigned long long cbzBytes = 0;
        unsigned long long docBytes = 0;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!path_join(child, sizeof(child), g_local_cwd, e->d_name)) {
            localTruncated = 1;
            continue;
        }
        if (localN >= LOCAL_MAX_ITEMS) {
            localTruncated = 1;
            break;
        }
        if (path_is_dir(child)) {
            if (!contains_ascii_ci(e->d_name, g_search)) continue;
            LocalItem *it = &localItems[localN++];
            memset(it, 0, sizeof(*it));
            copy_trunc(it->name, sizeof(it->name), e->d_name);
            snprintf(it->path, sizeof(it->path), "%s", child);
            it->isReadCurrent = 0;
            it->isCbz = 0;
            it->isDoc = 0;
            it->imageCount = local_count_images_in_dir(child, &imageBytes);
            if (it->imageCount < 0) it->imageCount = 0;
            it->cbzCount = local_count_cbz_in_dir(child, &cbzBytes);
            if (it->cbzCount < 0) it->cbzCount = 0;
            it->docCount = local_count_docs_in_dir(child, &docBytes);
            if (it->docCount < 0) it->docCount = 0;
            it->cbzPages = 0;
            it->dirCount = local_count_dirs_in_dir(child);
            it->size = imageBytes + cbzBytes + docBytes;
        } else if (is_cbz_file_name(e->d_name)) {
            char display[160];
            cbz_display_name(e->d_name, display, sizeof(display));
            if (!contains_ascii_ci(display, g_search) && !contains_ascii_ci(e->d_name, g_search)) continue;
            LocalItem *it = &localItems[localN++];
            memset(it, 0, sizeof(*it));
            copy_trunc(it->name, sizeof(it->name), display);
            snprintf(it->path, sizeof(it->path), "%s", child);
            it->isReadCurrent = 0;
            it->isCbz = 1;
            it->isDoc = 0;
            it->imageCount = 0;
            it->cbzCount = 1;
            it->docCount = 0;
            it->cbzPages = cbz_count_pages_file(child);
            it->dirCount = 0;
            it->size = file_size_bytes(child);
        } else if (is_doc_file_name(e->d_name)) {
            char display[160];
            doc_display_name(e->d_name, display, sizeof(display));
            if (!contains_ascii_ci(display, g_search) && !contains_ascii_ci(e->d_name, g_search)) continue;
            LocalItem *it = &localItems[localN++];
            memset(it, 0, sizeof(*it));
            copy_trunc(it->name, sizeof(it->name), display);
            snprintf(it->path, sizeof(it->path), "%s", child);
            it->isReadCurrent = 0;
            it->isCbz = 0;
            it->isDoc = 1;
            it->imageCount = 0;
            it->cbzCount = 0;
            it->docCount = 1;
            it->cbzPages = 0;
            it->dirCount = 0;
            it->size = file_size_bytes(child);
        }
    }
    closedir(d);
    qsort(localItems, localN, sizeof(LocalItem), local_item_cmp);
    if (localN == 0) snprintf(localStatus, sizeof(localStatus), g_search[0] ? "Nada bateu com a busca nesta pasta." : "Pasta vazia. Use CBZ, PDF/EPUB ou pastas com imagens.");
    else if (localTruncated) snprintf(localStatus, sizeof(localStatus), "Lista limitada. Use uma pasta menor se faltar algo.");
}

static void load_local_picker(const char *path) {
    DIR *d;
    struct dirent *e;
    char child[LOCAL_PATH_MAX];
    localN = 0;
    localSel = 0;
    localScroll = 0;
    localLoadFailed = 0;
    localTruncated = 0;
    if (path && path[0]) snprintf(g_picker_cwd, sizeof(g_picker_cwd), "%s", path);
    d = opendir(g_picker_cwd);
    if (!d) {
        localLoadFailed = 1;
        snprintf(localStatus, sizeof(localStatus), "Nao consegui abrir: %.120s", g_picker_cwd);
        return;
    }
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!path_join(child, sizeof(child), g_picker_cwd, e->d_name)) {
            localTruncated = 1;
            continue;
        }
        if (!path_is_dir(child)) continue;
        if (localN >= LOCAL_MAX_ITEMS) {
            localTruncated = 1;
            break;
        }
        LocalItem *it = &localItems[localN++];
        memset(it, 0, sizeof(*it));
        copy_trunc(it->name, sizeof(it->name), e->d_name);
        snprintf(it->path, sizeof(it->path), "%s", child);
        it->isReadCurrent = 0;
        it->isCbz = 0;
        it->isDoc = 0;
        it->imageCount = local_count_images_in_dir(child, &it->size);
        if (it->imageCount < 0) it->imageCount = 0;
        unsigned long long cbzBytes = 0;
        it->cbzCount = local_count_cbz_in_dir(child, &cbzBytes);
        if (it->cbzCount < 0) it->cbzCount = 0;
        it->size += cbzBytes;
        unsigned long long docBytes = 0;
        it->docCount = local_count_docs_in_dir(child, &docBytes);
        if (it->docCount < 0) it->docCount = 0;
        it->size += docBytes;
        it->dirCount = local_count_dirs_in_dir(child);
    }
    closedir(d);
    qsort(localItems, localN, sizeof(LocalItem), local_item_cmp);
    if (localTruncated) snprintf(localStatus, sizeof(localStatus), "Lista limitada. Use uma pasta menor.");
    else localStatus[0] = '\0';
}

static int page_cache_matches(PageCacheEntry *e, const char *bookId, const char *baseUrl, int page) {
    return e && e->bookId[0] && e->page == page &&
           e->source == (int)g_reader_source &&
           strcmp(e->bookId, bookId ? bookId : "") == 0 &&
           strcmp(e->baseUrl, baseUrl ? baseUrl : "") == 0;
}

static PageCacheEntry *page_cache_find(const char *bookId, const char *baseUrl, int page) {
    for (int i = 0; i < PAGE_CACHE_MAX; i++) {
        if (page_cache_matches(&g_page_cache[i], bookId, baseUrl, page)) return &g_page_cache[i];
    }
    return NULL;
}

static PageCacheEntry *page_cache_current(void) {
    return page_cache_find(curBookId, pageBase, curPage);
}

static void page_cache_reset_entry(PageCacheEntry *e) {
    if (!e) return;
    if (e->tex && e->tex == pageTex) {
        pageTex = NULL;
        pageTexPage = 0;
    }
    if (e->tex) SDL_DestroyTexture(e->tex);
    if (e->surface) SDL_FreeSurface(e->surface);
    memset(e, 0, sizeof(*e));
}

static PageError page_http_error(long code) {
    if (code >= 500 && code < 600) return PAGE_ERROR_SERVER;
    if (code == -(long)CURLE_WRITE_ERROR) return PAGE_ERROR_OTHER;
    if (code <= 0) return PAGE_ERROR_CONNECTION;
    if (code == 401 || code == 403) return PAGE_ERROR_ACCESS;
    if (code == 404 || code == 410) return PAGE_ERROR_MISSING;
    if (code == 429) return PAGE_ERROR_LIMIT;
    return code == 200 ? PAGE_ERROR_IMAGE : PAGE_ERROR_OTHER;
}

static int page_cancelled(void *arg) {
    return SDL_AtomicGet(&((PageCacheEntry *)arg)->cancel);
}

static int page_download_thread(void *arg) {
    PageCacheEntry *entry = (PageCacheEntry *)arg;
    char local[320];
    unsigned char *data = NULL;
    size_t len = 0;

    if (entry->source == READER_SRC_LOCAL) {
        if (!entry->localPath[0] || !read_file_bytes(entry->localPath, &data, &len)) {
            entry->failed = PAGE_ERROR_LOCAL;
        }
        goto completed;
    }

    if (entry->source == READER_SRC_CBZ) {
        CbzPageEntry ent;
        memset(&ent, 0, sizeof(ent));
        snprintf(ent.name, sizeof(ent.name), "%s", entry->cbzName);
        ent.method = entry->cbzMethod;
        ent.compSize = entry->cbzCompSize;
        ent.uncompSize = entry->cbzUncompSize;
        ent.localHeaderOffset = entry->cbzLocalHeaderOffset;
        if (!entry->localPath[0] || !cbz_extract_page_data(entry->localPath, &ent, &data, &len)) {
            entry->failed = PAGE_ERROR_LOCAL;
        }
        goto completed;
    }

    if (!entry->skipOffline && entry->bookId[0] && !is_local_id(entry->bookId)) {
        offline_page_path(entry->bookId, entry->page, local, sizeof(local));
        if (read_file_bytes(local, &data, &len)) {
            entry->fromOffline = 1;
            goto completed;
        }
        if (entry->offlineMode || entry->source == READER_SRC_OFFLINE) {
            entry->failed = PAGE_ERROR_LOCAL;
            goto completed;
        }
    }

    if (entry->baseUrl[0]) {
        char url[560];
        struct membuf buf = {0};
        snprintf(url, sizeof(url), "%s%d", entry->baseUrl, entry->page);
        long code = net_get_bounded(url, entry->token, &buf, PAGE_TRANSFER_LIMIT, 5, 22, page_cancelled, entry);
        if (code == 200 && buf.data && buf.len > 0) {
            data = (unsigned char *)buf.data;
            len = buf.len;
            buf.data = NULL;
            buf.len = 0;
        } else {
            entry->failed = page_http_error(code);
        }
        membuf_free(&buf);
    } else {
        entry->failed = PAGE_ERROR_OTHER;
    }

completed:
    if (data && !page_cancelled(entry)) {
        SDL_LockMutex(pageDecodeLock);
        if (!page_cancelled(entry)) entry->surface = page_decode(data, len, IMG_MAX_W, entry->maxHeight);
        SDL_UnlockMutex(pageDecodeLock);
        if (!entry->surface) entry->failed = entry->fromOffline ? PAGE_ERROR_SAVED_IMAGE : PAGE_ERROR_IMAGE;
    }
    free(data);
    SDL_AtomicSet(&entry->ready, 1);
    return 0;
}

static PageCacheEntry *page_cache_slot_for(const char *bookId, const char *baseUrl, int page) {
    PageCacheEntry *existing = page_cache_find(bookId, baseUrl, page);
    PageCacheEntry *empty = NULL;
    PageCacheEntry *victim = NULL;
    Uint32 oldest = 0xffffffffu;
    if (existing) return existing;
    for (int i = 0; i < PAGE_CACHE_MAX; i++) {
        PageCacheEntry *e = &g_page_cache[i];
        if (!e->bookId[0]) {
            empty = e;
            break;
        }
        if (!e->thread && e->lastUsed < oldest) {
            if (page_cache_matches(e, curBookId, pageBase, curPage)) continue;
            oldest = e->lastUsed;
            victim = e;
        }
    }
    if (empty) return empty;
    if (victim) {
        page_cache_reset_entry(victim);
        return victim;
    }
    return NULL;
}

static void page_cache_request(int page) {
    if (g_reader_source == READER_SRC_DOC) return;
    if (page < 1 || page > pageCount || !curBookId[0] || !pageBase[0]) return;
    PageCacheEntry *e = page_cache_find(curBookId, pageBase, page);
    if (e && (e->thread || e->tex || e->failed || (e->deferred && page != curPage))) {
        if (e) e->lastUsed = SDL_GetTicks();
        return;
    }
    int active = 0;
    for (int i = 0; i < PAGE_CACHE_MAX; i++) active += g_page_cache[i].thread != NULL;
    if (active >= 2) return;
    if (!e) e = page_cache_slot_for(curBookId, pageBase, page);
    if (!e) return;
    snprintf(e->bookId, sizeof(e->bookId), "%s", curBookId);
    snprintf(e->baseUrl, sizeof(e->baseUrl), "%s", pageBase);
    e->localPath[0] = '\0';
    e->cbzName[0] = '\0';
    e->cbzMethod = 0;
    e->cbzCompSize = 0;
    e->cbzUncompSize = 0;
    e->cbzLocalHeaderOffset = 0;
    if (g_reader_source == READER_SRC_LOCAL && page >= 1 && page <= localPageN) {
        snprintf(e->localPath, sizeof(e->localPath), "%s", localPagePaths[page - 1]);
    } else if (g_reader_source == READER_SRC_CBZ && page >= 1 && page <= localCbzPageN) {
        const CbzPageEntry *src = &localCbzPages[page - 1];
        snprintf(e->localPath, sizeof(e->localPath), "%s", localCbzPath);
        snprintf(e->cbzName, sizeof(e->cbzName), "%s", src->name);
        e->cbzMethod = src->method;
        e->cbzCompSize = src->compSize;
        e->cbzUncompSize = src->uncompSize;
        e->cbzLocalHeaderOffset = src->localHeaderOffset;
    }
    snprintf(e->token, sizeof(e->token), "%s", g_token ? g_token : "");
    e->page = page;
    e->source = g_reader_source;
    e->offlineMode = g_offline_mode || g_reader_source == READER_SRC_OFFLINE;
    e->fromOffline = 0;
    e->deferred = 0;
    if (!pageDecodeLock) { e->failed = PAGE_ERROR_OTHER; return; }
    e->maxHeight = reader_max_tex_h();
    SDL_AtomicSet(&e->cancel, 0);
    SDL_AtomicSet(&e->ready, 0);
    e->lastUsed = SDL_GetTicks();
    e->thread = SDL_CreateThread(page_download_thread, "page", e);
    if (!e->thread) e->failed = PAGE_ERROR_OTHER;
}

static void page_cache_cancel_obsolete(int all) {
    for (int i = 0; i < PAGE_CACHE_MAX; i++) {
        PageCacheEntry *e = &g_page_cache[i];
        if (e->thread && (all || g_reader_source == READER_SRC_DOC ||
            !page_cache_matches(e, curBookId, pageBase, e->page) ||
            e->page < curPage - 1 || (int64_t)e->page > (int64_t)curPage + 1)) SDL_AtomicSet(&e->cancel, 1);
    }
}

static int page_cache_make_room(PageCacheEntry *next, size_t bytes) {
    if (bytes > PAGE_TEXTURE_BUDGET) return 0;
    for (;;) {
        size_t total = bytes;
        PageCacheEntry *victim = NULL;
        for (int i = 0; i < PAGE_CACHE_MAX; i++) {
            PageCacheEntry *e = &g_page_cache[i];
            total += e->textureBytes;
            if (e == next || !e->tex || e->tex == pageTex ||
                page_cache_matches(e, curBookId, pageBase, curPage)) continue;
            if (next->page != curPage && page_cache_matches(e, curBookId, pageBase, e->page) &&
                (int64_t)e->page == (int64_t)curPage + 1) continue;
            if (!victim || e->lastUsed < victim->lastUsed) victim = e;
        }
        if (total <= PAGE_TEXTURE_BUDGET) return 1;
        if (!victim) return 0;
        page_cache_reset_entry(victim);
    }
}

static void page_cache_pump(int visible) {
    PageCacheEntry *current = visible ? page_cache_current() : NULL;
    for (int i = -1; i < PAGE_CACHE_MAX; i++) {
        PageCacheEntry *e = i < 0 ? current : &g_page_cache[i];
        if (!e || (i >= 0 && e == current) || !e->thread || !SDL_AtomicGet(&e->ready)) continue;
        SDL_WaitThread(e->thread, NULL);
        e->thread = NULL;
        SDL_AtomicSet(&e->ready, 0);
        e->retrying = 0;
        if (page_cancelled(e) || !visible) { page_cache_reset_entry(e); continue; }
        if (!e->surface) continue;
        size_t bytes = (size_t)e->surface->w * e->surface->h * 4;
        int room = page_cache_make_room(e, bytes);
        if (room) e->tex = SDL_CreateTextureFromSurface(gRen, e->surface);
        SDL_FreeSurface(e->surface);
        e->surface = NULL;
        if (e->tex) {
            e->textureBytes = bytes;
            SDL_SetTextureScaleMode(e->tex, SDL_ScaleModeLinear);
        } else if (!room && e != current) e->deferred = 1;
        else e->failed = e->fromOffline ? PAGE_ERROR_SAVED_IMAGE : PAGE_ERROR_IMAGE;
        break;
    }
}

static int page_cache_apply_current(void) {
    if (g_reader_source == READER_SRC_DOC) return doc_render_current_page();
    PageCacheEntry *e = page_cache_current();
    if (!e || !e->tex) return 0;
    e->lastUsed = SDL_GetTicks();
    if (pageTex != e->tex || pageTexPage != curPage) {
        pageTex = e->tex;
        pageTexPage = curPage;
        store_continue_restore(curBookId);
        if (reader_pending_view_reset) {
            reader_pending_view_reset = 0;
            reader_reset_view();
        }
        reader_mark_visible();
        reader_start_next_prompt();
    }
    return 1;
}

static int page_cache_current_failed(void) {
    if (g_reader_source == READER_SRC_DOC) return g_doc_failed_page;
    PageCacheEntry *e = page_cache_current();
    return e && !e->thread && e->failed && !e->tex;
}

static int page_cache_current_loading(void) {
    if (g_reader_source == READER_SRC_DOC) return 0;
    PageCacheEntry *e = page_cache_current();
    return e && e->thread;
}

static int reader_can_retry_page(void) {
    return g_reader_source == READER_SRC_REMOTE && !g_offline_mode &&
           (!pageTex || pageTexPage != curPage) && page_cache_current_failed();
}

static int reader_retry_page(void) {
    if (g_reader_source == READER_SRC_REMOTE) {
        PageCacheEntry *active = page_cache_current();
        if (active && active->thread && active->retrying) return 1;
    }
    if (!reader_can_retry_page()) return 0;
    PageCacheEntry *e = page_cache_current();
    if (e->failed == PAGE_ERROR_SAVED_IMAGE) e->skipOffline = 1;
    e->failed = PAGE_OK;
    page_cache_request(curPage);
    e->retrying = e->thread != NULL;
    return 1;
}

static const char *page_error_title(PageError error) {
    switch (error) {
        case PAGE_ERROR_SERVER: return "Servidor indisponivel";
        case PAGE_ERROR_CONNECTION: return "Sem resposta do servidor";
        case PAGE_ERROR_ACCESS: return "Acesso a pagina negado";
        case PAGE_ERROR_MISSING: return "Pagina nao encontrada";
        case PAGE_ERROR_LIMIT: return "Servidor ocupado";
        case PAGE_ERROR_STORAGE: return "Nao consegui salvar os dados";
        case PAGE_ERROR_IMAGE: return "Imagem invalida";
        case PAGE_ERROR_SAVED_IMAGE: return "Imagem salva invalida";
        default: return "Nao consegui carregar a pagina";
    }
}

static const char *page_error_hint(PageError error) {
    switch (error) {
        case PAGE_ERROR_SERVER: return "O Meruem nao conseguiu enviar esta pagina.";
        case PAGE_ERROR_CONNECTION: return "Confira a internet e tente novamente.";
        case PAGE_ERROR_ACCESS: return "Confira sua sessao e acesso em Conta.";
        case PAGE_ERROR_LIMIT: return "Aguarde um pouco e tente novamente.";
        case PAGE_ERROR_STORAGE: return "Confira se ha espaco livre no SD.";
        case PAGE_ERROR_SAVED_IMAGE: return "Tente buscar a pagina online.";
        default: return "Voce pode tentar de novo ou mudar de pagina.";
    }
}

static void page_cache_prefetch_around(void) {
    if (g_reader_source == READER_SRC_DOC) return;
    page_cache_cancel_obsolete(0);
    page_cache_request(curPage);
    PageCacheEntry *current = page_cache_current();
    if (!current || !current->tex) return;
    if (curPage < pageCount) page_cache_request(curPage + 1);
    if (curPage > 1) page_cache_request(curPage - 1);
}

static void page_cache_clear(void) {
    page_cache_cancel_obsolete(1);
    for (int i = 0; i < PAGE_CACHE_MAX; i++) {
        if (g_page_cache[i].thread) {
            SDL_WaitThread(g_page_cache[i].thread, NULL);
            g_page_cache[i].thread = NULL;
        }
        page_cache_reset_entry(&g_page_cache[i]);
    }
    pageTex = NULL;
    pageTexPage = 0;
}

static void page_cache_clear_book(const char *bookId) {
    if (!bookId || !bookId[0]) return;
    for (int i = 0; i < PAGE_CACHE_MAX; i++) {
        PageCacheEntry *e = &g_page_cache[i];
        if (!e->bookId[0] || strcmp(e->bookId, bookId) != 0) continue;
        if (e->thread) { SDL_AtomicSet(&e->cancel, 1); continue; }
        page_cache_reset_entry(e);
    }
}

static void page_cache_invalidate_saved_failure(const char *bookId) {
    for (int i = 0; i < PAGE_CACHE_MAX; i++) {
        PageCacheEntry *entry = &g_page_cache[i];
        if (entry->thread || !entry->failed || strcmp(entry->bookId,bookId)) continue;
        page_cache_reset_entry(entry);
    }
}

static void cover_cache_clear(void) {
    for (int i = 0; i < COVER_CACHE_MAX; i++) SDL_AtomicSet(&g_cover_cache[i].cancel, 1);
    for (int i = 0; i < COVER_CACHE_MAX; i++) {
        if (g_cover_cache[i].thread) {
            SDL_WaitThread(g_cover_cache[i].thread, NULL);
            g_cover_cache[i].thread = NULL;
        }
        if (g_cover_cache[i].tex) SDL_DestroyTexture(g_cover_cache[i].tex);
        if (g_cover_cache[i].surface) SDL_FreeSurface(g_cover_cache[i].surface);
        g_cover_cache[i].tex = NULL;
        g_cover_cache[i].surface = NULL;
        SDL_AtomicSet(&g_cover_cache[i].ready, 0);
        g_cover_cache[i].failed = 0;
        g_cover_cache[i].id[0] = '\0';
        g_cover_cache[i].url[0] = '\0';
        g_cover_cache[i].token[0] = '\0';
    }
}

static void cover_cache_cancel_pending(void) {
    for (int i = 0; i < COVER_CACHE_MAX; i++)
        if (g_cover_cache[i].thread) SDL_AtomicSet(&g_cover_cache[i].cancel, 1);
}

static int cover_cancelled(void *arg) {
    return SDL_AtomicGet(&((CoverCacheEntry *)arg)->cancel);
}

static int cover_download_thread(void *arg) {
    CoverCacheEntry *entry = (CoverCacheEntry *)arg;
    struct membuf buf = {0};
    long code = net_get_bounded(entry->url, entry->token, &buf, 2u * 1024u * 1024u, 5, 12, cover_cancelled, entry);
    if (code == 200 && buf.data && buf.len > 0 && !cover_cancelled(entry) && pageDecodeLock) {
        uint32_t w, h;
        if (page_image_size((unsigned char *)buf.data, buf.len, &w, &h) &&
            w <= 2048 && h <= 4096 && (uint64_t)w * h <= 4u * 1024u * 1024u) {
            SDL_LockMutex(pageDecodeLock);
            if (!cover_cancelled(entry))
                entry->surface = page_decode((unsigned char *)buf.data, buf.len, 320, 480);
            SDL_UnlockMutex(pageDecodeLock);
        }
    }
    entry->failed = !entry->surface;
    membuf_free(&buf);
    SDL_AtomicSet(&entry->ready, 1);
    return 0;
}

static void cover_cache_pump(void) {
    for (int i = 0; i < COVER_CACHE_MAX; i++) {
        CoverCacheEntry *e = &g_cover_cache[i];
        if (!e->thread || !SDL_AtomicGet(&e->ready)) continue;
        if (e->thread) {
            SDL_WaitThread(e->thread, NULL);
            e->thread = NULL;
        }
        SDL_AtomicSet(&e->ready, 0);
        if (cover_cancelled(e)) {
            if (e->surface) SDL_FreeSurface(e->surface);
            memset(e, 0, sizeof(*e));
            continue;
        }
        if (e->surface) {
            e->tex = SDL_CreateTextureFromSurface(gRen, e->surface);
            if (e->tex) SDL_SetTextureScaleMode(e->tex, SDL_ScaleModeLinear);
            SDL_FreeSurface(e->surface);
            e->surface = NULL;
            if (!e->tex) e->failed = 1;
            if (e->failed) e->failedAt = SDL_GetTicks();
            break;
        }
        if (e->failed) e->failedAt = SDL_GetTicks();
    }
}

static SDL_Texture *cover_texture_for_key(const char *id, const char *cover, int start) {
    int empty = -1;
    int victim = -1;
    int active = 0;
    if (g_offline_mode) return NULL;
    if (!id[0] || !cover[0]) return NULL;
    char url[640];
    const char *base = !strncmp(cover, "http://", 7) || !strncmp(cover, "https://", 8) ? "" : g_server;
    int size = snprintf(url, sizeof(url), "%s%s", base, cover);
    if (size < 1 || size >= (int)sizeof(url)) return NULL;
    for (int i = 0; i < COVER_CACHE_MAX; i++) {
        CoverCacheEntry *e = &g_cover_cache[i];
        active += e->thread != NULL;
        if (e->id[0] && !strcmp(e->url, url)) {
            e->wanted = 1;
            e->used = ++g_cover_clock;
            if (!start || e->thread || !e->failed || SDL_GetTicks() - e->failedAt < 20000) return e->tex;
            // A transient failure can be retried, without looping every frame.
            e->id[0] = '\0';
            empty = i;
        }
        if (empty < 0 && !e->id[0]) empty = i;
        if (!e->thread && !e->wanted && (victim < 0 || e->used < g_cover_cache[victim].used)) victim = i;
    }
    if (!start || g_cover_started_this_frame >= COVER_STARTS_PER_FRAME || active >= COVER_WORKERS_MAX) return NULL;
    if (empty < 0) {
        if (victim < 0) return NULL;
        empty = victim;
        if (g_cover_cache[empty].tex) SDL_DestroyTexture(g_cover_cache[empty].tex);
    }
    memset(&g_cover_cache[empty], 0, sizeof(g_cover_cache[empty]));
    g_cover_started_this_frame++;
    g_cover_cache[empty].wanted = 1;
    g_cover_cache[empty].used = ++g_cover_clock;
    snprintf(g_cover_cache[empty].id, sizeof(g_cover_cache[empty].id), "%s", id);
    snprintf(g_cover_cache[empty].url, sizeof(g_cover_cache[empty].url), "%s", url);
    snprintf(g_cover_cache[empty].token, sizeof(g_cover_cache[empty].token), "%s", g_token ? g_token : "");
    SDL_AtomicSet(&g_cover_cache[empty].cancel, 0);
    g_cover_cache[empty].thread = SDL_CreateThread(cover_download_thread, "cover", &g_cover_cache[empty]);
    if (!g_cover_cache[empty].thread) {
        g_cover_cache[empty].failed = 1;
        g_cover_cache[empty].failedAt = SDL_GetTicks();
    }
    return NULL;
}

static SDL_Texture *series_cover_texture(cJSON *series, int start) {
    return cover_texture_for_key(json_str(series, "id", ""), json_str(series, "cover", ""), start);
}

static void cover_priority_begin(void) {
    g_cover_started_this_frame = 0;
    for (int i = 0; i < COVER_CACHE_MAX; i++) g_cover_cache[i].wanted = 0;
}

static void cover_priority_end(void) {
    for (int i = 0; i < COVER_CACHE_MAX; i++) {
        CoverCacheEntry *e = &g_cover_cache[i];
        if (e->thread && !e->wanted) SDL_AtomicSet(&e->cancel, 1);
    }
}

// ---------------- teclado / login ----------------
static int prompt_text(const char *guide, char *out, size_t cap, int password) {
    SwkbdConfig kbd;
    if (R_FAILED(swkbdCreate(&kbd, 0))) return -1;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetGuideText(&kbd, guide);
    swkbdConfigSetStringLenMax(&kbd, (u32)(cap - 1));
    if (password) swkbdConfigSetPasswordFlag(&kbd, 1);
    out[0] = '\0';
    Result rc = swkbdShow(&kbd, out, cap);
    swkbdClose(&kbd);
    if (R_FAILED(rc)) return -1;
    return out[0] ? 0 : -2;
}

static void draw_modal_box(const char *title, const char *l1, const char *l2,
                           const char *l3, SDL_Color accent, const char *hint) {
    int w = LW() - 64;
    int h = 390;
    int x, y;
    if (w > 640) w = 640;
    x = (LW() - w) / 2;
    y = (LH() - h) / 2 - 24;
    if (y < 86) y = 86;

    begin_frame();
    draw_background();
    SDL_SetRenderDrawColor(gRen, 8, 10, 17, 150);
    SDL_Rect shade = { 0, 0, LW(), LH() };
    SDL_RenderFillRect(gRen, &shade);

    SDL_SetRenderDrawColor(gRen, 10, 13, 22, 210);
    SDL_Rect shadow = { x + 6, y + 8, w, h };
    SDL_RenderFillRect(gRen, &shadow);

    SDL_SetRenderDrawColor(gRen, 20, 27, 42, 246);
    SDL_Rect box = { x, y, w, h };
    SDL_RenderFillRect(gRen, &box);
    SDL_SetRenderDrawColor(gRen, accent.r, accent.g, accent.b, 255);
    SDL_RenderDrawRect(gRen, &box);
    SDL_Rect stripe = { x, y, w, 7 };
    SDL_RenderFillRect(gRen, &stripe);

    text_draw_fit(gRen, title ? title : "Meruem", x + 28, y + 34, w - 56, COL_HEAD, 1);
    if (l1) text_draw_fit(gRen, l1, x + 28, y + 110, w - 56, COL_SEL, 0);
    if (l2) text_draw_fit(gRen, l2, x + 28, y + 154, w - 56, COL_SOFT, 0);
    if (l3) text_draw_fit(gRen, l3, x + 28, y + 204, w - 56, COL_TEXT, 0);
    if (hint) {
        SDL_SetRenderDrawColor(gRen, 12, 16, 27, 220);
        SDL_Rect hint_box = { x + 20, y + h - 74, w - 40, 46 };
        SDL_RenderFillRect(gRen, &hint_box);
        SDL_SetRenderDrawColor(gRen, 50, 64, 90, 255);
        SDL_RenderDrawRect(gRen, &hint_box);
        text_draw_fit(gRen, hint, hint_box.x + 16, hint_box.y + 11, hint_box.w - 32, COL_DIM, 0);
    }
    end_frame();
}

static int modal_wait_loop(const char *title, const char *l1, const char *l2,
                           const char *l3, SDL_Color accent, const char *hint,
                           int allow_cancel) {
    SDL_Event e;
    Uint32 shown_at = SDL_GetTicks();
    while (appletMainLoop()) {
        while (SDL_PollEvent(&e)) {
            int input_ready = (SDL_GetTicks() - shown_at) > 650;
            if (e.type == SDL_QUIT) return 0;
            if (!input_ready) continue;
            if (e.type == SDL_FINGERUP) return 1;
            if (e.type == SDL_JOYBUTTONDOWN) {
                if (allow_cancel && (e.jbutton.button == JOY_PLUS || e.jbutton.button == JOY_B)) return 0;
                if (!allow_cancel && e.jbutton.button == JOY_PLUS) return 0;
                if (e.jbutton.button == JOY_A) return 1;
            }
        }
        draw_modal_box(title, l1, l2, l3, accent, hint);
        SDL_Delay(16);
    }
    return 0;
}

// mensagem; A ou toque = continuar(1), + = sair(0)
static int message_screen(const char *l1, const char *l2) {
    SDL_Color red = { 220, 72, 72, 255 };
    return modal_wait_loop("Meruem", l1, l2, NULL, red, "Toque ou A = continuar    + = sair", 0);
}
static int success_screen(const char *l1, const char *l2) {
    SDL_Color green = { 78, 190, 132, 255 };
    return modal_wait_loop("Meruem", l1, l2, NULL, green, "Toque ou A = continuar", 0);
}
static int update_success_screen(const char *l1, const char *l2, const char *l3) {
    SDL_Color green = { 78, 190, 132, 255 };
    return modal_wait_loop("Atualizacao Meruem", l1, l2, l3, green, "Toque ou A = continuar", 0);
}
static int info_screen(const char *l1, const char *l2) {
    SDL_Color blue = { 96, 154, 232, 255 };
    return modal_wait_loop("Meruem", l1, l2, NULL, blue, "Toque ou A = continuar", 0);
}
// A/toque = sim; B/+ = nao
static int confirm_screen(const char *l1, const char *l2, const char *l3) {
    SDL_Color gold = { 238, 187, 92, 255 };
    return modal_wait_loop("Atualizacao Meruem", l1, l2, l3, gold, "A/toque = atualizar    B/+ = depois", 1);
}

static int offline_job_cancelled(void *arg) {
    return SDL_AtomicGet(&((DownloadJob *)arg)->cancel);
}

static int download_image_is_readable(DownloadJob *job, const unsigned char *data, size_t len) {
    if (!data || !pageDecodeLock || offline_job_cancelled(job)) return 0;
    SDL_LockMutex(pageDecodeLock);
    SDL_Surface *surface = offline_job_cancelled(job) ? NULL : page_decode(data,len,IMG_MAX_W,16384);
    SDL_UnlockMutex(pageDecodeLock);
    if (!surface) return 0;
    SDL_FreeSurface(surface);
    return 1;
}

static int download_one_page(DownloadJob *job, const DownloadChapter *ch, int page) {
    char path[320], tmp[328], url[600];
    offline_page_path(ch->bookId, page, path, sizeof(path));
    struct stat existing;
    int had_file = stat(path,&existing) == 0 && S_ISREG(existing.st_mode);
    if (had_file && existing.st_size > 0) {
        unsigned char *bytes = NULL;
        size_t len = 0;
        int valid = read_file_bytes(path,&bytes,&len) && download_image_is_readable(job,bytes,len);
        free(bytes);
        if (valid) return DOWNLOAD_SAVED;
        if (offline_job_cancelled(job)) return DOWNLOAD_STOP;
    }
    if (page == 1 && !offline_ensure_dirs(ch->bookId)) {
        SDL_AtomicSet(&job->error, PAGE_ERROR_STORAGE);
        return DOWNLOAD_STOP;
    }
    snprintf(tmp, sizeof(tmp), "%s.part", path);
    snprintf(url, sizeof(url), "%s%d", ch->base, page);
    struct membuf body = {0};
    long rc = net_get_bounded(url, job->token, &body, PAGE_TRANSFER_LIMIT, 5, 20, offline_job_cancelled, job);
    if (rc == 200 && download_image_is_readable(job,(const unsigned char *)body.data,body.len) &&
        !offline_job_cancelled(job)) {
        FILE *f = fopen(tmp, "wb");
        int wrote = f && fwrite(body.data, 1, body.len, f) == body.len;
        int closed = f && fclose(f) == 0;
        int ok = 0;
        if (wrote && closed && !offline_job_cancelled(job)) {
            ok = rename(tmp, path) == 0;
            // FAT may reject replacing the known-bad file. Never remove a valid page.
            if (!ok && had_file && !offline_job_cancelled(job) && remove(path) == 0)
                ok = rename(tmp, path) == 0;
        }
        membuf_free(&body);
        if (ok) return DOWNLOAD_SAVED;
        remove(tmp);
        if (offline_job_cancelled(job)) return DOWNLOAD_STOP;
        SDL_AtomicSet(&job->error, PAGE_ERROR_STORAGE);
        return DOWNLOAD_STOP;
    }
    membuf_free(&body);
    if (offline_job_cancelled(job)) return DOWNLOAD_STOP;
    SDL_AtomicSet(&job->error, page_http_error(rc));
    if (rc == 401 || rc == 403 || rc == 429) return DOWNLOAD_STOP;
    if ((rc < 0 && rc != -(long)CURLE_WRITE_ERROR) || rc >= 500) return DOWNLOAD_RETRY;
    return DOWNLOAD_FAILED;
}

static int offline_job_worker(void *arg) {
    DownloadJob *job = arg;
    download_job_run(job, download_one_page);
    SDL_AtomicSet(&job->ready, 1);
    return 0;
}

static int start_offline_download(const DownloadJob *task) {
    if (!task->chapters || downloadJob.thread || !g_token || g_offline_mode) return 0;
    downloadJob = *task;
    for (int i = 0; i < task->count; i++) task->chapters[i].saved = 0;
    snprintf(downloadJob.token, sizeof(downloadJob.token), "%s", g_token);
    downloadJob.thread = SDL_CreateThread(offline_job_worker, "offline", &downloadJob);
    if (!downloadJob.thread) { memset(&downloadJob, 0, sizeof(downloadJob)); return 0; }
    downloadStatus[0] = '\0';
    return 1;
}

static int queue_offline_download(DownloadChapter *chapters, int count, int total, int whole_series) {
    if (!chapters || count < 1 || total < 1 || !g_token || g_offline_mode) return 0;
    DownloadJob task = {.chapters=chapters, .count=count, .total=total, .whole_series=whole_series};
    snprintf(task.series, sizeof(task.series), "%s", curSeriesId);
    snprintf(task.title, sizeof(task.title), "%s", curSeriesTitle);
    snprintf(task.cover, sizeof(task.cover), "%s", curSeriesCover);
    if (!downloadJob.thread && !downloadPaused.chapters && !downloadPendingCount) return start_offline_download(&task);
    if (downloadPendingCount == (int)(sizeof(downloadPending)/sizeof(*downloadPending))) return 0;
    downloadPending[downloadPendingCount++] = task;
    return 1;
}

static int start_pending_download(void) {
    if (!downloadPendingCount || !start_offline_download(&downloadPending[0])) return 0;
    downloadPendingCount--;
    for (int i = 0; i < downloadPendingCount; i++) downloadPending[i] = downloadPending[i+1];
    memset(&downloadPending[downloadPendingCount], 0, sizeof(downloadPending[0]));
    return 1;
}

static void download_control(void) {
    if (downloadJob.thread) SDL_AtomicSet(&downloadJob.cancel, 1);
    else if (downloadPaused.chapters) {
        if (start_offline_download(&downloadPaused)) memset(&downloadPaused, 0, sizeof(downloadPaused));
        else snprintf(downloadStatus, sizeof(downloadStatus), "Nao consegui retomar. Confira a conexao.");
    } else if (downloadPendingCount && !start_pending_download()) {
        snprintf(downloadStatus, sizeof(downloadStatus), "Nao consegui iniciar. Confira a conexao.");
    }
}

static int tick_download_job(int shutdown) {
    if (!downloadJob.chapters || !SDL_AtomicGet(&downloadJob.ready)) return 0;
    if (downloadJob.thread) SDL_WaitThread(downloadJob.thread, NULL);
    int saved = SDL_AtomicGet(&downloadJob.saved);
    int complete = saved >= downloadJob.total;
    int paused = SDL_AtomicGet(&downloadJob.cancel);
    for (int i = 0; i < downloadJob.count; i++) {
        const DownloadChapter *ch = &downloadJob.chapters[i];
        offline_count_invalidate(ch->bookId);
        if (!ch->saved) continue;
        if (!shutdown) page_cache_invalidate_saved_failure(ch->bookId);
        store_register_download(ch->bookId, downloadJob.series, downloadJob.title, ch->label,
                                ch->base, downloadJob.cover, ch->pages);
    }
    if (saved > 0 && downloadJob.series[0]) {
        int state = complete && downloadJob.whole_series ? 2 : store_get_series_offline(downloadJob.series);
        store_set_series_offline(downloadJob.series, state > 0 ? state : 1);
    }
    if (downloadDiscardCurrent) snprintf(downloadStatus, sizeof(downloadStatus), "Fila limpa. Arquivos salvos mantidos.");
    else if (paused && !complete) snprintf(downloadStatus, sizeof(downloadStatus), "Pausado. Use Retomar ou R.");
    else if (complete) snprintf(downloadStatus, sizeof(downloadStatus), "Download pronto para ler offline.");
    else snprintf(downloadStatus, sizeof(downloadStatus), "%s. Retome as paginas que faltam.",
                  page_error_title((PageError)SDL_AtomicGet(&downloadJob.error)));
    if (!complete && !shutdown && !downloadDiscardCurrent) {
        downloadPaused = (DownloadJob){.chapters=downloadJob.chapters, .count=downloadJob.count,
            .total=downloadJob.total, .whole_series=downloadJob.whole_series};
        snprintf(downloadPaused.series,sizeof(downloadPaused.series),"%s",downloadJob.series);
        snprintf(downloadPaused.title,sizeof(downloadPaused.title),"%s",downloadJob.title);
        snprintf(downloadPaused.cover,sizeof(downloadPaused.cover),"%s",downloadJob.cover);
    } else free(downloadJob.chapters);
    memset(&downloadJob, 0, sizeof(downloadJob));
    downloadDiscardCurrent = 0;
    store_flush();
    if (shutdown) return 1;
    chap_download_status_changed();
    offlineRefreshPending = 1;
    if (complete && downloadPendingCount && !start_pending_download())
        snprintf(downloadStatus,sizeof(downloadStatus),"Proximo aguardando. Use Iniciar proximo ou R.");
    return 1;
}

static int tick_download_progress(void) {
    if (!downloadJob.thread) return 0;
    static Uint32 last = 0;
    Uint32 now = SDL_GetTicks();
    if (now - last < 250) return 0;
    last = now;
    return screen == SC_OFFLINE;
}

static void discard_pending_downloads(void) {
    free(downloadPaused.chapters);
    memset(&downloadPaused,0,sizeof(downloadPaused));
    for (int i = 0; i < downloadPendingCount; i++) free(downloadPending[i].chapters);
    memset(downloadPending,0,sizeof(downloadPending));
    downloadPendingCount = 0;
}

static void wait_download_cancel(void) {
    if (downloadJob.thread) {
        SDL_AtomicSet(&downloadJob.cancel, 1);
        SDL_WaitThread(downloadJob.thread, NULL);
        downloadJob.thread = NULL;
        tick_download_job(1);
    }
    discard_pending_downloads();
    downloadStatus[0] = '\0';
}

static int offline_queue_present(void) {
    return downloadJob.thread || downloadPaused.chapters || downloadPendingCount;
}

static int download_is_queued(const char *id) {
    if (!id || !*id) return 0;
    const DownloadJob *jobs[] = {&downloadJob, &downloadPaused, &downloadPending[0], &downloadPending[1]};
    for (size_t j = 0; j < sizeof(jobs)/sizeof(*jobs); j++)
        for (int i = 0; i < jobs[j]->count; i++)
            if (!strcmp(id, jobs[j]->chapters[i].bookId)) return 1;
    return 0;
}

static void confirm_clear_download_queue(void) {
    if (!offline_queue_present()) return;
    if (apps_prompt("Limpar fila de downloads?", "As paginas ja salvas ficam no SD.",
                    "Os pedidos pendentes e a transferencia atual serao interrompidos.", "Limpar fila")) {
        discard_pending_downloads();
        if (downloadJob.thread) {
            downloadDiscardCurrent = 1;
            SDL_AtomicSet(&downloadJob.cancel,1);
        } else snprintf(downloadStatus, sizeof(downloadStatus), "Fila limpa. Arquivos salvos mantidos.");
    }
}

static int download_request_allowed(void) {
    if (downloadDiscardCurrent) {
        info_screen("A fila esta sendo limpa.", "Tente novamente em instantes.");
        return 0;
    }
    if (downloadPendingCount == (int)(sizeof(downloadPending)/sizeof(*downloadPending))) {
        info_screen("A fila de downloads esta cheia.", "Veja os downloads na area Baixados.");
        return 0;
    }
    if (g_offline_mode || !g_token) {
        info_screen("Download precisa de internet.", "O que ja esta no SD continua disponivel.");
        return 0;
    }
    return 1;
}

static void offline_download_current_chapter(void) {
    if (g_reader_source != READER_SRC_REMOTE || !download_request_allowed()) return;
    if (!curBookId[0] || !pageBase[0] || pageCount < 1 || pageCount > 1000000) {
        message_screen("Nao consegui identificar o capitulo.", "Abra o capitulo novamente.");
        return;
    }
    if (download_is_queued(curBookId)) {
        info_screen("Este capitulo ja esta na fila.", "Use Baixados para acompanhar ou retomar.");
        return;
    }
    int existing = offline_count_pages(curBookId, pageCount);
    char line[120];
    snprintf(line, sizeof(line), "%d/%d no SD. O app confere os arquivos e baixa apenas o necessario.", existing, pageCount);
    if (apps_prompt("Baixar capitulo offline?", curChapLabel, line, "Baixar em segundo plano")) {
        DownloadChapter *ch = calloc(1,sizeof(*ch));
        if (ch) {
            snprintf(ch->base, sizeof(ch->base), "%s", pageBase);
            snprintf(ch->bookId, sizeof(ch->bookId), "%s", curBookId);
            snprintf(ch->label, sizeof(ch->label), "%s", curChapLabel);
            ch->pages = pageCount;
        }
        if (!queue_offline_download(ch,1,pageCount,0)) {
            free(ch);
            message_screen("Nao consegui iniciar o download.", "Tente novamente.");
        }
    }
    reader_show_overlay();
}

static void offline_download_all_chapters(void) {
    if (areaIdx == AREA_BOOKS || !download_request_allowed()) return;
    if (!g_ser || chapCount <= 0) { info_screen("Nenhum capitulo para baixar.", NULL); return; }
    if ((downloadJob.thread && !strcmp(downloadJob.series,curSeriesId)) ||
        (downloadPaused.chapters && !strcmp(downloadPaused.series,curSeriesId))) {
        info_screen("Esta obra ja tem um download na fila.", "Veja o andamento em Baixados.");
        return;
    }
    DownloadChapter *chaps = calloc((size_t)chapCount,sizeof(*chaps));
    if (!chaps) { message_screen("Sem memoria para preparar o download.", NULL); return; }
    int n=0, total=0;
    for (int i=0;i<chapCount;i++) {
        cJSON *c = chap_at_raw(i);
        const char *base = json_str(c,"pageBase","");
        const char *id = json_str(c,"id","");
        int pages = json_int(c,"pages",0);
        if (!base[0] || !id[0] || pages <= 0 || download_is_queued(id)) continue;
        if (pages > 1000000 - total) {
            free(chaps);
            message_screen("Serie grande demais para baixar de uma vez.", "Baixe por capitulo.");
            return;
        }
        int size = snprintf(chaps[n].base,sizeof(chaps[n].base),"%s%s",g_server,base);
        if (size < 1 || size >= (int)sizeof(chaps[n].base) || strlen(id) >= sizeof(chaps[n].bookId)) continue;
        snprintf(chaps[n].bookId,sizeof(chaps[n].bookId),"%s",id);
        snprintf(chaps[n].label,sizeof(chaps[n].label),"#%s",chap_num(c));
        chaps[n++].pages = pages;
        total += pages;
    }
    if (!n) { free(chaps); info_screen("Nenhum capitulo disponivel para baixar.", NULL); return; }
    char detail[120];
    snprintf(detail,sizeof(detail),"%d capitulos, %d paginas. O que ja esta no SD sera mantido.",n,total);
    if (!apps_prompt("Baixar serie offline?",curSeriesTitle,detail,"Baixar em segundo plano")) {
        free(chaps);
        return;
    }
    if (!queue_offline_download(chaps,n,total,n==chapCount)) {
        free(chaps);
        message_screen("Nao consegui iniciar o download.", "Tente novamente.");
    }
}

struct apps_progress_state { Uint32 last_frame; Btn cancel; enum other_app_phase phase; };

static int apps_download_progress(enum other_app_phase phase, uint32_t done, uint32_t total, void *userdata) {
    struct apps_progress_state *state = userdata;
    SDL_Event e;
    if (!appletMainLoop()) return 1;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) return 1;
        if (e.type == SDL_JOYBUTTONDOWN && (e.jbutton.button == JOY_B || e.jbutton.button == JOY_PLUS)) return 1;
        if (e.type == SDL_FINGERUP) {
            int lx, ly;
            screen_to_logical(e.tfinger.x, e.tfinger.y, &lx, &ly);
            if (btn_hit(state->cancel, lx, ly)) return 1;
        }
    }
    Uint32 now = SDL_GetTicks();
    if (phase == state->phase && now - state->last_frame < 100) return 0;
    state->last_frame = now;
    state->phase = phase;
    char line[160];
    if (phase == APP_INSTALL) snprintf(line, sizeof(line), "Instalando no SD...");
    else if (phase == APP_VERIFY) snprintf(line, sizeof(line), "Verificando integridade: %u%%",
                        total ? (unsigned)((uint64_t)done * 100 / total) : 0);
    else if (total) snprintf(line, sizeof(line), "%.1f / %.1f MB (%u%%)", done / 1048576.0, total / 1048576.0,
                        (unsigned)((uint64_t)done * 100 / total));
    else snprintf(line, sizeof(line), "Consultando a versao disponivel...");
    begin_frame();
    draw_background();
    text_draw_fit(gRen, "Nplay", 36, 100, LW() - 72, COL_HEAD, 1);
    text_draw_fit(gRen, line, 36, 170, LW() - 72, COL_TEXT, 0);
    text_draw_fit(gRen, "Ao terminar, abra pelo Homebrew Menu.", 36, 220, LW() - 72, COL_SOFT, 0);
    SDL_Rect track = { 36, 290, LW() - 72, 20 };
    SDL_SetRenderDrawColor(gRen, 40, 48, 64, 255);
    SDL_RenderFillRect(gRen, &track);
    if (total) {
        SDL_Rect fill = track;
        fill.w = (int)((uint64_t)track.w * (done > total ? total : done) / total);
        SDL_SetRenderDrawColor(gRen, 96, 154, 232, 255);
        SDL_RenderFillRect(gRen, &fill);
    }
    btn_draw(state->cancel);
    draw_footer("B/+ cancelar  |  Conferindo integridade antes de instalar");
    end_frame();
    return 0;
}

/* Explicit touch targets: touching a blank area never confirms installation. */
static int apps_prompt(const char *title, const char *line1, const char *line2,
                       const char *action) {
    SDL_Event e;
    Uint32 shown = SDL_GetTicks();
    while (appletMainLoop()) {
        Btn yes = {36, 380, LW() - 72, 54, action};
        Btn back = {36, 450, LW() - 72, 48, "Voltar"};
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) return 0;
            if (SDL_GetTicks() - shown < 400) continue;
            if (e.type == SDL_JOYBUTTONDOWN) {
                if (e.jbutton.button == JOY_B || e.jbutton.button == JOY_PLUS) return 0;
                if (e.jbutton.button == JOY_A) return 1;
            }
            if (e.type == SDL_FINGERUP) {
                int lx, ly;
                screen_to_logical(e.tfinger.x, e.tfinger.y, &lx, &ly);
                if (btn_hit(back, lx, ly)) return 0;
                if (btn_hit(yes, lx, ly)) return 1;
            }
        }
        begin_frame(); draw_background();
        text_draw_fit(gRen, title, 36, 100, LW() - 72, COL_HEAD, 1);
        text_draw_fit(gRen, line1, 36, 190, LW() - 72, COL_TEXT, 0);
        text_draw_fit(gRen, line2, 36, 264, LW() - 72, COL_SOFT, 0);
        btn_draw(yes); btn_draw(back);
        draw_footer("A confirmar    B/+ voltar"); end_frame();
        SDL_Delay(16);
    }
    return 0;
}

static void other_apps_screen(void) {
    SDL_Event e;
    struct other_app_release release = {0};
    int checked = 0;
    char err[256] = {0};
    Uint32 shown = SDL_GetTicks();
    while (appletMainLoop()) {
        Btn download = { 36, 380, LW() - 72, 54, checked ? "Baixar / atualizar Nplay" : "Baixar Nplay" };
        Btn back = { 36, 450, LW() - 72, 48, "Voltar" };
        int start = 0;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) return;
            if (SDL_GetTicks() - shown < 400) continue;
            if (e.type == SDL_JOYBUTTONDOWN) {
                if (e.jbutton.button == JOY_B || e.jbutton.button == JOY_PLUS) return;
                if (e.jbutton.button == JOY_A) start = 1;
            }
            if (e.type == SDL_FINGERUP) {
                int lx, ly;
                screen_to_logical(e.tfinger.x, e.tfinger.y, &lx, &ly);
                if (btn_hit(back, lx, ly)) return;
                if (btn_hit(download, lx, ly)) start = 1;
            }
        }
        if (start) {
            struct apps_progress_state state = {0, {36, 380, LW() - 72, 54, "Cancelar"}, APP_CHECK};
            checked = 0;
            int rc = other_app_check(&release, apps_download_progress, &state, err, sizeof(err));
            if (!rc) {
                checked = 1;
                char details[160];
                snprintf(details, sizeof(details), "Versao %s - %.1f MB. Baixar agora?", release.version, release.size / 1048576.0);
                if (apps_prompt("Baixar Nplay", details, "Sem conta Meruem. Instala em switch/Nplay/Nplay.nro.", "Baixar agora")) {
                    state.last_frame = 0;
                    rc = other_app_install(&release, apps_download_progress, &state, err, sizeof(err));
                    if (!rc) apps_prompt("Nplay instalado!", "Feche o Meruem e abra Nplay no Homebrew Menu.",
                                          "Arquivo salvo em switch/Nplay/Nplay.nro.", "Continuar");
                }
            }
            if (rc < 0) {
                apps_prompt("Nao foi possivel baixar Nplay", err, "Volte ao menu para tentar novamente.", "Continuar");
            }
            shown = SDL_GetTicks();
        }
        begin_frame();
        draw_background();
        text_draw_fit(gRen, "Outros apps do desenvolvedor", 36, 80, LW() - 72, COL_HEAD, 1);
        text_draw_fit(gRen, "Nplay", 36, 160, LW() - 72, COL_SEL, 1);
        text_draw_fit(gRen, "Seu aplicativo de entretenimento no Switch.", 36, 218, LW() - 72, COL_TEXT, 0);
        text_draw_fit(gRen, "Baixe aqui, sem login ou assinatura Meruem.", 36, 264, LW() - 72, COL_SOFT, 0);
        if (checked) {
            char line[128];
            snprintf(line, sizeof(line), "Versao disponivel: %s - %.1f MB", release.version, release.size / 1048576.0);
            text_draw_fit(gRen, line, 36, 318, LW() - 72, COL_DIM, 0);
        }
        btn_draw(download); btn_draw(back);
        draw_footer("A baixar Nplay    B voltar");
        end_frame();
        SDL_Delay(16);
    }
}

// Tela de boas-vindas / login. 6 = outros apps, sem autenticacao.
static int login_welcome_screen(int hasUser, const char *user) {
    SDL_Event e;
    Uint32 shown = SDL_GetTicks();
    while (appletMainLoop()) {
        int bw = LW() - 56;
        int bx = 28, by = 70;
        int bh = LH() - 140;
        if (bh > 800) bh = 800;
        Btn apps = { bx + 28, by + 160, bw - 56, 50, "Outros apps: baixar Nplay (sem login)" };
        Btn access = { bx + 28, by + 218, bw - 56, 50, hasUser ? "Liberar premium no celular" : "Criar conta gratis / Premium" };
        Btn qr = { bx + 28, by + 276, bw - 56, 50, "Entrar com QR no celular" };
        Btn enter = { bx + 28, by + 334, bw - 56, 50, hasUser ? "Entrar com esta conta" : "Entrar com usuario/senha" };
        Btn offline = { bx + 28, by + 392, bw - 56, 48, "Ler offline / local" };
        Btn swap  = { bx + 28, by + 450, bw - 56, 46, "Trocar conta" };

        while (SDL_PollEvent(&e)) {
            int ready = (SDL_GetTicks() - shown) > 400;
            if (e.type == SDL_QUIT) return 0;
            if (!ready) continue;
            if (e.type == SDL_FINGERUP) {
                int lx, ly;
                screen_to_logical(e.tfinger.x, e.tfinger.y, &lx, &ly);
                if (btn_hit(apps, lx, ly)) return 6;
                if (btn_hit(access, lx, ly)) return 5;
                if (btn_hit(qr, lx, ly)) return 4;
                if (btn_hit(enter, lx, ly)) return 1;
                if (btn_hit(offline, lx, ly)) return 3;
                if (hasUser && btn_hit(swap, lx, ly)) return 2;
            }
            if (e.type == SDL_JOYBUTTONDOWN) {
                if (e.jbutton.button == JOY_MINUS) return 6;
                if (e.jbutton.button == JOY_A) return 1;
                if (e.jbutton.button == JOY_PLUS || e.jbutton.button == JOY_B) return 0;
                if (e.jbutton.button == JOY_X) return 3;
                if (e.jbutton.button == JOY_R || (!hasUser && e.jbutton.button == JOY_Y)) return 4;
                if (e.jbutton.button == JOY_L) return 5;
                if (hasUser && e.jbutton.button == JOY_Y) return 2;
            }
        }

        begin_frame();
        draw_background();
        SDL_SetRenderDrawColor(gRen, 22, 30, 46, 240);
        SDL_Rect box = { bx, by, bw, bh };
        SDL_RenderFillRect(gRen, &box);
        SDL_SetRenderDrawColor(gRen, 76, 96, 130, 255);
        SDL_RenderDrawRect(gRen, &box);
        SDL_SetRenderDrawColor(gRen, 250, 215, 120, 255);
        SDL_Rect stripe = { bx, by, bw, 7 };
        SDL_RenderFillRect(gRen, &stripe);

        text_draw_fit(gRen, "Meruem", bx + 28, by + 30, bw - 56, COL_HEAD, 1);
        if (hasUser) {
            char line[160];
            snprintf(line, sizeof(line), "Conta: %s", user);
            text_draw_fit(gRen, line, bx + 28, by + 92, bw - 56, COL_SEL, 0);
        } else {
            text_draw_fit(gRen, "Leia com sua conta ou baixe Nplay sem login.", bx + 28, by + 92, bw - 56, COL_TEXT, 0);
        }
        btn_draw(apps);
        btn_draw(access);
        btn_draw(qr);
        btn_draw(enter);
        btn_draw(offline);
        if (hasUser) btn_draw(swap);
        text_draw_fit(gRen, hasUser ? "- Nplay  A entrar  L premium  R QR  X local  Y trocar"
                                    : "- Nplay  A entrar  L criar/liberar  R QR  X local",
                      bx + 28, by + bh - 26, bw - 56, COL_DIM, 0);
        end_frame();
        SDL_Delay(16);
    }
    return 0;
}

static int authenticate(void) {
    char tok[512];
    if (store_load_token(tok, sizeof(tok))) {
        present_color(20, 20, 40);
        int tok_state = token_status(tok);
        if (tok_state == 1) {
            g_offline_mode = 0;
            g_token = strdup(tok);
            return 1;
        }
        if (tok_state < 0) {
            g_offline_mode = 1;
            g_token = strdup(tok);
            info_screen("Servidor indisponivel.", "Abrindo leituras salvas no modo offline.");
            return 1;
        }
        store_clear_token();
        message_screen("Sessao expirada.", "Entre novamente com sua conta Meruem.");
    }
    int hasUser = store_load_user(g_username, sizeof(g_username));
    while (appletMainLoop()) {
        int act = login_welcome_screen(hasUser, g_username);
        if (act == 0) return 0;
        if (act == 6) { other_apps_screen(); continue; }
        if (act == 2) { store_clear_user(); g_username[0] = '\0'; hasUser = 0; continue; }
        if (act == 3) { g_offline_mode = 1; return 1; }
        if (act == 4) {
            if (qr_login_screen()) return 1;
            hasUser = store_load_user(g_username, sizeof(g_username));
            continue;
        }
        if (act == 5) {
            if (switch_access_screen() && qr_login_screen()) return 1;
            hasUser = store_load_user(g_username, sizeof(g_username));
            continue;
        }

        char user[96] = {0}, pass[96] = {0};
        if (hasUser) {
            snprintf(user, sizeof(user), "%s", g_username);
        } else {
            int ru = prompt_text("Usuario ou e-mail da conta Meruem", user, sizeof(user), 0);
            if (ru != 0) continue;   // cancelou/vazio -> volta ao welcome
        }
        int rp = prompt_text("Senha da conta Meruem", pass, sizeof(pass), 1);
        if (rp != 0) continue;

        present_color(20, 20, 40);
        g_token = login_request(user, pass);
        if (g_token) {
            g_offline_mode = 0;
            store_save_token(g_token);
            snprintf(g_username, sizeof(g_username), "%s", user);
            store_save_user(g_username);
            return 1;
        }
        message_screen("Login falhou. Verifique usuario/senha.",
                       hasUser ? "Use 'Trocar conta' se o usuario estiver errado." : "Se ainda nao tem conta, crie no site primeiro.");
        hasUser = store_load_user(g_username, sizeof(g_username));
    }
    return 0;
}

static void write_update_log(int rc, const struct update_info *info) {
    FILE *f = fopen("sdmc:/switch/Meruem/update.log", "wb");
    if (!f) return;
    fprintf(f, "current=%s\n", APP_VERSION_STR);
    fprintf(f, "target=%s\n", g_self_path);
    fprintf(f, "result=%d\n", rc);
    if (info) {
        fprintf(f, "http=%ld\n", info->http_code);
        fprintf(f, "latest=%s\n", info->latest_version);
        fprintf(f, "asset=%s\n", info->asset_name);
        fprintf(f, "notes=%s\n", info->release_notes);
        fprintf(f, "message=%s\n", info->message);
    }
    fclose(f);
}

static int maybe_install_update(void) {
    struct update_info info;
    char line1[200];
    char line2[600];
    char line3[220];
    char err[256];
    char seen[40] = {0};
    int rc;

    present_color(20, 20, 40);
    {
        SDL_Color blue = { 96, 154, 232, 255 };
        draw_modal_box("Meruem", "Verificando atualizacoes...",
                       "Versao atual: " APP_VERSION_STR, NULL, blue, NULL);
    }
    SDL_Delay(120);
    rc = update_check(&info);
    write_update_log(rc, &info);
    // Atualizado, erro de rede ou sem repo configurado: segue sem incomodar.
    if (rc != UPDATE_CHECK_AVAILABLE) return 0;

    // Ja perguntamos (instalou ou adiou) sobre ESTA versao? Nao perturba de novo.
    store_load_update_seen(seen, sizeof(seen));
    if (seen[0] && strcmp(seen, info.latest_version) == 0) return 0;

    snprintf(line1, sizeof(line1), "Nova versao: %s   (atual %s)", info.latest_version, APP_VERSION_STR);
    snprintf(line2, sizeof(line2), "Instala em: %s", g_self_path[0] ? g_self_path : "(padrao)");
    if (info.release_notes[0]) snprintf(line3, sizeof(line3), "Mudancas: %.180s", info.release_notes);
    else snprintf(line3, sizeof(line3), "Baixar e trocar o .nro agora?");
    if (!confirm_screen(line1, line2, line3)) {
        store_save_update_seen(info.latest_version);   // "depois": nao pergunta de novo nesta versao
        return 0;
    }

    present_color(20, 20, 40);
    {
        SDL_Color blue = { 96, 154, 232, 255 };
        draw_modal_box("Atualizacao Meruem", "Baixando e instalando...",
                       "Aguarde. Vou trocar o .nro no SD.",
                       info.asset_name[0] ? info.asset_name : NULL, blue, NULL);
    }
    SDL_Delay(80);
    if (update_apply(&info, g_self_path, err, sizeof(err)) != 0) {
        message_screen("Falha ao instalar.", err[0] ? err : info.message);
        return 0;   // nao marca: permite tentar de novo no proximo boot
    }
    store_save_update_seen(info.latest_version);
    if (info.release_notes[0]) snprintf(line3, sizeof(line3), "O que mudou: %.190s", info.release_notes);
    else snprintf(line3, sizeof(line3), "O que mudou: melhorias e correcoes desta versao.");
    update_success_screen("Atualizacao instalada com sucesso.",
                          "Feche e abra o Meruem novamente para usar.",
                          line3);
    return 1;
}

static int configure_server(void) {
    char url[256] = {0};
    if (store_load_server(g_server, sizeof(g_server))) return 1;
    if (DEFAULT_SERVER[0]) {
        snprintf(g_server, sizeof(g_server), "%s", DEFAULT_SERVER);
        store_save_server(g_server);
        return 1;
    }
    while (appletMainLoop()) {
        int r = prompt_text("URL do servidor Meruem (https://...)", url, sizeof(url), 0);
        if (r == -1) return 0;
        if (r == -2) continue;
        if (strncmp(url, "https://", 8) != 0 && strncmp(url, "http://", 7) != 0) {
            if (!message_screen("URL invalida.", "Use https://seu-dominio")) return 0;
            continue;
        }
        store_save_server(url);
        if (store_load_server(g_server, sizeof(g_server))) return 1;
    }
    return 0;
}

static int ensure_online_session(void) {
    if (!g_offline_mode && g_token) return 1;
    if (!info_screen("Area online precisa de login.", "Entre com sua conta Meruem para acessar Mangas/HQ/Livros.")) return 0;
    catalog_cache_clear_all();
    if (!authenticate()) return 0;
    return (!g_offline_mode && g_token);
}

static void switch_area_to(int nextArea) {
    browse_cancel(&catalogJob);
    if (nextArea < 0) nextArea = 0;
    nextArea %= AREA_COUNT;
    if (!area_user_visible(nextArea)) nextArea = first_visible_area(nextArea);
    areaIdx = nextArea;
    catalogFavorites = 0;
    catPage = 0;
    catSel = 0;
    catScroll = 0;
    offlineSel = 0;
    offlineScroll = 0;
    localSel = 0;
    localScroll = 0;
    if (area_is_online(areaIdx)) {
        if (!ensure_online_session()) {
            areaIdx = area_user_visible(AREA_DOWNLOADED) ? AREA_DOWNLOADED : first_visible_area(AREA_LOCAL);
            save_current_area();
            if (areaIdx == AREA_LOCAL) {
                g_local_back = SC_SERIES;
                load_local_browser(local_start_path());
                screen = SC_LOCAL;
            } else {
                g_offline_back = SC_SERIES;
                load_offline_manager();
                screen = SC_OFFLINE;
            }
            return;
        }
        g_offline_mode = 0;
        save_current_area();
        catalogRandomizeNext = 1;
        load_catalog();
        screen = SC_SERIES;
    } else if (areaIdx == AREA_DOWNLOADED) {
        save_current_area();
        g_offline_back = SC_SERIES;
        load_offline_manager();
        screen = SC_OFFLINE;
    } else {
        save_current_area();
        g_local_back = SC_SERIES;
        load_local_browser(local_start_path());
        screen = SC_LOCAL;
    }
}

static void switch_area_next(void) {
    for (int i = 1; i <= AREA_COUNT; i++) {
        int next = (areaIdx + i) % AREA_COUNT;
        if (!area_available_for_cycle(next)) continue;
        switch_area_to(next);
        return;
    }
    switch_area_to(first_visible_area(AREA_MANGA));
}

static void leave_sd_area(Screen back) {
    g_search[0] = '\0';
    if (back == SC_SERIES && g_token && !g_offline_mode && area_is_online(catalogShownArea)) {
        for (int i = 0; i < AREA_COUNT; i++) {
            int candidate = (catalogShownArea + i + AREA_COUNT) % AREA_COUNT;
            if (area_is_online(candidate) && area_user_visible(candidate)) {
                switch_area_to(candidate);
                return;
            }
        }
    }
    load_continue();
    screen = SC_CONTINUE;
}

// ---------------- dados ----------------
static int catalog_series_count(const cJSON *root) {
    return cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(root, "series"));
}

static int catalog_discovery_cache_ok(cJSON *root, int page) {
    int total = json_int(root, "totalPages", 1);
    return total <= 1 ? page == 0 : page < total - 1 && catalog_series_count(root) >= DISCOVERY_MIN_SERIES;
}

static void shuffle_catalog_series_if_needed(int shouldShuffle) {
    if (!shouldShuffle || !g_cat || g_search[0] || catalogFavorites) return;
    cJSON *arr = cJSON_GetObjectItemCaseSensitive(g_cat, "series");
    int n = cJSON_GetArraySize(arr);
    if (!cJSON_IsArray(arr) || n <= 1) return;
    cJSON *shuffled = cJSON_CreateArray();
    if (!shuffled) return;
    while (n > 0) {
        int r = rand();
        if (r < 0) r = -r;
        int idx = r % n;
        cJSON *it = cJSON_DetachItemFromArray(arr, idx);
        if (it) cJSON_AddItemToArray(shuffled, it);
        n--;
    }
    if (!cJSON_ReplaceItemInObjectCaseSensitive(g_cat, "series", shuffled)) {
        cJSON_Delete(shuffled);
    }
}

static void catalog_cache_clear_all(void) {
    wait_download_cancel();
    browse_cancel(&catalogJob);
    browse_cancel(&chapterJob);
    browse_cancel(&favoriteJob);
    catalog_cache_invalidate(&catalogPages, 0);
    cover_cache_clear();
    cJSON_Delete(g_cat);
    g_cat = NULL;
    catalogShownArea = -1;
    catCount = catSel = catScroll = 0;
    for (int i = 0; i < AREA_COUNT; i++) {
        if (catCache[i]) { cJSON_Delete(catCache[i]); catCache[i] = NULL; }
        catCacheTime[i] = 0;
        catalogTotalCache[i] = 0;
    }
    if (g_serCache) { cJSON_Delete(g_serCache); g_serCache = NULL; }
    g_serCacheId[0] = '\0';
    g_serCacheTime = 0;
}

static void catalog_show(cJSON *root, int page, int shuffle) {
    catalogGesturePending = 0;
    if (is_catalog_screen()) fingerDown = 0;
    if (catalogShownArea != areaIdx || catalogShownPage != page ||
        catalogShownFavorites != catalogFavorites || strcmp(catalogShownSearch, g_search))
        cover_cache_cancel_pending();
    if (g_cat != root) cJSON_Delete(g_cat);
    g_cat = root;
    catPage = page;
    catTotal = json_int(root, "totalPages", 1);
    if (catTotal < 1) catTotal = 1;
    catalogShownPage = page;
    catalogShownArea = areaIdx;
    catalogShownFavorites = catalogFavorites;
    snprintf(catalogShownSearch, sizeof(catalogShownSearch), "%s", g_search);
    shuffle_catalog_series_if_needed(shuffle);
    catCount = 0;
    cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "series")) {
        if (catCount >= (int)(sizeof(catalogItems) / sizeof(*catalogItems))) break;
        catalogItems[catCount++] = item;
    }
    catSel = catScroll = 0;
}

static void queue_catalog(int favorites, int force) {
    browse_cancel(&catalogJob);
    catalogFavorites = favorites;
    catalogLoadFailed = 0;
    int page = catPage;
    int discovery = !favorites && catalogRandomizeNext && !g_search[0] && !page;
    catalogRandomizeNext = 0;
    if (g_offline_mode || areaIdx < 0 || areaIdx >= AREA_COUNT || !area_is_online(areaIdx)) {
        catalog_show(NULL, 0, 0);
        catalogLoadFailed = 1;
        return;
    }
    if (!force && discovery && catCache[areaIdx] &&
        catalog_discovery_cache_ok(catCache[areaIdx], catCachePage[areaIdx])) {
        cJSON *cached = cJSON_Duplicate(catCache[areaIdx], 1);
        if (cached) {
            catalog_show(cached, catCachePage[areaIdx], 0);
            if (SDL_GetTicks() - catCacheTime[areaIdx] < CAT_CACHE_TTL_MS) return;
        }
    }
    if (!force && !discovery) {
        cJSON *cached = catalog_cache_get(&catalogPages, areaIdx, page, favorites,
                                          favorites ? "" : g_search, SDL_GetTicks(), CAT_CACHE_TTL_MS);
        if (cached) {
            catalog_show(cached, page, 0);
            return;
        }
    }
    if (catalogShownArea != areaIdx || catalogShownFavorites != favorites ||
        strcmp(catalogShownSearch, g_search) != 0)
        catalog_show(NULL, page, 0);
    if (discovery) page = catalog_discovery_page(catalogTotalCache[areaIdx]);
    catPage = catalogShownPage;
    catalogRetryPage = page;
    BrowseRequest req = { .kind = favorites ? BROWSE_FAVORITES : BROWSE_CATALOG,
        .area = areaIdx, .page = page, .discovery = discovery, .random = rand() };
    snprintf(req.token, sizeof(req.token), "%s", g_token ? g_token : "");
    if (favorites) {
        snprintf(req.base, sizeof(req.base), "%s/switch/%sfavorites?size=%d&page=",
                 g_server, areaIdx == AREA_BOOKS ? "books/" : "", PAGE_SIZE);
    } else if (areaIdx == AREA_BOOKS) {
        snprintf(req.base, sizeof(req.base), "%s/switch/books/catalog?size=%d&page=", g_server, PAGE_SIZE);
    } else {
        snprintf(req.base, sizeof(req.base), "%s/switch/catalog?area=%s&size=%d&page=",
                 g_server, AREA_KEYS[areaIdx], PAGE_SIZE);
    }
    if (g_search[0] && !favorites) {
        char encoded[sizeof(g_search) * 3];
        net_urlencode(g_search, encoded, sizeof(encoded));
        snprintf(req.query, sizeof(req.query), "&search=%s", encoded);
    }
    browse_submit(&catalogJob, &req);
}

static void catalog_step_page(int step) {
    int from = browse_busy(&catalogJob) ? catalogRetryPage : catPage;
    if ((step < 0 && from <= 0) || (step > 0 && from >= catTotal - 1)) return;
    int to = from + step;
    if (to == catalogShownPage && g_cat) {
        browse_cancel(&catalogJob);
        catalogLoadFailed = 0;
        catPage = to;
        return;
    }
    catPage = to;
    queue_catalog(catalogFavorites, 0);
}

static void load_catalog(void) { queue_catalog(0, 0); }
static void load_favorites(void) { queue_catalog(1, 0); }

static void retry_catalog(void) {
    catPage = catalogRetryPage;
    queue_catalog(catalogFavorites, 1);
}

static int tick_catalog(void) {
    if (is_catalog_screen() && fingerDown) return 0;
    BrowseResult result;
    if (!browse_poll(&catalogJob, &result)) return 0;
    if (is_catalog_screen() && result.request.area == areaIdx &&
        (result.request.kind == BROWSE_FAVORITES) == catalogFavorites) {
        if (!result.json) {
            catalogLoadFailed = 1;
        } else {
            catalog_show(result.json, result.page, result.request.discovery);
            result.json = NULL;
            catalog_cache_put(&catalogPages, areaIdx, result.page, catalogFavorites,
                              catalogFavorites ? "" : g_search, SDL_GetTicks(), g_cat);
            if (!catalogFavorites && !g_search[0]) {
                catalogTotalCache[areaIdx] = catTotal;
                if (catalog_discovery_cache_ok(g_cat, catPage)) {
                    cJSON *cached = cJSON_Duplicate(g_cat, 1);
                    if (cached) {
                        cJSON_Delete(catCache[areaIdx]);
                        catCache[areaIdx] = cached;
                        catCacheTime[areaIdx] = SDL_GetTicks();
                        catCachePage[areaIdx] = catPage;
                    }
                }
            }
        }
    }
    cJSON_Delete(result.json);
    return 1;
}

static void load_profile(void) {
    profileLoaded = 0;
    profileFailed = 0;
    profileTier[0] = '\0';
    profileAccess[0] = '\0';
    profileChapters[0] = '\0';
    profileBooks[0] = '\0';
    profileCounts[0] = '\0';

    if (g_offline_mode) {
        profileFailed = 1;
        return;
    }

    char url[512];
    snprintf(url, sizeof(url), "%s/switch/me", g_server);
    struct membuf r = {0};
    long code = net_request_timeout(url, "GET", NULL, g_token, &r, NULL, 6L, 14L);
    if (code != 200 || !r.data) {
        profileFailed = 1;
        membuf_free(&r);
        return;
    }

    cJSON *root = cJSON_Parse(r.data);
    membuf_free(&r);
    if (!root) {
        profileFailed = 1;
        return;
    }

    cJSON *user = cJSON_GetObjectItemCaseSensitive(root, "user");
    cJSON *limits = cJSON_GetObjectItemCaseSensitive(root, "limits");
    cJSON *chapters = cJSON_GetObjectItemCaseSensitive(limits, "chapters");
    cJSON *counts = cJSON_GetObjectItemCaseSensitive(root, "counts");
    const char *tier = json_str(user, "tier", "free");
    snprintf(profileTier, sizeof(profileTier), "%s", tier);

    int hasFullAccess = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(limits, "hasFullAccess"));
    snprintf(profileAccess, sizeof(profileAccess), "%s",
             hasFullAccess ? "Acesso liberado: assinatura/admin sem limite diario." : "Plano Free: leitura com limite diario.");

    if (hasFullAccess) {
        snprintf(profileChapters, sizeof(profileChapters), "Capitulos: ilimitado");
        snprintf(profileBooks, sizeof(profileBooks), "Livros: PDF/EPUB liberados nesta versao.");
    } else {
        int used = json_int(chapters, "usedToday", 0);
        int remaining = json_int(chapters, "remainingToday", 0);
        int limit = json_int(chapters, "limit", 3);
        snprintf(profileChapters, sizeof(profileChapters), "Capitulos hoje: %d/%d usados, %d restantes", used, limit, remaining);
        snprintf(profileBooks, sizeof(profileBooks), "Livros: abra a aba Livros para baixar/ler PDF e EPUB.");
    }

    snprintf(profileCounts, sizeof(profileCounts), "Favoritos %d  Prateleira %d  Continuar %d",
             json_int(counts, "favorites", 0),
             json_int(counts, "libraryPins", 0) + json_int(counts, "shelves", 0),
             json_int(counts, "continueReading", 0));

    profileLoaded = 1;
    cJSON_Delete(root);
}

static void clamp_catalog_scroll_to_selection(void) {
    catScroll = catalog_scroll_to_item(catalog_view(), catScroll, catSel);
}

static void toggle_catalog_view(void) {
    catViewMode = !catViewMode;
    catScroll = 0;
    clamp_catalog_scroll_to_selection();
}

static void catalog_focus_visible(void) {
    if (catCount < 1) return;
    CatalogView view = catalog_view();
    int start, end;
    catalog_visible_range(view, catScroll, &start, &end);
    if (catSel < start || catSel >= end) {
        int firstFullRow = (catScroll + view.row_height - 1) / view.row_height;
        int idx = firstFullRow * view.columns;
        catSel = idx < end ? idx : start;
    }
}

static int catalog_move_selection(int button) {
    int delta;
    if (button == JOY_UP) delta = catViewMode ? -1 : -grid_cols();
    else if (button == JOY_DOWN) delta = catViewMode ? 1 : grid_cols();
    else if (button == JOY_DLEFT) delta = catViewMode ? -catalog_visible_rows() : -1;
    else if (button == JOY_DRIGHT) delta = catViewMode ? catalog_visible_rows() : 1;
    else return 0;
    if (catCount < 1) return 1;
    catalog_focus_visible();
    int target = catSel + delta;
    if (target < 0) target = 0;
    if (target >= catCount) target = catCount - 1;
    catSel = target;
    clamp_catalog_scroll_to_selection();
    return 1;
}

static void refresh_current_favorite_state(void) {
    if (!g_token || g_offline_mode) return;
    BrowseRequest req = { .kind = BROWSE_FAVORITE_STATE, .area = areaIdx };
    snprintf(req.base, sizeof(req.base), "%s/favorites", g_server);
    snprintf(req.token, sizeof(req.token), "%s", g_token);
    snprintf(req.id, sizeof(req.id), "%s", curSeriesId);
    browse_submit(&favoriteJob, &req);
}

static void apply_favorite_state(cJSON *root) {
    if (!root) return;
    cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "items");
    int found = 0;
    if (cJSON_IsArray(items)) {
        int n = cJSON_GetArraySize(items);
        for (int i = 0; i < n; i++) {
            cJSON *it = cJSON_GetArrayItem(items, i);
            const char *id = json_str(it, "seriesId", "");
            if (!strcmp(id, curSeriesId)) {
                found = 1;
                break;
            }
        }
    }
    curSeriesFavorite = found ? 1 : 0;
}

static void toggle_current_favorite(void) {
    browse_cancel(&favoriteJob);
    if (!curSeriesId[0]) {
        message_screen("Obra nao identificada.", "Volte ao catalogo e abra novamente.");
        return;
    }
    if (g_offline_mode || !g_token) {
        message_screen("Favoritos precisam de login.", "Entre com sua conta Meruem para sincronizar.");
        return;
    }
    cJSON *body = cJSON_CreateObject();
    if (!body) {
        message_screen("Sem memoria para favoritar.", "Tente novamente.");
        return;
    }
    cJSON_AddStringToObject(body, "seriesId", curSeriesId);
    cJSON_AddStringToObject(body, "seriesTitle", curSeriesTitle[0] ? curSeriesTitle : "Obra");
    cJSON_AddStringToObject(body, "area", areaIdx >= 0 && areaIdx < AREA_COUNT ? area_storage_key(areaIdx) : "");
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!json) {
        message_screen("Sem memoria para favoritar.", "Tente novamente.");
        return;
    }

    char url[512];
    snprintf(url, sizeof(url), "%s/favorites", g_server);
    struct membuf r = {0};
    long code = net_request_timeout(url, "POST", json, g_token, &r, NULL, 6L, 14L);
    free(json);

    if (code == 200 && r.data && !response_looks_like_html(r.data)) {
        cJSON *root = cJSON_Parse(r.data);
        if (root) {
            cJSON *active = cJSON_GetObjectItemCaseSensitive(root, "active");
            curSeriesFavorite = cJSON_IsTrue(active) ? 1 : 0;
            favoritesDirty = 1;
            catalog_cache_invalidate(&catalogPages, 1);
            cJSON_Delete(root);
            message_screen(curSeriesFavorite ? "Adicionado aos favoritos." : "Removido dos favoritos.",
                           curSeriesFavorite ? "Agora aparece na aba Favoritos." : "A aba Favoritos sera atualizada ao voltar.");
            membuf_free(&r);
            return;
        }
    }

    if (code == 403 && r.data) {
        cJSON *root = cJSON_Parse(r.data);
        const char *err = root ? json_str(root, "error", "") : "";
        const char *kind = root ? json_str(root, "code", "") : "";
        if (!strcmp(kind, "premium_required")) {
            message_screen("Favoritos fazem parte do apoio.", "Use Conta > Colaborar com o projeto no celular.");
        } else {
            message_screen("Nao consegui favoritar.", err[0] ? err : "Acesso recusado pelo servidor.");
        }
        if (root) cJSON_Delete(root);
        membuf_free(&r);
        return;
    }

    if (code == 401) {
        message_screen("Sessao expirada.", "Entre novamente para usar favoritos.");
    } else {
        message_screen("Nao consegui favoritar.", "Verifique internet/servidor e tente novamente.");
    }
    membuf_free(&r);
}

static void finish_chapters(cJSON *root) {
    cJSON_Delete(g_ser);
    g_ser = root;
    chaptersLoadFailed = !root;
    chapCount = chapVisCount = 0;
    chapVolCount = chapChapCount = 0;
    cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(root, "chapters")) {
        if (chapCount == CHAP_VIS_MAX) break;
        chapterItems[chapCount] = item;
        int volume = chap_is_volume(item);
        chapterVolume[chapCount] = volume;
        if (volume) chapVolCount++; else chapChapCount++;
        chapterReading[chapCount] = (ReadingItem){.saved = -1};
        chapCount++;
    }
    chapHasVolumes = chapVolCount > 0;
    chapHasChapters = chapChapCount > 0;
    chapSel = chapScroll = chapTab = 0;
    chapterFilter = READ_ALL;
    chapterScan = -1;
    chapterScanFocus = -1;
    chap_refresh_reading();
}

static const char *chapter_filter_label(void) {
    static const char *labels[] = {"Todos", "Em andamento", "Nao lidos", "Baixados"};
    return labels[chapterFilter];
}

static void chap_refresh_reading(void) {
    ReadingChoice choice = READING_CHOICE_EMPTY;
    int books = areaIdx == AREA_BOOKS;
    for (int i = 0; i < chapCount; i++) {
        cJSON *c = chap_at_raw(i);
        const char *id = json_str(c, "id", "");
        int savedPages = 0;
        ReadingItem entry = chapterReading[i];
        entry.index = i;
        entry.pages = json_int(c, "pages", 0);
        entry.verified = store_get_verified_page(id, &savedPages, &entry.touched);
        entry.started = entry.verified < 1 && store_has_started_reading(id);
        entry.page = store_get_progress(id);
        if (books && savedPages > 0) entry.pages = savedPages;
        if (!books && entry.pages < 1) entry.pages = 1;
        entry.available = id[0] && json_str(c, books ? "file" : "pageBase", "")[0] &&
                          (!g_offline_mode || (entry.saved > 0 && entry.saved >= entry.pages));
        chapterReading[i] = entry;
        reading_choice_feed(&choice, entry);
    }
    chapterTarget = reading_choice_target(&choice, &chapterAction);
    chap_rebuild_visible();
}

static void chapter_filter_next(void) {
    if (!chapCount) return;
    chapterFilter = (chapterFilter + 1) % READ_FILTER_COUNT;
    chapterScan = chapterFilter == READ_DOWNLOADED ? 0 : -1;
    chapterScanFocus = chapterScan >= 0 && chapSel < chapVisCount ? chapVisMap[chapSel] : -1;
    chap_rebuild_visible();
}

static void chapter_selection_changed(void) {
    chapterScanFocus = -1;
    refresh_chapter_scroll();
}

static void open_chapter_shortcut(void) {
    int raw = chapterTarget;
    if (raw < 0 || raw >= chapCount) return;
    for (int i = 0; i < chapVisCount; i++) {
        if (chapVisMap[i] != raw) continue;
        chapSel = i;
        if (chapSel < chapScroll) chapScroll = chapSel;
        if (chapSel >= chapScroll + chap_visible_rows()) chapScroll = chapSel - chap_visible_rows() + 1;
        break;
    }
    enter_reader_raw(raw);
}

static int tick_chapter_scan(void) {
    if (chapterScan < 0 || screen != SC_CHAPTERS) return 0;
    Uint32 start = SDL_GetTicks();
    int changed = 0;
    for (int ran = 0; ran < 8 && chapterScan < chapCount; ran++) {
        int i = chapterScan++;
        if (chapterReading[i].saved < 0) {
            cJSON *c = chap_at_raw(i);
            const char *id = json_str(c, "id", "");
            if (areaIdx == AREA_BOOKS) {
                char path[LOCAL_PATH_MAX];
                book_file_path(id, json_str(c, "format", "pdf"), path, sizeof(path));
                chapterReading[i].saved = id[0] && file_size_bytes(path) > 0 ?
                                          (chapterReading[i].pages > 0 ? chapterReading[i].pages : 1) : 0;
            } else chapterReading[i].saved = offline_count_pages(id, chapterReading[i].pages);
            changed |= reading_matches(chapterReading[i], READ_DOWNLOADED);
        }
        if (SDL_GetTicks() - start >= 4) break;
    }
    if (chapterScan >= chapCount) {
        chapterScan = -1;
        if (g_offline_mode) chap_refresh_reading();
        changed = 1;
    }
    if (changed) {
        int focus = chapterScanFocus;
        if (focus >= 0 && reading_matches(chapterReading[focus], chapterFilter)) {
            chap_rebuild_visible_from(focus);
            chapterScanFocus = -1;
        } else chap_rebuild_visible();
        if (chapterScan < 0) chapterScanFocus = -1;
    }
    return changed;
}

static void chap_download_status_changed(void) {
    if (!g_ser) return;
    chapterScanFocus = chapSel >= 0 && chapSel < chapVisCount ? chapVisMap[chapSel] : -1;
    for (int i = 0; i < chapCount; i++) chapterReading[i].saved = -1;
    if (chapterFilter == READ_DOWNLOADED) {
        chapterScan = 0;
        chap_rebuild_visible();
    }
}

static void queue_chapters(void) {
    BrowseRequest req = { .kind = BROWSE_CHAPTERS, .area = areaIdx };
    snprintf(req.base, sizeof(req.base), "%s/switch/%sseries/%s",
             g_server, areaIdx == AREA_BOOKS ? "books/" : "", curSeriesId);
    snprintf(req.token, sizeof(req.token), "%s", g_token ? g_token : "");
    snprintf(req.id, sizeof(req.id), "%s", curSeriesId);
    chaptersLoadFailed = 0;
    browse_submit(&chapterJob, &req);
}

static int tick_chapters(void) {
    BrowseResult result;
    int changed = 0;
    if (browse_poll(&chapterJob, &result)) {
        int resuming = screen == SC_READER && g_reader_source == READER_SRC_REMOTE;
        if ((screen == SC_CHAPTERS || resuming) && result.request.area == areaIdx &&
            !strcmp(result.request.id, curSeriesId)) {
            finish_chapters(result.json);
            result.json = NULL;
            if (g_ser) {
                cJSON *cached = cJSON_Duplicate(g_ser, 1);
                if (cached) {
                    cJSON_Delete(g_serCache);
                    g_serCache = cached;
                    snprintf(g_serCacheId, sizeof(g_serCacheId), "%s", curSeriesId);
                    g_serCacheTime = SDL_GetTicks();
                }
            }
            if (resuming) {
                for (int i = 0; i < chapCount; i++) {
                    if (!strcmp(json_str(chap_at_raw(i), "id", ""), curBookId)) {
                        curChapIndex = i;
                        break;
                    }
                }
                reader_start_next_prompt();
            }
            changed = 1;
        }
        cJSON_Delete(result.json);
    }
    if (browse_poll(&favoriteJob, &result)) {
        if ((screen == SC_CHAPTERS || (screen == SC_READER && g_reader_back == SC_CHAPTERS)) &&
            result.request.area == areaIdx &&
            !strcmp(result.request.id, curSeriesId)) {
            apply_favorite_state(result.json);
            changed = 1;
        }
        cJSON_Delete(result.json);
    }
    return changed;
}

static void leave_chapters(void) {
    browse_cancel(&chapterJob);
    browse_cancel(&favoriteJob);
    screen = g_chapters_back;
    if (favoritesDirty && screen == SC_FAVORITES) {
        favoritesDirty = 0;
        load_favorites();
    }
}

static void enter_series(int idx) {
    cJSON *s = cat_series_at(idx);
    if (!s) return;
    const char *id = json_str(s, "id", "");
    if (!id[0]) return;
    snprintf(curSeriesId, sizeof(curSeriesId), "%s", id);
    snprintf(curSeriesTitle, sizeof(curSeriesTitle), "%s", json_str(s, "title", "Serie"));
    const char *cover = json_str(s, "cover", "");
    if (cover[0] && (strncmp(cover, "http://", 7) == 0 || strncmp(cover, "https://", 8) == 0)) {
        snprintf(curSeriesCover, sizeof(curSeriesCover), "%s", cover);
    } else if (cover[0]) {
        snprintf(curSeriesCover, sizeof(curSeriesCover), "%s%s", g_server, cover);
    } else {
        curSeriesCover[0] = '\0';
    }
    browse_cancel(&catalogJob);
    browse_cancel(&chapterJob);
    g_chapters_back = screen;
    curSeriesFavorite = catalogFavorites ? 1 : -1;
    screen = SC_CHAPTERS;
    if (g_serCache && strcmp(g_serCacheId, id) == 0 &&
        (SDL_GetTicks() - g_serCacheTime) < SER_CACHE_TTL_MS) {
        finish_chapters(cJSON_Duplicate(g_serCache, 1));
    } else {
        finish_chapters(NULL);
    }
    if (!g_ser) queue_chapters();
    refresh_current_favorite_state();
}

static void enter_local_reader_from_folder(const char *folder, const char *seriesTitle,
                                           const char *chapLabel, Screen back) {
    char id[96];
    char parent[LOCAL_PATH_MAX];
    const char *folderName;
    if (!folder || !folder[0]) return;
    doc_close();
    if (!path_is_dir(folder)) {
        message_screen("Pasta local nao encontrada.", "Volte em Conta e escolha outra pasta.");
        return;
    }
    if (strlen(folder) + 6 >= sizeof(pageBase)) {
        message_screen("Caminho local longo demais.", "Escolha uma pasta mais curta no SD.");
        return;
    }
    localTruncated = 0;
    localCbzPageN = 0;
    localCbzPath[0] = '\0';
    int pages = local_load_pages_from_dir(folder);
    if (pages <= 0) {
        message_screen("Esta pasta nao tem imagens.", "A v1 do Local le JPG, PNG, WEBP e BMP em pastas.");
        return;
    }
    local_make_book_id(folder, id, sizeof(id));
    path_parent(folder, parent, sizeof(parent));
    folderName = path_basename(folder);
    snprintf(curBookId, sizeof(curBookId), "%s", id);
    snprintf(curSeriesId, sizeof(curSeriesId), "local");
    copy_trunc(curSeriesTitle, sizeof(curSeriesTitle),
               (seriesTitle && seriesTitle[0]) ? seriesTitle : (path_basename(parent)[0] ? path_basename(parent) : "Local"));
    copy_trunc(curChapLabel, sizeof(curChapLabel),
               (chapLabel && chapLabel[0]) ? chapLabel : (folderName[0] ? folderName : "Pasta local"));
    curSeriesCover[0] = '\0';
    snprintf(pageBase, sizeof(pageBase), "local:%s", folder);
    pageCount = pages;
    curPage = store_get_progress(curBookId);
    if (curPage > pageCount) curPage = pageCount;
    if (curPage < 1) curPage = 1;
    if (g_ser) { cJSON_Delete(g_ser); g_ser = NULL; }
    chapCount = 0;
    curChapIndex = -1;
    g_reader_source = READER_SRC_LOCAL;
    pageTex = NULL;
    pageTexPage = 0;
    reader_pending_view_reset = 1;
    next_prompt_started = 0;
    next_prompt_cancelled = 0;
    g_reader_back = back;
    store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
    page_cache_request(curPage);
    page_cache_apply_current();
    page_cache_prefetch_around();
    reader_show_overlay();
    screen = SC_READER;
    if (localTruncated) {
        info_screen("Pasta grande demais.", "Mostrei ate 1000 paginas para evitar travamentos.");
        reader_show_overlay();
    }
}

static void enter_local_reader_from_cbz(const char *path, const char *seriesTitle,
                                        const char *chapLabel, Screen back) {
    char id[96];
    char parent[LOCAL_PATH_MAX];
    char display[160];
    if (!path || !path[0]) return;
    doc_close();
    if (!file_exists(path) || path_is_dir(path)) {
        message_screen("CBZ local nao encontrado.", "Volte em Local e escolha outro arquivo.");
        return;
    }
    if (strlen(path) + 4 >= sizeof(pageBase)) {
        message_screen("Caminho local longo demais.", "Escolha uma pasta mais curta no SD.");
        return;
    }
    localTruncated = 0;
    localPageN = 0;
    localCbzPageN = cbz_scan_pages(path, localCbzPages, LOCAL_MAX_PAGES, &localTruncated);
    if (localCbzPageN <= 0) {
        message_screen("CBZ sem paginas validas.", "Use CBZ com JPG, PNG, WEBP ou BMP.");
        return;
    }
    snprintf(localCbzPath, sizeof(localCbzPath), "%s", path);
    cbz_display_name(path, display, sizeof(display));
    local_make_book_id(path, id, sizeof(id));
    path_parent(path, parent, sizeof(parent));
    snprintf(curBookId, sizeof(curBookId), "%s", id);
    snprintf(curSeriesId, sizeof(curSeriesId), "local");
    copy_trunc(curSeriesTitle, sizeof(curSeriesTitle),
               (seriesTitle && seriesTitle[0]) ? seriesTitle : (path_basename(parent)[0] ? path_basename(parent) : "Local"));
    copy_trunc(curChapLabel, sizeof(curChapLabel),
               (chapLabel && chapLabel[0]) ? chapLabel : (display[0] ? display : "CBZ local"));
    curSeriesCover[0] = '\0';
    snprintf(pageBase, sizeof(pageBase), "cbz:%s", path);
    pageCount = localCbzPageN;
    curPage = store_get_progress(curBookId);
    if (curPage > pageCount) curPage = pageCount;
    if (curPage < 1) curPage = 1;
    if (g_ser) { cJSON_Delete(g_ser); g_ser = NULL; }
    chapCount = 0;
    curChapIndex = -1;
    g_reader_source = READER_SRC_CBZ;
    pageTex = NULL;
    pageTexPage = 0;
    reader_pending_view_reset = 1;
    next_prompt_started = 0;
    next_prompt_cancelled = 0;
    g_reader_back = back;
    store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
    page_cache_request(curPage);
    page_cache_apply_current();
    page_cache_prefetch_around();
    reader_show_overlay();
    screen = SC_READER;
    if (localTruncated) {
        info_screen("CBZ grande demais.", "Mostrei ate 1000 paginas para evitar travamentos.");
        reader_show_overlay();
    }
}

static void book_progress_modal(const char *title, const char *line) {
    SDL_Color blue = { 96, 154, 232, 255 };
    begin_frame();
    draw_background();
    draw_modal_box("Livros Meruem", title, line, NULL, blue, NULL);
    end_frame();
}

static int enter_doc_reader_from_chapter(cJSON *c, Screen back) {
    if (!c) return 0;
    if (!g_doc_ctx) {
        message_screen("Leitor de livros indisponivel.", "MuPDF nao inicializou nesta execucao.");
        return 0;
    }
    const char *id = json_str(c, "id", "");
    const char *file = json_str(c, "file", "");
    const char *fmt = json_str(c, "format", "pdf");
    const char *num = chap_num(c);
    const char *ttl = json_str(c, "title", "");
    if (!id[0] || !file[0]) {
        message_screen("Livro sem arquivo para abrir.", "Atualize o servidor Meruem e tente novamente.");
        return 0;
    }

    char path[LOCAL_PATH_MAX];
    book_file_path(id, fmt, path, sizeof(path));
    books_ensure_dir();
    int downloadedNow = 0;
    if (!file_exists(path)) {
        if (g_offline_mode || !g_token) {
            info_screen("Livro nao esta no SD.", "Conecte-se para baixar antes de ler offline.");
            return 0;
        }
        char url[800];
        if (strncmp(file, "https://", 8) == 0 || strncmp(file, "http://", 7) == 0) {
            snprintf(url, sizeof(url), "%s", file);
        } else {
            snprintf(url, sizeof(url), "%s%s", g_server, file);
        }
        for (;;) {
            book_progress_modal("Baixando uma vez para ler offline...", ttl[0] ? ttl : curSeriesTitle);
            long code = net_download_file_timeout(url, g_token, path, NULL, 8L, 240L);
            if (code == 200) break;
            remove(path);
            PageError error = code == -(long)CURLE_WRITE_ERROR ? PAGE_ERROR_STORAGE : page_http_error(code);
            if (!apps_prompt("Livros Meruem", page_error_title(error),
                             page_error_hint(error), "Tentar novamente")) return 0;
        }
        downloadedNow = 1;
    }

    snprintf(curBookId, sizeof(curBookId), "%s", id);
    snprintf(curChapLabel, sizeof(curChapLabel), "#%s %s", num, ttl[0] ? ttl : "Livro");
    doc_load_saved_scale();
    if (!set_doc_page_base(path)) {
        message_screen("Caminho do livro longo demais.", "Tente baixar novamente ou use outro arquivo.");
        return 0;
    }
    curPage = store_get_progress(curBookId);
    if (curPage < 1) curPage = 1;
    localPageN = 0;
    localCbzPageN = 0;
    g_reader_source = READER_SRC_DOC;
    curChapIndex = -1;
    next_prompt_started = 0;
    next_prompt_cancelled = 0;
    g_reader_back = back;
    book_progress_modal(downloadedNow ? "Download pronto. Abrindo..." : "Abrindo livro salvo no SD...",
                        ttl[0] ? ttl : curSeriesTitle);
    if (!doc_open_file(path)) {
        int removed = remove(path) == 0;
        chap_download_status_changed();
        message_screen("Nao consegui abrir o livro salvo.", removed ? "Abra de novo para baixar novamente." :
                       "O arquivo nao foi removido. Confira o SD.");
        return 0;
    }
    store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
    doc_render_current_page();
    reader_show_overlay();
    screen = SC_READER;
    return 1;
}

static int enter_local_reader_from_doc(const char *path, const char *seriesTitle,
                                       const char *chapLabel, Screen back) {
    char id[96];
    char parent[LOCAL_PATH_MAX];
    char display[160];
    if (!path || !path[0]) return 0;
    if (!g_doc_ctx) {
        message_screen("Leitor de livros indisponivel.", "MuPDF nao inicializou nesta execucao.");
        return 0;
    }
    if (!file_exists(path) || path_is_dir(path)) {
        message_screen("Livro local nao encontrado.", "Confira se o arquivo ainda esta no SD.");
        return 0;
    }
    if (strlen(path) + 4 >= sizeof(pageBase)) {
        message_screen("Caminho local longo demais.", "Coloque o livro em uma pasta mais curta.");
        return 0;
    }
    doc_close();
    doc_display_name(path, display, sizeof(display));
    local_make_book_id(path, id, sizeof(id));
    path_parent(path, parent, sizeof(parent));
    snprintf(curBookId, sizeof(curBookId), "%s", id);
    snprintf(curSeriesId, sizeof(curSeriesId), "local");
    doc_load_saved_scale();
    copy_trunc(curSeriesTitle, sizeof(curSeriesTitle),
               (seriesTitle && seriesTitle[0]) ? seriesTitle : (path_basename(parent)[0] ? path_basename(parent) : "Local"));
    copy_trunc(curChapLabel, sizeof(curChapLabel),
               (chapLabel && chapLabel[0]) ? chapLabel : (display[0] ? display : "Livro local"));
    curSeriesCover[0] = '\0';
    if (!set_doc_page_base(path)) {
        message_screen("Caminho local longo demais.", "Coloque o livro em uma pasta mais curta.");
        return 0;
    }
    curPage = store_get_progress(curBookId);
    if (curPage < 1) curPage = 1;
    localPageN = 0;
    localCbzPageN = 0;
    g_reader_source = READER_SRC_DOC;
    curChapIndex = -1;
    next_prompt_started = 0;
    next_prompt_cancelled = 0;
    g_reader_back = back;
    book_progress_modal("Abrindo livro local...", display[0] ? display : doc_format_from_path(path));
    if (!doc_open_file(path)) {
        message_screen("Nao consegui abrir este livro local.", "Use PDF/EPUB sem DRM e tente novamente.");
        return 0;
    }
    store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
    doc_render_current_page();
    reader_show_overlay();
    screen = SC_READER;
    return 1;
}

static void enter_reader(int idx) {
    if (idx >= 0 && idx < chapVisCount) enter_reader_raw(chapVisMap[idx]);
}

static void enter_reader_raw(int raw) {
    cJSON *c = chap_at_raw(raw);
    if (!c) return;
    if (areaIdx == AREA_BOOKS) {
        enter_doc_reader_from_chapter(c, SC_CHAPTERS);
        return;
    }
    doc_close();
    const char *pb = json_str(c, "pageBase", "");
    if (!pb[0]) return;
    localPageN = 0;
    g_reader_source = g_offline_mode ? READER_SRC_OFFLINE : READER_SRC_REMOTE;
    snprintf(pageBase, sizeof(pageBase), "%s%s", g_server, pb);
    pageCount = json_int(c, "pages", 1);
    if (pageCount < 1) pageCount = 1;
    snprintf(curChapLabel, sizeof(curChapLabel), "#%s", chap_num(c));
    snprintf(curBookId, sizeof(curBookId), "%s", json_str(c, "id", ""));
    curChapIndex = raw;
    curPage = store_get_progress(curBookId);
    if (curPage > pageCount) curPage = pageCount;
    if (curPage < 1) curPage = 1;
    pageTex = NULL;
    pageTexPage = 0;
    reader_pending_view_reset = 1;
    next_prompt_started = 0;
    next_prompt_cancelled = 0;
    g_reader_back = SC_CHAPTERS;
    store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
    page_cache_request(curPage);
    page_cache_apply_current();
    page_cache_prefetch_around();
    reader_show_overlay();
    screen = SC_READER;
}

// Retoma a leitura a partir de um registro salvo (tela Continuar).
static void enter_reader_from_record_source(const char *bookId, ReaderSource source, Screen back) {
    char sid[96] = {0}, st[256] = {0}, cl[64] = {0}, pb[512] = {0}, cv[640] = {0};
    int page = 1, pages = 1;
    if (!store_entry(bookId, sid, sizeof(sid), st, sizeof(st), cl, sizeof(cl), pb, sizeof(pb), cv, sizeof(cv), &page, &pages)) return;
    if (!pb[0]) return;
    if (is_cbz_base(pb)) {
        enter_local_reader_from_cbz(pb + 4, st, cl, back);
        return;
    }
    if (is_doc_base(pb)) {
        const char *path = pb + 4;
        if (!path[0] || !file_exists(path) || path_is_dir(path)) {
            message_screen("Livro salvo nao encontrado.", "Abra a aba Livros para baixar novamente.");
            return;
        }
        doc_close();
        snprintf(curBookId, sizeof(curBookId), "%s", bookId);
        snprintf(curSeriesId, sizeof(curSeriesId), "%s", sid);
        snprintf(curSeriesTitle, sizeof(curSeriesTitle), "%s", st);
        snprintf(curSeriesCover, sizeof(curSeriesCover), "%s", cv);
        snprintf(curChapLabel, sizeof(curChapLabel), "%s", cl[0] ? cl : "Livro");
        snprintf(pageBase, sizeof(pageBase), "%s", pb);
        doc_load_saved_scale();
        curPage = page < 1 ? 1 : page;
        g_reader_source = READER_SRC_DOC;
        curChapIndex = -1;
        localPageN = 0;
        localCbzPageN = 0;
        g_reader_back = back;
        book_progress_modal("Abrindo livro salvo...", st[0] ? st : "Livro");
        if (!doc_open_file(path)) {
            message_screen("Nao consegui abrir este livro salvo.", "O arquivo pode ter sido corrompido no SD.");
            return;
        }
        if (curPage > pageCount) curPage = pageCount;
        store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
        doc_render_current_page();
        reader_show_overlay();
        screen = SC_READER;
        return;
    }
    if (is_local_base(pb)) {
        const char *folder = is_local_base(pb) ? pb + 6 : "";
        enter_local_reader_from_folder(folder, st, cl, back);
        return;
    }
    if (is_local_id(bookId)) return;
    doc_close();
    snprintf(curBookId, sizeof(curBookId), "%s", bookId);
    snprintf(curSeriesId, sizeof(curSeriesId), "%s", sid);
    snprintf(curSeriesTitle, sizeof(curSeriesTitle), "%s", st);
    snprintf(curSeriesCover, sizeof(curSeriesCover), "%s", cv);
    snprintf(curChapLabel, sizeof(curChapLabel), "%s", cl);
    snprintf(pageBase, sizeof(pageBase), "%s", pb);
    pageCount = pages < 1 ? 1 : pages;
    curPage = page; if (curPage > pageCount) curPage = pageCount; if (curPage < 1) curPage = 1;
    curChapIndex = -1;
    localPageN = 0;
    g_reader_source = (source == READER_SRC_OFFLINE || g_offline_mode) ? READER_SRC_OFFLINE : READER_SRC_REMOTE;
    if (sid[0] && g_reader_source == READER_SRC_REMOTE) {
        finish_chapters(NULL);
        BrowseRequest req = { .kind = BROWSE_CHAPTERS, .area = areaIdx };
        snprintf(req.base, sizeof(req.base), "%s/switch/series/%s", g_server, sid);
        snprintf(req.token, sizeof(req.token), "%s", g_token ? g_token : "");
        snprintf(req.id, sizeof(req.id), "%s", sid);
        browse_submit(&chapterJob, &req);
    }
    pageTex = NULL;
    pageTexPage = 0;
    reader_pending_view_reset = 1;
    next_prompt_started = 0;
    next_prompt_cancelled = 0;
    g_reader_back = back;
    store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
    page_cache_request(curPage);
    page_cache_apply_current();
    page_cache_prefetch_around();
    reader_show_overlay();
    screen = SC_READER;
}

static void enter_reader_from_record(const char *bookId) {
    enter_reader_from_record_source(bookId, g_offline_mode ? READER_SRC_OFFLINE : READER_SRC_REMOTE, SC_CONTINUE);
}

static void load_continue(void) {
    contN = store_continue_recent(contIds, 60);
    {
        int out = 0;
        for (int i = 0; i < contN; i++) {
            int pages = 1;
            char pb[512] = {0};
            int keep = 1;
            store_entry(contIds[i], NULL, 0, NULL, 0, NULL, 0, pb, sizeof(pb), NULL, 0, NULL, &pages);
            if (is_cbz_base(pb)) {
                const char *path = pb + 4;
                keep = path[0] && file_exists(path) && !path_is_dir(path);
            } else if (is_doc_base(pb)) {
                const char *path = pb + 4;
                keep = path[0] && file_exists(path) && !path_is_dir(path);
            } else if (is_local_id(contIds[i]) || is_local_base(pb)) {
                const char *folder = is_local_base(pb) ? pb + 6 : "";
                keep = folder[0] && path_is_dir(folder);
            } else if (g_offline_mode && offline_count_pages(contIds[i], pages) <= 0) {
                keep = 0;
            }
            if (!keep) continue;
            if (out != i) {
                memcpy(contIds[out], contIds[i], sizeof(contIds[out]));
                contIds[out][sizeof(contIds[out]) - 1] = '\0';
            }
            out++;
        }
        contN = out;
    }
    if (contSel >= contN) contSel = contN > 0 ? contN - 1 : 0;
    if (contSel < 0) contSel = 0;
    contScroll = 0;
}

static void continue_hide_selected(int index) {
    if (index < 0 || index >= contN) return;
    char title[256], chapter[64], label[330];
    const char *id = contIds[index];
    if (!store_entry(id, NULL, 0, title, sizeof(title), chapter, sizeof(chapter),
                     NULL, 0, NULL, 0, NULL, NULL)) return;
    snprintf(label, sizeof(label), "%s%s%s", chapter, chapter[0] && title[0] ? "  " : "", title);
    if (!apps_prompt("Remover de Continuar lendo?", label, "Progresso e downloads ficam salvos.", "Remover da lista")) return;
    if (!store_continue_hide(id)) {
        message_screen("Nao consegui remover da lista.", "Confira o SD. Seu progresso foi mantido.");
        return;
    }
    int previousScroll = contScroll;
    contSel = index;
    load_continue();
    int vis = visible_rows();
    int maxScroll = contN > vis ? contN - vis : 0;
    contScroll = previousScroll < maxScroll ? previousScroll : maxScroll;
    if (contSel < contScroll) contScroll = contSel;
    if (contSel >= contScroll + vis) contScroll = contSel - vis + 1;
}

static void format_bytes(unsigned long long bytes, char *out, size_t cap) {
    if (!out || cap == 0) return;
    if (bytes >= 1024ull * 1024ull * 1024ull) {
        snprintf(out, cap, "%.1f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= 1024ull * 1024ull) {
        snprintf(out, cap, "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024ull) {
        snprintf(out, cap, "%.1f KB", (double)bytes / 1024.0);
    } else {
        snprintf(out, cap, "%llu B", bytes);
    }
}

static void load_offline_manager(void) {
    char selected[96] = "";
    int previousScroll = offlineScroll;
    if (offlineSel >= 0 && offlineSel < offlineN)
        snprintf(selected, sizeof(selected), "%s", offlineIds[offlineSel]);
    int n;
    StoreRecent *entries = store_recent_snapshot(&n, 0);
    offlineN = 0;
    for (int i = 0; i < n && offlineN < OFFLINE_LIST_MAX; i++) {
        const char *id = entries[i].id;
        int pages = 1;
        int saved;
        char st[256] = {0}, cl[64] = {0}, pb[512] = {0};
        store_entry(id, NULL, 0, st, sizeof(st), cl, sizeof(cl), pb, sizeof(pb), NULL, 0, NULL, &pages);
        if (is_local_id(id) || !pb[0] || is_local_base(pb) || is_cbz_base(pb) || is_doc_base(pb)) continue;
        if (g_search[0] && !contains_ascii_ci(st, g_search) && !contains_ascii_ci(cl, g_search)) continue;
        if (pages < 1) pages = 1;
        saved = offline_count_pages(id, pages);
        if (saved <= 0) continue;
        memcpy(offlineIds[offlineN], id, sizeof(offlineIds[offlineN]));
        offlineIds[offlineN][sizeof(offlineIds[offlineN]) - 1] = '\0';
        offlinePages[offlineN] = pages;
        offlineSaved[offlineN] = saved;
        offlineBytes[offlineN] = ULLONG_MAX;
        offlineN++;
    }
    free(entries);
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    offlineFreeBytes = -1;
    if (sd) {
        s64 free_bytes;
        if (R_SUCCEEDED(fsFsGetFreeSpace(sd, "/", &free_bytes))) offlineFreeBytes = free_bytes;
    }
    if (offlineSel >= offlineN) offlineSel = offlineN > 0 ? offlineN - 1 : 0;
    if (offlineSel < 0) offlineSel = 0;
    for (int i = 0; selected[0] && i < offlineN; i++)
        if (!strcmp(selected,offlineIds[i])) { offlineSel = i; break; }
    int vis = offline_visible_rows();
    int last = offlineN > vis ? offlineN - vis : 0;
    offlineScroll = previousScroll < last ? previousScroll : last;
    if (offlineSel < offlineScroll) offlineScroll = offlineSel;
    if (offlineSel >= offlineScroll + vis) offlineScroll = offlineSel - vis + 1;
    offlineRefreshPending = 0;
}

static void offline_delete_selected(void) {
    if (downloadJob.thread || downloadPaused.chapters || downloadPendingCount) {
        info_screen("Encerre a fila antes de apagar.", "Use o botao Limpar fila em Baixados."); return;
    }
    if (offlineN <= 0 || offlineSel < 0 || offlineSel >= offlineN) return;
    char st[256] = {0}, cl[64] = {0};
    char line[180];
    store_entry(offlineIds[offlineSel], NULL, 0, st, sizeof(st), cl, sizeof(cl),
                NULL, 0, NULL, 0, NULL, NULL);
    snprintf(line, sizeof(line), "%.28s  %s", st[0] ? st : "(serie)", cl);
    SDL_Color red = { 238, 92, 92, 255 };
    if (!modal_wait_loop("Apagar offline?", line, "Remove as paginas salvas deste capitulo.",
                         "Seu progresso de leitura fica guardado.", red,
                         "A/toque = apagar    B/+ = manter", 1)) {
        return;
    }
    int removed = offline_delete_chapter_files(offlineIds[offlineSel], offlinePages[offlineSel]);
    page_cache_clear_book(offlineIds[offlineSel]);
    chap_download_status_changed();
    load_offline_manager();
    snprintf(line, sizeof(line), "%d paginas removidas do SD.", removed);
    if (removed > 0) success_screen("Paginas offline removidas.", line);
    else message_screen("Nenhuma pagina removida.", "Confira se o SD esta acessivel.");
}

static void offline_delete_all(void) {
    if (downloadJob.thread || downloadPaused.chapters || downloadPendingCount) {
        info_screen("Encerre a fila antes de apagar.", "Use o botao Limpar fila em Baixados."); return;
    }
    char line[120], sz[40];
    SDL_Color red = { 238, 92, 92, 255 };
    g_offlineTotalBytes = dir_total_size(OFFLINE_DIR);
    format_bytes(g_offlineTotalBytes, sz, sizeof(sz));
    snprintf(line, sizeof(line), "Remove TODO o offline (%s) do SD.", sz);
    if (!modal_wait_loop("Apagar tudo offline?", line, "Seu progresso de leitura fica guardado.",
                         "Nao da pra desfazer.", red, "A/toque = apagar tudo    B/+ = manter", 1)) {
        return;
    }
    rmrf(OFFLINE_DIR);
    mkdir(OFFLINE_DIR, 0777);
    memset(g_offline_counts, 0, sizeof(g_offline_counts));   // zera o cache de contagem
    store_clear_series_offline_all();                        // tira os selos do catalogo
    page_cache_cancel_obsolete(1);
    for (int i = 0; i < PAGE_CACHE_MAX; i++)
        if (!g_page_cache[i].thread && g_page_cache[i].fromOffline) page_cache_reset_entry(&g_page_cache[i]);
    chap_download_status_changed();
    load_offline_manager();
    success_screen("Offline apagado.", "Todo o conteudo offline foi removido do SD.");
}

static void reader_show_overlay(void) {
    reader_overlay_until = SDL_GetTicks() + READER_OVERLAY_MS;
}

static void reader_reset_touch(void) {
    memset(readerTouches, 0, sizeof(readerTouches));
    readerSwipeMoved = 0;
    readerPinching = 0;
    readerPinchLive = 0;
    readerPinchBaseDist = 0.0f;
    readerPinchBaseZoom = rd_zoom;
}

static void reader_view_rect(SDL_Rect *r) {
    r->x = 0;
    r->y = 0;
    r->w = LW();
    r->h = LH();
    if (g_reader_source == READER_SRC_DOC) {
        r->y = TB;
        r->h = LH() - TB - DOC_READER_BOTTOM_SAFE;
        if (r->h < 160) {
            r->y = 0;
            r->h = LH();
        }
    }
}

static int doc_epub_em(void) {
    int scale = g_doc_text_scale;
    if (scale < 0) scale = 0;
    if (scale >= DOC_TEXT_SCALE_COUNT) scale = DOC_TEXT_SCALE_COUNT - 1;
    return DOC_EPUB_EM_BASE + scale * DOC_EPUB_EM_STEP;
}

static float doc_pdf_width_factor(void) {
    // PDF e layout fixo nao tem "fonte" real. Usamos uma largura de leitura
    // discreta, sem pinch/double-tap, preservando a folha e o aspecto de livro.
    static const float factors[DOC_TEXT_SCALE_COUNT] = { 0.94f, 1.00f, 1.08f, 1.16f };
    int scale = g_doc_text_scale;
    if (scale < 0) scale = 0;
    if (scale >= DOC_TEXT_SCALE_COUNT) scale = DOC_TEXT_SCALE_COUNT - 1;
    return factors[scale];
}

static float reader_default_zoom(void) {
    return READER_ZOOM_MIN;
}

static int doc_page_from_ratio(int oldPage, int oldCount, int newCount) {
    if (newCount < 1) return 1;
    if (oldPage < 1) oldPage = 1;
    if (oldCount < 1) oldCount = 1;
    if (oldPage > oldCount) oldPage = oldCount;
    if (oldCount <= 1) return oldPage > newCount ? newCount : oldPage;
    double pos = (double)(oldPage - 1) / (double)(oldCount - 1);
    int next = 1 + (int)(pos * (double)(newCount - 1) + 0.5);
    if (next < 1) next = 1;
    if (next > newCount) next = newCount;
    return next;
}

static int doc_page_text_char_count(fz_page *page) {
    if (!page || !g_doc_ctx) return 9999;
    fz_stext_page *text = NULL;
    int count = 0;
    fz_var(text);
    fz_var(count);
    fz_try(g_doc_ctx) {
        fz_stext_options opts;
        memset(&opts, 0, sizeof(opts));
        text = fz_new_stext_page_from_page(g_doc_ctx, page, &opts);
        for (fz_stext_block *b = text ? text->first_block : NULL; b; b = b->next) {
            if (b->type != FZ_STEXT_BLOCK_TEXT) continue;
            for (fz_stext_line *ln = b->u.t.first_line; ln; ln = ln->next) {
                for (fz_stext_char *ch = ln->first_char; ch; ch = ch->next) {
                    if (ch->c > 32) count++;
                    if (count > 120) break;
                }
                if (count > 120) break;
            }
            if (count > 120) break;
        }
    }
    fz_always(g_doc_ctx) {
        if (text) fz_drop_stext_page(g_doc_ctx, text);
    }
    fz_catch(g_doc_ctx) {
        count = 9999; // falhou extracao: nao arrisca recortar texto.
    }
    return count;
}

static int doc_pixel_is_content(const unsigned char *p) {
    return p && (p[0] < 242 || p[1] < 242 || p[2] < 242);
}

static int doc_compute_art_crop(fz_pixmap *pix, SDL_Rect *crop, int textChars) {
    if (!pix || !crop || pix->w <= 0 || pix->h <= 0 || pix->stride < pix->w * 3) return 0;
    if (textChars > 60) return 0;

    int minX = pix->w, minY = pix->h, maxX = -1, maxY = -1;
    unsigned long long content = 0;
    for (int y = 0; y < pix->h; y++) {
        const unsigned char *row = pix->samples + (size_t)y * (size_t)pix->stride;
        for (int x = 0; x < pix->w; x++) {
            const unsigned char *px = row + (size_t)x * 3u;
            if (!doc_pixel_is_content(px)) continue;
            if (x < minX) minX = x;
            if (y < minY) minY = y;
            if (x > maxX) maxX = x;
            if (y > maxY) maxY = y;
            content++;
        }
    }
    crop->x = 0; crop->y = 0; crop->w = pix->w; crop->h = pix->h;
    if (maxX < minX || maxY < minY) return 0;

    int pad = 8;
    minX -= pad; minY -= pad; maxX += pad; maxY += pad;
    if (minX < 0) minX = 0;
    if (minY < 0) minY = 0;
    if (maxX >= pix->w) maxX = pix->w - 1;
    if (maxY >= pix->h) maxY = pix->h - 1;
    int cw = maxX - minX + 1;
    int ch = maxY - minY + 1;
    if (cw < pix->w * 34 / 100 || ch < pix->h * 34 / 100) return 0;

    unsigned long long area = (unsigned long long)cw * (unsigned long long)ch;
    double density = area ? (double)content / (double)area : 0.0;
    if (density < 0.12) return 0;

    crop->x = minX; crop->y = minY; crop->w = cw; crop->h = ch;
    return (cw < pix->w - 6 || ch < pix->h - 6);
}

// Tira vertical (webtoon/manhwa): proporcao absoluta bem maior que uma pagina
// normal de manga/HQ (~1.4-1.6) ou pagina dupla (larga). Independe da orientacao
// da tela, pra nao classificar manga comum como "tira" no modo TV (deitado).
#define READER_TALL_RATIO 2.3f
static int reader_page_is_tall(int tw, int th) {
    if (tw <= 0 || th <= 0) return 0;
    return (float)th / (float)tw >= READER_TALL_RATIO;
}

static float webtoon_texture_limit(SDL_Texture *tex, const SDL_Rect *view) {
    int w = 0, h = 0;
    if (!tex || SDL_QueryTexture(tex, NULL, NULL, &w, &h) || !reader_page_is_tall(w,h)) return -1;
    return webtoon_limit((float)h * view->w / w, view->h);
}
// Pagina normal de manga em PAISAGEM usa "preencher largura" (escolha do
// usuario): enche a largura da tela e rola na vertical, em vez de "conter" a
// pagina inteira (que numa tela larga fica pequena, com vao preto nas laterais).
// So vale fora de DOC, fora de tira alta (webtoon ja preenche largura) e fora
// do modo retrato (onde "conter" ja preenche a largura naturalmente).
// Auto: pagina normal de manga em PAISAGEM preenche largura (rola vertical).
static int reader_fill_width_mode(int tw, int th) {
    return g_reader_source != READER_SRC_DOC && !g_portrait && !reader_page_is_tall(tw, th);
}
// Preenche a largura de fato neste frame, ja considerando o modo de ajuste
// escolhido pelo usuario. Webtoon SEMPRE preenche largura; depois vale o modo
// explicito (Largura/Conter); Auto cai no comportamento por orientacao. Usado
// por scroll/reset/pan p/ saber se ha transbordo vertical a rolar.
static int reader_effective_fill_width(int tw, int th) {
    if (g_reader_source == READER_SRC_DOC) return 0;
    if (reader_page_is_tall(tw, th)) return 1;
    if (g_fit_mode == FIT_WIDTH) return 1;
    if (g_fit_mode == FIT_CONTAIN) return 0;
    return reader_fill_width_mode(tw, th);   // Auto
}
// Escala base: "conter" (caber inteira) ou "preencher largura". Tiras altas e o
// modo Largura/paisagem preenchem; o resto contem. Documentos tem caminho proprio.
static float reader_base_scale(int tw, int th) {
    if (tw <= 0 || th <= 0) return 1.0f;
    SDL_Rect view;
    reader_view_rect(&view);
    float sw = (float)view.w / (float)tw;
    float sh = (float)view.h / (float)th;
    if (g_reader_source == READER_SRC_DOC && g_doc_page_fill_view) return sw > sh ? sw : sh;
    if (g_reader_source == READER_SRC_DOC && !g_doc_reflowable) return sw * doc_pdf_width_factor();
    if (g_reader_source == READER_SRC_DOC) return sw;
    if (reader_page_is_tall(tw, th)) return sw;          // webtoon: sempre largura
    if (g_fit_mode == FIT_CONTAIN) return sw < sh ? sw : sh;
    if (g_fit_mode == FIT_WIDTH)   return sw;
    if (reader_fill_width_mode(tw, th)) return sw;       // Auto: paisagem
    return sw < sh ? sw : sh;                            // Auto: retrato
}
static void reader_clamp_pan(void) {
    int tw = 0, th = 0;
    if (!pageTex) { rd_pan_x = rd_pan_y = 0.0f; return; }
    SDL_QueryTexture(pageTex, NULL, NULL, &tw, &th);
    if (tw <= 0 || th <= 0) { rd_pan_x = rd_pan_y = 0.0f; return; }
    float base = reader_base_scale(tw, th);
    float w = tw * base * rd_zoom;
    float h = th * base * rd_zoom;
    SDL_Rect view;
    reader_view_rect(&view);
    float maxX = w > view.w ? (w - view.w) * 0.5f : 0.0f;
    float maxY = h > view.h ? (h - view.h) * 0.5f : 0.0f;
    // Rola enquanto o eixo nao couber (vertical funciona mesmo sem zoom = webtoon).
    if (maxX <= 0.0f) rd_pan_x = 0.0f;
    else { if (rd_pan_x < -maxX) rd_pan_x = -maxX; if (rd_pan_x > maxX) rd_pan_x = maxX; }
    if (maxY <= 0.0f) rd_pan_y = 0.0f;
    else { if (rd_pan_y < -maxY) rd_pan_y = -maxY; if (rd_pan_y > maxY) rd_pan_y = maxY; }
}

static void reader_reset_view(void) {
    // Modo de ajuste salvo desta serie (Auto se nao houver). Barato (lookup em
    // memoria) e idempotente com reader_cycle_fit, que salva antes de chamar aqui.
    g_fit_mode = store_get_fit_mode(curSeriesId, FIT_AUTO);
    rd_zoom = reader_default_zoom();
    rd_pan_x = rd_pan_y = 0.0f;
    // Tiras altas e documentos comecam no topo, nao no meio da pagina.
    int tw = 0, th = 0;
    if (pageTex) SDL_QueryTexture(pageTex, NULL, NULL, &tw, &th);
    SDL_Rect view;
    reader_view_rect(&view);
    if (reader_effective_fill_width(tw, th) ||
        (g_reader_source == READER_SRC_DOC && !g_doc_page_fill_view)) {
        float h = th * reader_base_scale(tw, th) * rd_zoom;
        if (h > view.h) rd_pan_y = (h - (float)view.h) * 0.5f;   // +maxY = topo
    }
    reader_reset_touch();
    reader_show_overlay();
}

// Cicla o modo de ajuste (Auto -> Conter -> Largura), persiste por serie e
// re-encaixa a pagina. So faz sentido em fontes de imagem (nao em PDF/EPUB).
static void reader_cycle_fit(void) {
    g_fit_mode = (g_fit_mode + 1) % FIT_COUNT;
    if (curSeriesId[0]) store_set_fit_mode(curSeriesId, g_fit_mode);
    reader_reset_view();
}

// Analogicos no reader (chamado 1x por frame quando screen == SC_READER):
//   R-stick (eixos 2/3) = zoom in/out  | L-stick (eixos 0/1) = mover (pan)
// Compatibilidade com 1 Joy-Con: se so houver 1 stick (2 eixos), ele faz o pan
// e o zoom continua disponivel pelo touch (pinca/duplo toque). Convencao "camera":
// empurrar pra cima mostra o topo, pra direita mostra a direita.
static int reader_analog_update(void) {
    if (!g_joy) return 0;
    if (g_reader_source == READER_SRC_DOC && g_doc_reflowable) return 0;  // EPUB (reflow) usa tamanho de texto; PDF (fixo) tem zoom livre, igual imagem
    if (!pageTex) return 0;

    int naxes = SDL_JoystickNumAxes(g_joy);
    if (naxes <= 0) return 0;
    g_joy_axes = naxes;
    int twoSticks = (naxes >= 4);

    const int DEAD = 7000;          // ~21% de zona morta
    const float RANGE = 32767.0f;
    int changed = 0;

    SDL_JoystickUpdate();

    // ---- ZOOM: R-stick Y (so com dois sticks) ----
    if (twoSticks) {
        int ry = SDL_JoystickGetAxis(g_joy, 3);
        if (ry > DEAD || ry < -DEAD) {
            float v = (float)ry / RANGE;          // -1..1 (cima = negativo)
            float oldZoom = rd_zoom;
            rd_zoom *= (1.0f - v * 0.045f);       // cima = zoom in
            if (rd_zoom < READER_ZOOM_MIN) rd_zoom = READER_ZOOM_MIN;
            if (rd_zoom > READER_ZOOM_MAX) rd_zoom = READER_ZOOM_MAX;
            if (rd_zoom != oldZoom) {
                float k = oldZoom > 0.0f ? rd_zoom / oldZoom : 1.0f;  // zoom ao redor do centro
                rd_pan_x *= k;
                rd_pan_y *= k;
                changed = 1;
            }
        }
    }

    // ---- PAN: L-stick (dois sticks) ou stick unico (1 Joy-Con) ----
    int px = SDL_JoystickGetAxis(g_joy, 0);
    int py = SDL_JoystickGetAxis(g_joy, 1);
    const float panStep = 20.0f;    // px/frame em deflexao total
    if (px > DEAD || px < -DEAD) { rd_pan_x -= ((float)px / RANGE) * panStep; changed = 1; }
    if (py > DEAD || py < -DEAD) { rd_pan_y -= ((float)py / RANGE) * panStep; changed = 1; }

    if (changed) {
        reader_clamp_pan();
        reader_show_overlay();
        g_last_activity = SDL_GetTicks();
    }
    return changed;
}

static int doc_engine_init(void) {
    g_doc_ctx = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
    if (!g_doc_ctx) return 0;
    fz_try(g_doc_ctx) {
        fz_register_document_handlers(g_doc_ctx);
    }
    fz_catch(g_doc_ctx) {
        fz_drop_context(g_doc_ctx);
        g_doc_ctx = NULL;
        return 0;
    }
    return 1;
}

static void doc_free_page_texture(void) {
    if (!g_doc_page_tex) return;
    if (pageTex == g_doc_page_tex) {
        pageTex = NULL;
        pageTexPage = 0;
    }
    SDL_DestroyTexture(g_doc_page_tex);
    g_doc_page_tex = NULL;
}

static void doc_close(void) {
    doc_free_page_texture();
    if (g_doc && g_doc_ctx) {
        fz_drop_document(g_doc_ctx, g_doc);
    }
    g_doc = NULL;
    g_doc_reflowable = 0;
    g_doc_failed_page = 0;
    g_doc_page_fill_view = 0;
}

static void doc_load_saved_scale(void) {
    g_doc_text_scale = store_get_doc_scale(curBookId, DOC_TEXT_SCALE_DEFAULT);
    if (g_doc_text_scale < 0) g_doc_text_scale = 0;
    if (g_doc_text_scale >= DOC_TEXT_SCALE_COUNT) g_doc_text_scale = DOC_TEXT_SCALE_COUNT - 1;
}

static int doc_pixmap_looks_like_reading_page(fz_pixmap *pix, int textChars, int hasArtCrop) {
    if (!pix || pix->w <= 0 || pix->h <= 0 || pix->n < 3 || pix->stride < pix->w * pix->n) return 0;
    if (hasArtCrop) return 0;              // capa/arte deve manter as cores originais.

    int stepX = pix->w / 64;
    int stepY = pix->h / 96;
    if (stepX < 1) stepX = 1;
    if (stepY < 1) stepY = 1;
    int total = 0, bright = 0, dark = 0, colorful = 0;
    for (int y = 0; y < pix->h; y += stepY) {
        const unsigned char *row = pix->samples + (size_t)y * (size_t)pix->stride;
        for (int x = 0; x < pix->w; x += stepX) {
            const unsigned char *p = row + (size_t)x * (size_t)pix->n;
            int r = p[0], g = p[1], b = p[2];
            int maxc = r > g ? (r > b ? r : b) : (g > b ? g : b);
            int minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
            int lum = (r * 30 + g * 59 + b * 11) / 100;
            total++;
            if (r > 235 && g > 235 && b > 235) bright++;
            if (lum < 95) dark++;
            if (maxc - minc > 45 && lum > 70 && lum < 235) colorful++;
        }
    }
    if (total <= 0) return 0;
    int brightPct = bright * 100 / total;
    int darkPct = dark * 100 / total;
    int colorfulPct = colorful * 100 / total;
    // Mesmo com texto extraivel, confirma que a pagina parece folha clara.
    // Isso evita tingir capas/ilustracoes coloridas que tambem tenham texto.
    if (textChars > 60) return brightPct >= 35 && colorfulPct <= 28;
    return brightPct >= 48 && darkPct >= 1 && colorfulPct <= 18;
}

static void doc_apply_night_pixmap(fz_pixmap *pix, int textChars, int hasArtCrop) {
    if (!g_doc_night_mode) return;
    if (!doc_pixmap_looks_like_reading_page(pix, textChars, hasArtCrop)) return;
    // Mapeia preto -> texto quente claro e branco -> fundo escuro, mantendo
    // anti-aliasing e tons intermediarios sem precisar redesenhar o PDF/EPUB.
    fz_tint_pixmap(g_doc_ctx, pix, 0xd8d0b8, 0x10141d);
}

static void doc_toggle_night_mode(void) {
    if (g_reader_source != READER_SRC_DOC) return;
    g_doc_night_mode = !g_doc_night_mode;
    store_save_doc_night(g_doc_night_mode);
    if (g_doc) {
        doc_free_page_texture();
        doc_render_current_page();
    }
    reader_show_overlay();
}

static void doc_engine_exit(void) {
    doc_close();
    if (g_doc_ctx) {
        fz_drop_context(g_doc_ctx);
        g_doc_ctx = NULL;
    }
}

static int doc_open_file(const char *path) {
    if (!g_doc_ctx || !path || !path[0]) return 0;
    doc_close();
    int ok = 0;
    fz_try(g_doc_ctx) {
        g_doc = fz_open_document(g_doc_ctx, path);
        g_doc_reflowable = fz_is_document_reflowable(g_doc_ctx, g_doc);
        if (g_doc_reflowable) {
            SDL_Rect view;
            reader_view_rect(&view);
            fz_layout_document(g_doc_ctx, g_doc, view.w, view.h, doc_epub_em());
        }
        pageCount = fz_count_pages(g_doc_ctx, g_doc);
        ok = pageCount > 0;
    }
    fz_catch(g_doc_ctx) {
        if (g_doc) {
            fz_drop_document(g_doc_ctx, g_doc);
            g_doc = NULL;
        }
        g_doc_reflowable = 0;
        ok = 0;
    }
    if (!ok) {
        doc_close();
        pageCount = 1;
        return 0;
    }
    if (curPage < 1) curPage = 1;
    if (curPage > pageCount) curPage = pageCount;
    g_doc_failed_page = 0;
    pageTex = NULL;
    pageTexPage = 0;
    reader_pending_view_reset = 1;
    return 1;
}

static int doc_render_current_page(void) {
    if (!g_doc || !g_doc_ctx || g_reader_source != READER_SRC_DOC) return 0;
    if (g_doc_page_tex && pageTexPage == curPage) {
        pageTex = g_doc_page_tex;
        return 1;
    }
    doc_free_page_texture();
    g_doc_page_fill_view = 0;
    if (curPage < 1) curPage = 1;
    if (curPage > pageCount) curPage = pageCount;

    fz_page *page = NULL;
    fz_pixmap *pix = NULL;
    int ok = 0;
    fz_var(page);
    fz_var(pix);
    fz_try(g_doc_ctx) {
        page = fz_load_page(g_doc_ctx, g_doc, curPage - 1);
        int textChars = doc_page_text_char_count(page);
        fz_rect bounds = fz_bound_page(g_doc_ctx, page);
        float pw = bounds.x1 - bounds.x0;
        float ph = bounds.y1 - bounds.y0;
        if (pw < 1.0f) pw = 1.0f;
        if (ph < 1.0f) ph = 1.0f;
        SDL_Rect view;
        reader_view_rect(&view);
        float sx = (float)view.w / pw;
        float sy = (float)view.h / ph;
        float fit = sx < sy ? sx : sy;
        float ss = 2.0f;
        float longFit = (pw > ph ? pw : ph) * fit;
        if (longFit * ss > 2200.0f) ss = 2200.0f / longFit;
        if (ss < 1.0f) ss = 1.0f;
        pix = fz_new_pixmap_from_page(g_doc_ctx, page, fz_scale(fit * ss, fit * ss),
                                      fz_device_rgb(g_doc_ctx), 0);
        SDL_Rect crop;
        int hasArtCrop = doc_compute_art_crop(pix, &crop, textChars);
        doc_apply_night_pixmap(pix, textChars, hasArtCrop);
        SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormatFrom(
            pix->samples, pix->w, pix->h, 24, pix->stride, SDL_PIXELFORMAT_RGB24);
        if (surf) {
            SDL_Surface *useSurf = surf;
            SDL_Surface *cropSurf = NULL;
            if (hasArtCrop && crop.w > 0 && crop.h > 0) {
                cropSurf = SDL_CreateRGBSurfaceWithFormat(0, crop.w, crop.h, 24, SDL_PIXELFORMAT_RGB24);
                if (cropSurf) {
                    SDL_Rect dst = { 0, 0, crop.w, crop.h };
                    SDL_BlitSurface(surf, &crop, cropSurf, &dst);
                    useSurf = cropSurf;
                }
            }
            g_doc_page_tex = SDL_CreateTextureFromSurface(gRen, useSurf);
            if (cropSurf) SDL_FreeSurface(cropSurf);
            SDL_FreeSurface(surf);
            if (g_doc_page_tex) {
                SDL_SetTextureScaleMode(g_doc_page_tex, SDL_ScaleModeLinear);
                pageTex = g_doc_page_tex;
                pageTexPage = curPage;
                g_doc_page_fill_view = hasArtCrop ? 1 : 0;
                g_doc_failed_page = 0;
                ok = 1;
            }
        }
    }
    fz_always(g_doc_ctx) {
        if (pix) fz_drop_pixmap(g_doc_ctx, pix);
        if (page) fz_drop_page(g_doc_ctx, page);
    }
    fz_catch(g_doc_ctx) {
        doc_free_page_texture();
        g_doc_failed_page = 1;
        ok = 0;
    }
    if (!ok) g_doc_failed_page = 1;
    if (!ok) g_doc_page_fill_view = 0;
    if (ok && reader_pending_view_reset) {
        reader_pending_view_reset = 0;
        reader_reset_view();
    }
    if (ok) {
        store_continue_restore(curBookId);
        store_mark_page_shown(curBookId, curPage, pageCount);
        reader_start_next_prompt();
    }
    return ok;
}

static void doc_on_orientation_changed(void) {
    if (!g_doc || g_reader_source != READER_SRC_DOC) return;
    int oldPage = curPage;
    int oldCount = pageCount;
    if (g_doc_reflowable) {
        fz_try(g_doc_ctx) {
            SDL_Rect view;
            reader_view_rect(&view);
            fz_layout_document(g_doc_ctx, g_doc, view.w, view.h, doc_epub_em());
            pageCount = fz_count_pages(g_doc_ctx, g_doc);
            curPage = doc_page_from_ratio(oldPage, oldCount, pageCount);
        }
        fz_catch(g_doc_ctx) {
            g_doc_failed_page = 1;
        }
    }
    if (pageCount < 1) pageCount = 1;
    if (curPage > pageCount) curPage = pageCount;
    if (curPage < 1) curPage = 1;
    reader_pending_view_reset = 1;
    doc_free_page_texture();
    store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
    doc_render_current_page();
}

static void doc_cycle_text_size(void) {
    if (g_reader_source != READER_SRC_DOC) return;
    int oldPage = curPage;
    int oldCount = pageCount;
    g_doc_text_scale = (g_doc_text_scale + 1) % DOC_TEXT_SCALE_COUNT;
    store_set_doc_scale(curBookId, g_doc_text_scale);
    if (!g_doc) {
        reader_show_overlay();
        return;
    }
    if (g_doc_reflowable) {
        fz_try(g_doc_ctx) {
            SDL_Rect view;
            reader_view_rect(&view);
            fz_layout_document(g_doc_ctx, g_doc, view.w, view.h, doc_epub_em());
            pageCount = fz_count_pages(g_doc_ctx, g_doc);
            curPage = doc_page_from_ratio(oldPage, oldCount, pageCount);
        }
        fz_catch(g_doc_ctx) {
            g_doc_failed_page = 1;
        }
    }
    if (pageCount < 1) pageCount = 1;
    if (curPage > pageCount) curPage = pageCount;
    if (curPage < 1) curPage = 1;
    reader_pending_view_reset = 1;
    doc_free_page_texture();
    store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
    doc_render_current_page();
    reader_show_overlay();
}

static void reader_leave(void) {
    store_flush();
    if (g_reader_back == SC_CHAPTERS && g_ser) {
        if (chapterFilter == READ_DOWNLOADED && chapSel >= 0 && chapSel < chapVisCount)
            chapterScanFocus = chapVisMap[chapSel];
        if (g_reader_source == READER_SRC_DOC) {
            for (int i = 0; i < chapCount; i++)
                if (!strcmp(json_str(chap_at_raw(i), "id", ""), curBookId)) chapterReading[i].saved = -1;
        }
        chap_refresh_reading();
        if (chapterFilter == READ_DOWNLOADED) chapterScan = 0;
    }
    browse_cancel(&chapterJob);
    page_cache_cancel_obsolete(1);
    if (g_reader_source == READER_SRC_DOC) {
        doc_close();
    } else {
        pageTex = NULL;
        pageTexPage = 0;
    }
    next_prompt_started = 0;
    next_prompt_cancelled = 0;
    reader_reset_touch();
}

static void reader_page_rect(SDL_Rect *dst) {
    int tw = 0, th = 0;
    SDL_Rect view;
    reader_view_rect(&view);
    *dst = view;
    if (!pageTex) return;
    SDL_QueryTexture(pageTex, NULL, NULL, &tw, &th);
    if (tw <= 0 || th <= 0) return;
    float scale = reader_base_scale(tw, th);
    int w = (int)(tw * scale * rd_zoom);
    int h = (int)(th * scale * rd_zoom);
    dst->w = w; dst->h = h;
    dst->x = view.x + (view.w - w) / 2 + (int)rd_pan_x;
    dst->y = view.y + (view.h - h) / 2 + (int)rd_pan_y;
}

static int reader_has_next_chapter(void) {
    if (g_reader_source != READER_SRC_REMOTE || g_offline_mode || !g_ser ||
        curChapIndex < 0 || curChapIndex + 1 >= chapCount) return 0;
    cJSON *next = chap_at_raw(curChapIndex + 1);
    return json_str(next, "id", "")[0] && json_str(next, "pageBase", "")[0];
}
// Abre o proximo capitulo usando indice REAL no array (nao invertido)
static cJSON *chap_at_real(int i) { return chap_at_raw(i); }

static void reader_start_next_prompt(void) {
    if (!pageTex || pageTexPage != curPage || !webtoon_at_page_end()) return;
    if (fingerDown || readerTouches[0].active || readerTouches[1].active) return;
    if (curPage == pageCount && reader_has_next_chapter() && !next_prompt_cancelled && next_prompt_started == 0) {
        next_prompt_started = SDL_GetTicks();
    }
}

static void reader_open_page(int n, int atBottom) {
    (void)atBottom;
    if (n < 1) n = 1;
    if (n > pageCount) n = pageCount;
    if (pageTex && pageTexPage == curPage && n == curPage) {
        page_cache_prefetch_around();
        reader_start_next_prompt();
        return;
    }
    curPage = n;
    reader_pending_view_reset = 1;
    next_prompt_started = 0;
    next_prompt_cancelled = 0;
    if (g_reader_source == READER_SRC_DOC) g_doc_failed_page = 0;
    store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
    page_cache_request(curPage);
    page_cache_apply_current();
    page_cache_prefetch_around();
    if (pageTexPage != curPage) reader_show_overlay();
}

static int reader_parse_page(const char *s, int max) {
    int n = 0;
    if (!s || !*s || max < 1) return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return 0;
        int digit = *s - '0';
        if (n > max / 10 || (n == max / 10 && digit > max % 10)) return 0;
        n = n * 10 + digit;
    }
    return n;
}

static void reader_jump_prompt(void) {
    SwkbdConfig keyboard;
    if (R_FAILED(swkbdCreate(&keyboard, 0))) return;
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetType(&keyboard, SwkbdType_NumPad);
    swkbdConfigSetStringLenMax(&keyboard, 10);
    char page[16] = {0}, hint[64];
    snprintf(hint, sizeof(hint), "Ir para pagina de 1 a %d", pageCount);
    swkbdConfigSetGuideText(&keyboard, hint);
    Result rc = swkbdShow(&keyboard, page, sizeof(page));
    swkbdClose(&keyboard);
    if (R_FAILED(rc) || !page[0]) return;
    int target = reader_parse_page(page, pageCount);
    if (target) reader_open_page(target, 0);
    else message_screen("Pagina fora do intervalo.", hint);
}

static void reader_navigation(void) {
    if (next_prompt_started) {
        next_prompt_started = 0;
        next_prompt_cancelled = 1;
    }
    int selected = 0;
    SDL_Event event;
    int oldCount = 0;
    int mark = store_get_bookmark(curBookId, &oldCount);
    if (mark && g_reader_source == READER_SRC_DOC && g_doc_reflowable)
        mark = doc_page_from_ratio(mark, oldCount, pageCount);
    if (mark > pageCount) mark = pageCount;
    int validPage = pageTex && pageTexPage == curPage;
    const char *labels[] = {"Ir para pagina", "Salvar marcador", "Abrir marcador", "Remover marcador", "Voltar"};
    if (!validPage) labels[1] = "Salvar (aguarde a pagina)";
    if (!mark) { labels[2] = "Sem marcador salvo"; labels[3] = "Nada para remover"; }
    while (appletMainLoop()) {
        int action = -1;
        Btn buttons[5];
        for (int i = 0; i < 5; i++) buttons[i] = (Btn){(LW()-480)/2, LH()/2 - 108 + 56*i, 480, 48, labels[i]};
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) return;
            if (event.type == SDL_JOYBUTTONDOWN) {
                int b = event.jbutton.button;
                if (b == JOY_B || b == JOY_PLUS || b == JOY_MINUS) { action = 4; break; }
                if (b == JOY_UP) selected = (selected + 4) % 5;
                if (b == JOY_DOWN) selected = (selected + 1) % 5;
                if (b == JOY_A) { action = selected; break; }
            } else if (event.type == SDL_FINGERUP) {
                int x, y;
                screen_to_logical(event.tfinger.x, event.tfinger.y, &x, &y);
                for (int i = 0; i < 5; i++) if (btn_hit(buttons[i], x, y)) action = i;
                if (action >= 0) break;
            }
        }
        if (action == 0) { reader_jump_prompt(); break; }
        if (action == 1 && validPage) {
            if (store_set_bookmark(curBookId, curPage, pageCount)) success_screen("Marcador salvo.", "O progresso de leitura continua separado.");
            else message_screen("Nao consegui salvar o marcador.", "Confira o SD e tente novamente.");
            break;
        }
        if (action == 2 && mark > 0) { reader_open_page(mark, 0); break; }
        if (action == 3 && mark > 0) {
            if (store_set_bookmark(curBookId, 0, 0)) info_screen("Marcador removido.", "O progresso e os arquivos foram mantidos.");
            else message_screen("Nao consegui remover o marcador.", "Confira o SD e tente novamente.");
            break;
        }
        if (action == 4) break;
        begin_frame();
        draw_background();
        char info[80];
        if (mark) snprintf(info, sizeof(info), "Pagina %d/%d  |  Marcador: %d", curPage, pageCount, mark);
        else snprintf(info, sizeof(info), "Pagina %d/%d", curPage, pageCount);
        text_draw_fit(gRen, "Navegar na leitura", buttons[0].x, buttons[0].y - 92, 480, COL_HEAD, 1);
        text_draw_fit(gRen, info, buttons[0].x, buttons[0].y - 52, 480, COL_TEXT, 0);
        for (int i = 0; i < 5; i++) {
            btn_draw(buttons[i]);
            if (i == selected) {
                SDL_Rect border = {buttons[i].x, buttons[i].y, buttons[i].w, buttons[i].h};
                SDL_SetRenderDrawColor(gRen, 250, 215, 120, 255);
                SDL_RenderDrawRect(gRen, &border);
            }
        }
        draw_footer("Cima/baixo: escolher   A: confirmar   B: voltar");
        end_frame();
        SDL_Delay(32);
    }
    reader_show_overlay();
}
// dir > 0 = avancar; dir < 0 = voltar.
static void reader_advance(int dir) {
    int target = curPage;
    if (dir > 0 && curPage < pageCount) target++;
    if (dir < 0 && curPage > 1) target--;
    reader_open_page(target, 0);
}

static int reader_webtoon_scroll(float delta) {
    if (!pageTex || pageTexPage != curPage || g_reader_source == READER_SRC_DOC ||
        g_fit_mode == FIT_CONTAIN || rd_zoom > reader_default_zoom() + 0.01f) return 0;
    SDL_Rect view;
    reader_view_rect(&view);
    float limit = webtoon_texture_limit(pageTex,&view);
    if (limit <= 0) return 0;
    int next = curPage < pageCount, prev = curPage > 1;
    PageCacheEntry *adjacent = delta < 0 && next ? page_cache_find(curBookId,pageBase,curPage+1) :
                               delta > 0 && prev ? page_cache_find(curBookId,pageBase,curPage-1) : NULL;
    float other = adjacent ? webtoon_texture_limit(adjacent->tex,&view) : -1;
    float pan = rd_pan_y;
    float seam = view.h * 0.5f;
    int dir = webtoon_step(&pan,delta,limit,other,seam);
    if (!dir) {
        rd_pan_y = pan;
        return 1;
    }
    // The neighbor is already textured. Keep the active gesture across the boundary.
    curPage += dir;
    pageTex = adjacent->tex;
    pageTexPage = curPage;
    adjacent->lastUsed = SDL_GetTicks();
    rd_pan_x = 0;
    rd_pan_y = pan;
    next_prompt_started = 0;
    next_prompt_cancelled = 0;
    store_record(curBookId,curPage,curSeriesId,curSeriesTitle,curChapLabel,pageBase,curSeriesCover,pageCount);
    reader_mark_visible();
    page_cache_prefetch_around();
    return 1;
}

static float webtoon_current_limit(void) {
    if (!pageTex || pageTexPage != curPage || g_reader_source == READER_SRC_DOC) return -1;
    SDL_Rect view;
    reader_view_rect(&view);
    int w = 0, h = 0;
    if (SDL_QueryTexture(pageTex,NULL,NULL,&w,&h) || !reader_page_is_tall(w,h)) return -1;
    return webtoon_limit(h * reader_base_scale(w,h) * rd_zoom,view.h);
}

static int webtoon_at_page_end(void) {
    float limit = webtoon_current_limit();
    return limit <= 0 || rd_pan_y <= -limit + 1;
}

static void reader_mark_visible(void) {
    if (curPage < pageCount || webtoon_at_page_end())
        store_mark_page_shown(curBookId,curPage,pageCount);
    else store_mark_reading_started(curBookId);
}

static void reader_draw_webtoon_neighbors(SDL_Rect current) {
    if (!pageTex || pageTexPage != curPage || g_reader_source == READER_SRC_DOC ||
        g_fit_mode == FIT_CONTAIN || rd_zoom > reader_default_zoom() + 0.01f) return;
    SDL_Rect view;
    reader_view_rect(&view);
    if (webtoon_texture_limit(pageTex,&view) <= 0) return;
    int above = current.y > view.y, below = current.y + current.h < view.y + view.h;
    if (!above && !below) return;
    int page = above ? curPage - 1 : curPage < pageCount ? curPage + 1 : 0;
    if (page < 1) return;
    PageCacheEntry *e = page_cache_find(curBookId,pageBase,page);
    float limit = e ? webtoon_texture_limit(e->tex,&view) : -1;
    if (limit <= 0) return;
    int h = (int)(2 * limit + view.h);
    SDL_Rect dst = {current.x, above ? current.y - h : current.y + current.h, current.w,h};
    SDL_RenderCopy(gRen,e->tex,NULL,&dst);
}

// Controle: em tira alta, rola ~uma tela; so vira a pagina ao chegar no fim.
static void reader_scroll_or_turn(int dir) {
    int tw = 0, th = 0;
    if (pageTex) SDL_QueryTexture(pageTex, NULL, NULL, &tw, &th);
    SDL_Rect view;
    reader_view_rect(&view);
    float h = th * reader_base_scale(tw, th) * rd_zoom;
    float maxY = h > view.h ? (h - (float)view.h) * 0.5f : 0.0f;
    if (reader_page_is_tall(tw,th) && g_reader_source != READER_SRC_DOC && g_fit_mode != FIT_CONTAIN &&
        pageTexPage == curPage && rd_zoom <= reader_default_zoom() + 0.01f) {
        int oldPage = curPage;
        float oldPan = rd_pan_y;
        reader_webtoon_scroll((dir > 0 ? -1 : 1) * view.h * 0.82f);
        if (oldPage != curPage || rd_pan_y != oldPan) return;
    }
    int scrollable = maxY > 1.0f &&
                     (reader_effective_fill_width(tw, th) ||
                      (g_reader_source == READER_SRC_DOC && !g_doc_page_fill_view) ||
                      rd_zoom > reader_default_zoom() + 0.01f);
    if (scrollable) {
        float step = (float)view.h * 0.82f;
        if (dir > 0 && rd_pan_y > -maxY + 1.0f) {        // descer na tira
            rd_pan_y -= step; reader_clamp_pan(); reader_show_overlay(); return;
        }
        if (dir < 0 && rd_pan_y <  maxY - 1.0f) {        // subir na tira
            rd_pan_y += step; reader_clamp_pan(); reader_show_overlay(); return;
        }
    }
    reader_advance(dir);                                  // fim da tira / pagina normal
}

static void reader_open_next_chapter_now(void) {
    if (!reader_has_next_chapter()) return;
    int nextReal = curChapIndex + 1;
    cJSON *c = chap_at_real(nextReal);
    if (!c) return;
    const char *pb = json_str(c, "pageBase", "");
    if (!pb[0]) return;
    snprintf(pageBase, sizeof(pageBase), "%s%s", g_server, pb);
    pageCount = json_int(c, "pages", 1);
    if (pageCount < 1) pageCount = 1;
    snprintf(curChapLabel, sizeof(curChapLabel), "#%s", chap_num(c));
    snprintf(curBookId, sizeof(curBookId), "%s", json_str(c, "id", ""));
    curChapIndex = nextReal;
    for (int i = 0; i < chapVisCount; i++) if (chapVisMap[i] == nextReal) { chapSel = i; break; }
    refresh_chapter_scroll();
    curPage = store_get_progress(curBookId);
    if (curPage > pageCount) curPage = pageCount;
    pageTex = NULL;
    pageTexPage = 0;
    reader_pending_view_reset = 1;
    next_prompt_started = 0;
    next_prompt_cancelled = 0;
    store_record(curBookId, curPage, curSeriesId, curSeriesTitle, curChapLabel, pageBase, curSeriesCover, pageCount);
    page_cache_request(curPage);
    page_cache_apply_current();
    page_cache_prefetch_around();
    reader_show_overlay();
}

static void reader_tick(void) {
    page_cache_pump(screen == SC_READER);
    if (screen != SC_READER) return;
    if (g_reader_source != READER_SRC_DOC || !g_doc_failed_page) page_cache_apply_current();
    page_cache_prefetch_around();
    if (curPage == pageCount && next_prompt_started && !webtoon_at_page_end()) next_prompt_started = 0;
    if (curPage == pageCount && pageTex && pageTexPage == curPage && webtoon_current_limit() > 0)
        reader_mark_visible();
    if (curPage == pageCount && !next_prompt_started && !next_prompt_cancelled)
        reader_start_next_prompt();
    if (!next_prompt_started || next_prompt_cancelled) return;
    if (readerTouches[0].active || readerTouches[1].active) {
        next_prompt_started = SDL_GetTicks();
        return;
    }
    if (SDL_GetTicks() - next_prompt_started >= NEXT_CHAPTER_MS) reader_open_next_chapter_now();
}

// ---------------- render ----------------
static void draw_topbar_reserved(const char *title, Btn left, int rightX) {
    SDL_SetRenderDrawColor(gRen, 16, 20, 31, 245);
    SDL_Rect bar = { 0, 0, LW(), TB };
    SDL_RenderFillRect(gRen, &bar);
    SDL_SetRenderDrawColor(gRen, 54, 70, 96, 255);
    SDL_RenderDrawLine(gRen, 0, TB - 1, LW(), TB - 1);
    btn_draw(left);
    btn_draw(btn_rotate());
    if (title) {
        int maxW = rightX - (left.x + left.w + 24);
        if (maxW < 60) maxW = 60;
        text_draw_fit(gRen, title, left.x + left.w + 16, 12, maxW, COL_HEAD, 0);
    }
}

static void draw_topbar(const char *title, Btn left) {
    draw_topbar_reserved(title, left, btn_rotate().x);
}

static void render_series(void) {
    draw_background();
    cover_priority_begin();
    cover_cache_pump();
    const char *catTitle = catalogFavorites ? "Favoritos" : current_area_label();
    int shownStart = catCount > 0 ? catSel + 1 : 0;
    int shownEnd = shownStart;
    SDL_SetRenderDrawColor(gRen, 16, 20, 31, 245);
    SDL_Rect tbar = { 0, 0, LW(), TB };
    SDL_RenderFillRect(gRen, &tbar);
    SDL_SetRenderDrawColor(gRen, 54, 70, 96, 255);
    SDL_RenderDrawLine(gRen, 0, TB - 1, LW(), TB - 1);
    btn_draw(btn_exit());
    btn_draw(btn_continue());
    btn_draw(catalogFavorites ? btn_catalog_home() : btn_favorites());
    btn_draw(btn_settings());
    btn_draw(btn_rotate());

    if (catCount == 0) {
        if (browse_busy(&catalogJob)) draw_empty_state("Carregando acervo", "Voce pode voltar ou trocar de area.");
        else if (g_offline_mode) draw_empty_state("Biblioteca online indisponivel", "Sem internet, use Continuar lendo para abrir o que ja foi salvo.");
        else if (catalogLoadFailed && catalogFavorites) draw_empty_state("Nao consegui carregar Favoritos", "Verifique a conexao e tente novamente.");
        else if (catalogLoadFailed) draw_empty_state("Nao consegui carregar o acervo", "Verifique internet/login e tente novamente.");
        else if (catalogFavorites) draw_empty_state("Nenhum favorito ainda", "Abra uma obra e use Favoritar para ela aparecer aqui.");
        else if (g_search[0] && areaIdx == AREA_BOOKS) draw_empty_state("Nada encontrado em Livros", "Tente menos palavras, outra grafia ou X para limpar a busca.");
        else if (g_search[0]) draw_empty_state("Nada encontrado", "Tente outra busca ou X para limpar e voltar ao acervo.");
        else if (catTotal > 1) draw_empty_state("Nenhuma obra nesta pagina", "Use < Pag ou Pag > para continuar no acervo.");
        else draw_empty_state("Nada encontrado", "Troque a area ou tente buscar por outro nome.");
    } else {
        CatalogView view = catalog_view();
        int start, end, top = catalog_view_top();
        catalog_visible_range(view, catScroll, &start, &end);
        SDL_Rect clip = {0, top, LW(), view.height};
        SDL_RenderSetClipRect(gRen, &clip);
        if (!catViewMode) {
            int gap = grid_gap(), cardW = grid_card_w(), coverH = grid_cover_h();
            for (int idx = start; idx < end; idx++) series_cover_texture(cat_series_at(idx), 0);
            if (catSel >= start && catSel < end) series_cover_texture(cat_series_at(catSel), 1);
            for (int idx = start; idx < end; idx++) {
                int x = gap + (idx % view.columns) * (cardW + gap);
                int y = top + (idx / view.columns) * view.row_height - catScroll;
                cJSON *s = cat_series_at(idx);
                const char *title = json_str(s, "title", "(sem titulo)");
                if (idx == catSel) draw_selected_card_focus(x, y, cardW, coverH);
                SDL_Texture *cover = series_cover_texture(s, 1);
                if (cover) draw_cover_texture(cover, x, y, cardW, coverH);
                else       draw_cover_placeholder(x, y, cardW, coverH, title);
                if (areaIdx != AREA_BOOKS) draw_offline_badge(x + cardW - 52, y + 6, store_get_series_offline(json_str(s, "id", "")));
                catalog_draw_title(title, x, y + coverH + 5, cardW, COL_SOFT);
            }
            // Reserve capacity for visible covers before preparing the next row.
            if (!fingerDown && !g_cover_started_this_frame && end < catCount &&
                catScroll + view.height >= (end / view.columns) * view.row_height - 96) {
                int nextEnd = end + view.columns;
                for (int i = end; i < catCount && i < nextEnd; i++) {
                    series_cover_texture(cat_series_at(i), 1);
                    if (g_cover_started_this_frame) break;
                }
            }
        } else {
            for (int idx = start; idx < end; idx++) {
                int y = top + idx * ROW_H - catScroll;
                cJSON *s = cat_series_at(idx);
                const char *title = json_str(s, "title", "(sem titulo)");
                draw_row_shell(y, idx == catSel);
                catalog_draw_title(title, 24, y + 22, LW() - 116, COL_TEXT);
                if (areaIdx != AREA_BOOKS) draw_offline_badge(LW() - 74, y + 16, store_get_series_offline(json_str(s, "id", "")));
            }
        }
        SDL_RenderSetClipRect(gRen, NULL);
        int travel = catalog_scroll_limit(view);
        if (travel > 0) {
            int thumb = view.height * view.height / (view.height + travel);
            if (thumb < 24) thumb = 24;
            SDL_Rect bar = {LW()-10, top + (view.height-thumb)*catScroll/travel, 5, thumb};
            SDL_SetRenderDrawColor(gRen, 250, 215, 120, 220);
            SDL_RenderFillRect(gRen, &bar);
        }
        shownStart = start + 1;
        shownEnd = end;
    }
    cover_priority_end();
    if (catalogLoadFailed && !g_offline_mode) btn_draw(btn_refresh_catalog());
    if (!catalogFavorites || browse_busy(&catalogJob) || (catalogLoadFailed && catCount)) {
        char line[128];
        if (browse_busy(&catalogJob) && g_cat && catalogRetryPage != catPage)
            snprintf(line, sizeof(line), "%s   |   Carregando pagina %lld...", catTitle, (long long)catalogRetryPage + 1);
        else if (browse_busy(&catalogJob)) snprintf(line, sizeof(line), "%s   |   Atualizando...", catTitle);
        else if (catalogLoadFailed && catCount) snprintf(line, sizeof(line), "Falha ao atualizar. Mantive a lista anterior.");
        else if (catTotal > 1) snprintf(line, sizeof(line), "Area: %s   |   Pagina %lld/%d", current_area_label(), (long long)catPage + 1, catTotal);
        else if (catCount) snprintf(line, sizeof(line), "Area: %s   |   %d-%d de %d", current_area_label(), shownStart, shownEnd, catCount);
        else snprintf(line, sizeof(line), "Area atual: %s", current_area_label());
        int titleX = LW()/2 + 8;
        int focused = catCount && catSel >= shownStart - 1 && catSel < shownEnd &&
                      !browse_busy(&catalogJob) && !catalogLoadFailed && !catViewMode;
        int hintWidth = catalogLoadFailed && catCount && !g_offline_mode ? btn_refresh_catalog().x - 32 :
                        focused ? titleX - 34 : LW() - 36;
        text_draw_fit(gRen, line, 18, LH() - FOOTER_H - 26, hintWidth, COL_HEAD, 0);
        if (focused) catalog_draw_title(json_str(cat_series_at(catSel), "title", ""),
                                        titleX, LH() - FOOTER_H - 26, LW() - titleX - 18, COL_TEXT);
    }
    draw_footer(NULL);
    btn_draw(btn_prev()); btn_draw(btn_area()); btn_draw(btn_search());
    btn_draw(g_search[0] ? btn_clear_search() : btn_view_mode());
    btn_draw(btn_next());
}

static void render_settings(void) {
    draw_background();
    draw_topbar(NULL, btn_library());
    btn_draw(btn_other_apps());
    btn_draw(btn_areas_top());
    SDL_SetRenderDrawColor(gRen, 22, 30, 46, 232);
    SDL_Rect box = { 28, LIST_Y + 12, LW() - 56, 356 };
    SDL_RenderFillRect(gRen, &box);
    SDL_SetRenderDrawColor(gRen, 92, 152, 76, 180);
    SDL_RenderDrawRect(gRen, &box);

    char line[600];
    int boxTextW = box.w - 48;
    text_draw_fit(gRen, "Perfil Meruem", box.x + 24, box.y + 18, boxTextW, COL_HEAD, 1);
    snprintf(line, sizeof(line), "Conta logada: %s", g_username[0] ? g_username : "(nao identificada)");
    text_draw_fit(gRen, line, box.x + 24, box.y + 62, boxTextW, COL_SEL, 0);
    snprintf(line, sizeof(line), "Servidor: %s", g_server[0] ? g_server : DEFAULT_SERVER);
    text_draw_fit(gRen, line, box.x + 24, box.y + 96, boxTextW, COL_SOFT, 0);
    snprintf(line, sizeof(line), "Versao do app: %s", APP_VERSION_STR);
    text_draw_fit(gRen, line, box.x + 24, box.y + 128, boxTextW, COL_DIM, 0);
    text_draw_fit(gRen, "Assinatura e limite diario:", box.x + 24, box.y + 166, boxTextW, COL_HEAD, 0);
    if (profileLoaded) {
        snprintf(line, sizeof(line), "Plano: %s", profileTier[0] ? profileTier : "free");
        text_draw_fit(gRen, line, box.x + 24, box.y + 204, boxTextW, COL_SEL, 0);
        text_draw_fit(gRen, profileAccess, box.x + 24, box.y + 236, boxTextW, COL_SOFT, 0);
        text_draw_fit(gRen, profileChapters, box.x + 24, box.y + 268, boxTextW, COL_DIM, 0);
        text_draw_fit(gRen, profileBooks, box.x + 24, box.y + 300, boxTextW, COL_DIM, 0);
        text_draw_fit(gRen, profileCounts, box.x + 24, box.y + 328, boxTextW, COL_DIM, 0);
    } else if (profileFailed) {
        text_draw_fit(gRen, "Nao foi possivel sincronizar /switch/me agora.", box.x + 24, box.y + 204, boxTextW, COL_DIM, 0);
        text_draw_fit(gRen, "Abra esta tela novamente depois.", box.x + 24, box.y + 238, boxTextW, COL_DIM, 0);
    } else {
        text_draw_fit(gRen, "Sincronizando conta com o Meruem web...", box.x + 24, box.y + 204, boxTextW, COL_DIM, 0);
    }
    SDL_Rect localBox = { 28, box.y + box.h + 12, LW() - 56, g_portrait ? 150 : 116 };
    SDL_SetRenderDrawColor(gRen, 22, 30, 46, 232);
    SDL_RenderFillRect(gRen, &localBox);
    SDL_SetRenderDrawColor(gRen, 96, 154, 232, 180);
    SDL_RenderDrawRect(gRen, &localBox);
    int localTextW = localBox.w - 48;
    text_draw_fit(gRen, "Leitura local", localBox.x + 24, localBox.y + 16, localTextW, COL_HEAD, 1);
    char shortPath[160];
    path_short(g_local_root, shortPath, sizeof(shortPath));
    snprintf(line, sizeof(line), "Mangas locais: %s", shortPath);
    text_draw_fit(gRen, line, localBox.x + 24, localBox.y + 50, localTextW, COL_SEL, 0);
    if (g_portrait) {
        text_draw_fit(gRen, "Livros do dispositivo: sdmc:/Livros", localBox.x + 24, localBox.y + 82, localTextW, COL_SOFT, 0);
        text_draw_fit(gRen, area_user_visible(AREA_LOCAL) ? "Use Area > Local para abrir arquivos do SD." : "Ative Local em Areas para mostrar arquivos do SD.",
                      localBox.x + 24, localBox.y + 114, localTextW, COL_DIM, 0);
    } else {
        text_draw_fit(gRen, area_user_visible(AREA_LOCAL) ? "Livros: sdmc:/Livros  |  Area > Local" : "Local oculto em Areas",
                      localBox.x + 24, localBox.y + 82, localTextW, COL_SOFT, 0);
    }
    btn_draw(btn_switch_account());
    btn_draw(btn_qr_login());
    btn_draw(btn_pick_local());
    btn_draw(btn_default_local());
    draw_footer("- outros apps  A conta  + QR  X local  Y padrao  L/R areas  B voltar");
}

static int area_settings_row_y(int idx) {
    return LIST_Y + 112 + idx * ROW_H;
}

static void render_area_settings(void) {
    draw_background();
    draw_topbar("Areas visiveis", btn_back());

    SDL_Rect info = { 28, LIST_Y + 12, LW() - 56, 82 };
    SDL_SetRenderDrawColor(gRen, 22, 30, 46, 232);
    SDL_RenderFillRect(gRen, &info);
    SDL_SetRenderDrawColor(gRen, 96, 154, 232, 180);
    SDL_RenderDrawRect(gRen, &info);
    text_draw_fit(gRen, "Escolha o que aparece no botao Area e na biblioteca.", info.x + 20, info.y + 14, info.w - 40, COL_HEAD, 0);
    text_draw_fit(gRen, "Nao da para ocultar todas as areas ao mesmo tempo.", info.x + 20, info.y + 46, info.w - 40, COL_DIM, 0);

    for (int i = 0; i < AREA_COUNT; i++) {
        int y = area_settings_row_y(i);
        draw_row_shell(y, i == settingsAreaSel);
        const char *state = g_area_hidden[i] ? "Oculta" : "Visivel";
        SDL_Color stateCol = g_area_hidden[i] ? COL_DIM : COL_HEAD;
        char row[120];
        snprintf(row, sizeof(row), "%s", AREA_LABELS[i]);
        text_draw_fit(gRen, row, 34, y + 14, LW() - 220, i == settingsAreaSel ? COL_SEL : COL_TEXT, 1);
        text_draw_fit(gRen, state, LW() - 164, y + 22, 132, stateCol, 0);
    }
    draw_footer("A/toque: alternar visibilidade    B: voltar    ZL/ZR: girar");
}

// Abas "Capitulos N" / "Volumes M" no topo da lista (so aparecem se ha mistura
// dos dois tipos na serie). Igual ao site. Toque universal — funciona em
// qualquer setup de controle (Joy-Con unico, Pro, pareado).
static int chap_tabs_visible(void) { return chapHasChapters && chapHasVolumes; }
static int chap_tabs_y(void) { return TB + 8; }
static int chap_tabs_h(void) { return 36; }
static int chap_tab_extra_space(void) { return (chap_tabs_visible() ? (chap_tabs_h() + 12) : 0) + (chapCount ? 60 : 0); }
static Btn btn_chapter_shortcut(void) {
    const char *label = chapterAction == READ_RESUME ? "Continuar" :
                        chapterAction == READ_OPEN_NEXT ? "Proximo nao lido" :
                        chapterAction == READ_OPEN_FIRST ? "Comecar" : "Leituras concluidas";
    return (Btn){18, chap_list_y() - 53, 220, 42, label};
}
static Btn btn_chapter_filter(void) { return (Btn){LW()-236, chap_list_y()-53, 218, 42, chapter_filter_label()}; }
static Btn chap_tab_pill(int idx) {
    int totalW = LW() - 48;
    int gap = 10;
    int w = (totalW - gap * 2) / 3;
    Btn b = { 24 + idx * (w + gap), chap_tabs_y(), w, chap_tabs_h(), "" };
    return b;
}
static void draw_chap_tabs(void) {
    if (!chap_tabs_visible()) return;
    char lbl0[40], lbl1[40], lbl2[40];
    snprintf(lbl0, sizeof(lbl0), "Tudo %d", chapVisCount > 0 && chapTab == 0 ? chapVisCount : (chapChapCount + chapVolCount));
    snprintf(lbl1, sizeof(lbl1), "Capitulos %d", chapChapCount);
    snprintf(lbl2, sizeof(lbl2), "Volumes %d", chapVolCount);
    const char *labels[3] = { lbl0, lbl1, lbl2 };
    for (int i = 0; i < 3; i++) {
        Btn p = chap_tab_pill(i);
        int active = (chapTab == i);
        SDL_Rect r = { p.x, p.y, p.w, p.h };
        SDL_SetRenderDrawColor(gRen, active ? 92 : 38, active ? 152 : 58, active ? 76 : 96, 255);
        SDL_RenderFillRect(gRen, &r);
        SDL_SetRenderDrawColor(gRen, active ? 158 : 80, active ? 251 : 110, active ? 114 : 140, 255);
        SDL_RenderDrawRect(gRen, &r);
        int tw = 0, th = 0;
        SDL_Texture *ttex = text_cached(gRen, labels[i], active ? COL_SEL : COL_TEXT, 0, &tw, &th);
        if (ttex) {
            SDL_Rect dst = { p.x + (p.w - tw) / 2, p.y + (p.h - th) / 2, tw, th };
            SDL_RenderCopy(gRen, ttex, NULL, &dst);
        }
    }
}

static void render_chapters(void) {
    draw_background();
    int isBooks = areaIdx == AREA_BOOKS;
    Btn orderBtn = btn_chap_order();
    draw_topbar_reserved(NULL, btn_back(), orderBtn.x);
    btn_draw(btn_favorite_series());
    btn_draw(orderBtn);
    draw_chap_tabs();
    if (chapCount) {
        if (chapterTarget >= 0) btn_draw(btn_chapter_shortcut());
        btn_draw(btn_chapter_filter());
        Btn quick = btn_chapter_shortcut(), filter = btn_chapter_filter();
        char target[280];
        if (chapterScan >= 0) snprintf(target, sizeof(target), "Conferindo o SD...");
        else if (chapterTarget >= 0) {
            ReadingItem item = chapterReading[chapterTarget];
            cJSON *c = chap_at_raw(chapterTarget);
            if (chapterAction == READ_RESUME) snprintf(target, sizeof(target), "R: #%s  p. %d", chap_num(c), item.page);
            else snprintf(target, sizeof(target), "R: #%s  %s", chap_num(c), json_str(c, "title", ""));
        } else snprintf(target, sizeof(target), "Sem leitura pendente");
        int x = chapterTarget >= 0 ? quick.x + quick.w + 12 : 18;
        catalog_draw_title(target, x, filter.y + 9, filter.x - x - 12, COL_HEAD);
    }

    int vis = chap_visible_rows();
    int listY0 = chap_list_y();
    if (chapVisCount == 0) {
        if (browse_busy(&chapterJob)) draw_empty_state("Carregando capitulos", "Voce pode voltar enquanto aguarda.");
        else if (chaptersLoadFailed) {
            draw_empty_state("Nao consegui carregar a obra", "Confira a conexao e tente novamente.");
            btn_draw(btn_refresh_list());
        } else if (chapCount) {
            SDL_Rect panel = {18, listY0 + 8, LW() - 36, 86};
            SDL_SetRenderDrawColor(gRen, 31, 42, 61, 255);
            SDL_RenderFillRect(gRen, &panel);
            text_draw_fit(gRen, chapterScan >= 0 ? "Procurando no SD..." : "Nada neste filtro",
                          36, panel.y + 12, panel.w - 36, COL_SEL, 1);
            text_draw_fit(gRen, "Esquerda ou toque no filtro para trocar.", 36, panel.y + 50, panel.w - 36, COL_SOFT, 0);
        } else draw_empty_state(isBooks ? "Sem livros" : "Sem capitulos",
                                isBooks ? "Esta obra nao retornou PDF/EPUB suportado." : "Esta serie nao retornou capitulos.");
    }
    for (int i = 0; i < vis; i++) {
        int idx = chapScroll + i;
        if (idx >= chapVisCount) break;
        int y = listY0 + i * ROW_H;
        draw_row_shell(y, idx == chapSel);
        cJSON *c = chap_at(idx);
        const char *num = chap_num(c);
        const char *tt = json_str(c, "title", "");
        const char *bid = json_str(c, "id", "");
        ReadingState state = reading_state(chapterReading[chapVisMap[idx]]);
        int pages = json_int(c, "pages", 0);
        char row[320];
        char meta[160];
        if (isBooks) {
            char size[40] = "";
            unsigned long long bytes = json_ull(c, "sizeBytes", 0);
            if (bytes > 0) format_bytes(bytes, size, sizeof(size));
            if (num[0] && strcmp(num, "?") != 0) snprintf(row, sizeof(row), "#%s  %.40s", num, tt[0] ? tt : "Livro");
            else snprintf(row, sizeof(row), "%.48s", tt[0] ? tt : "Livro");
            if (pages > 0 && size[0]) snprintf(meta, sizeof(meta), "%s  %d paginas  %s", json_str(c, "format", "pdf"), pages, size);
            else if (pages > 0) snprintf(meta, sizeof(meta), "%s  %d paginas", json_str(c, "format", "pdf"), pages);
            else if (size[0]) snprintf(meta, sizeof(meta), "%s  %s", json_str(c, "format", "pdf"), size);
            else snprintf(meta, sizeof(meta), "%s", json_str(c, "format", "pdf"));
            if (state != READ_UNREAD) {
                size_t m = strlen(meta);
                snprintf(meta + m, sizeof(meta) - m, "%s", state == READ_FINISHED ? "  concluido" : "  em andamento");
            }
        } else {
            int off = offline_count_pages(bid, pages);
            snprintf(row, sizeof(row), "#%s  %.40s", num, tt[0] ? tt : "Capitulo");
            const char *status = state == READ_FINISHED ? "  concluido" : state == READ_STARTED ? "  em andamento" : "";
            if (off > 0) snprintf(meta, sizeof(meta), "%d paginas  offline %d/%d%s", pages, off, pages, status);
            else         snprintf(meta, sizeof(meta), "%d paginas%s", pages, status);
        }
        text_draw_fit(gRen, row, 24, y + 8, LW() - 56, idx == chapSel ? COL_SEL : COL_TEXT, 0);
        text_draw_fit(gRen, meta, 24, y + 34, LW() - 56, COL_SOFT, 0);
    }
    draw_scrollbar_at(chapScroll, chapVisCount, vis, ROW_H, listY0);
    draw_footer(NULL);
    if (!isBooks && chapCount) {
        btn_draw(btn_download_all());
        text_draw_fit(gRen, "Esq: filtro  R: atalho  B: voltar", btn_download_all().x + btn_download_all().w + 16, LH() - 41,
                      LW() - (btn_download_all().x + btn_download_all().w + 32), COL_DIM, 0);
    } else {
        text_draw_fit(gRen, "A: abrir   R: atalho   Esquerda: filtro   B: voltar", 18, LH() - 41, LW() - 36, COL_DIM, 0);
    }
}

static void render_continue(void) {
    draw_background();
    cover_priority_begin();
    cover_cache_pump();
    Btn downloads = btn_downloads();
    Btn localBtn = btn_local_top();
    int showDownloads = area_user_visible(AREA_DOWNLOADED) || offline_queue_present();
    int showLocal = area_user_visible(AREA_LOCAL);
    int rightX = showLocal ? localBtn.x : (showDownloads ? downloads.x : btn_rotate().x);
    draw_topbar_reserved(g_offline_mode ? "Continuar lendo (offline)" : "Continuar lendo", btn_library(), rightX);
    if (showLocal) btn_draw(localBtn);
    if (showDownloads) btn_draw(downloads);
    int vis = visible_rows();
    if (contN == 0) {
        draw_empty_state("Nada em Continuar lendo",
                         g_offline_mode ? "Abra um item em Baixados ou Local." : "Abra um item na Biblioteca, em Baixados ou em Local.");
    }
    for (int i = 0; i < vis; i++) {
        int idx = contScroll + i;
        if (idx >= contN) break;
        int y = LIST_Y + i * ROW_H;
        draw_row_shell(y, idx == contSel);
        char st[256] = {0}, cl[64] = {0}, sid[96] = {0}, pb[512] = {0}, cv[640] = {0};
        int page = 1, pages = 1;
        store_entry(contIds[idx], sid, sizeof(sid), st, sizeof(st), cl, sizeof(cl), pb, sizeof(pb), cv, sizeof(cv), &page, &pages);
        char row[360];
        char meta[160];
        int pct = pages > 0 ? (page >= pages ? 100 : (int)((int64_t)page * 100 / pages)) : 0;
        int doc = is_doc_base(pb);
        int local = is_local_id(contIds[idx]) || is_local_base(pb) || is_cbz_base(pb) || doc;
        int off = local ? 0 : offline_count_pages(contIds[idx], pages);
        snprintf(row, sizeof(row), "%.34s", st[0] ? st : "(serie)");
        if (doc && is_local_id(contIds[idx])) snprintf(meta, sizeof(meta), "%s  pagina %d/%d  Livro local", cl, page, pages);
        else if (doc) snprintf(meta, sizeof(meta), "%s  pagina %d/%d  Livro salvo", cl, page, pages);
        else if (local) snprintf(meta, sizeof(meta), "%s  pagina %d/%d  Local", cl, page, pages);
        else if (off > 0) snprintf(meta, sizeof(meta), "%s  pagina %d/%d  offline %d/%d", cl, page, pages, off, pages);
        else         snprintf(meta, sizeof(meta), "%s  pagina %d/%d  %d%%", cl, page, pages, pct);
        SDL_Texture *cover = cover_texture_for_key(contIds[idx], cv, 1);
        if (cover) draw_cover_texture(cover, 22, y + 7, 42, 60);
        else       draw_cover_placeholder(22, y + 7, 42, 60, st[0] ? st : "?");
        Btn hide = btn_hide_continue(y);
        int textWidth = hide.x - 90;
        text_draw_fit(gRen, row, 78, y + 9, textWidth, idx == contSel ? COL_SEL : COL_TEXT, 0);
        text_draw_fit(gRen, meta, 78, y + 38, textWidth, COL_SOFT, 0);
        btn_draw(hide);
    }
    draw_scrollbar(contScroll, contN, vis);
    cover_priority_end();
    draw_footer(contN > 0 ? "A: ler    -: remover da lista    B: voltar" : "B: voltar");
}

static void render_offline_manager(void) {
    draw_background();
    Btn del = btn_delete_offline();
    char freeSpace[40], hd[120];
    if (offlineFreeBytes >= 0) {
        format_bytes((unsigned long long)offlineFreeBytes, freeSpace, sizeof(freeSpace));
        snprintf(hd, sizeof(hd), "Baixados | %s livres", freeSpace);
    } else snprintf(hd, sizeof(hd), "Baixados");
    draw_topbar_reserved(hd, btn_back(), del.x);
    btn_draw(del);
    int vis = offline_visible_rows();
    if (offlineN == 0) {
        draw_empty_state("Nada baixado ainda", "Abra um capitulo e use X/Offline para salvar no SD.");
    }
    for (int i = 0; i < vis; i++) {
        int idx = offlineScroll + i;
        if (idx >= offlineN) break;
        int y = LIST_Y + i * ROW_H;
        char st[256] = {0}, cl[64] = {0};
        char row[360];
        char meta[180];
        char size[40];
        int page = 1, pages = offlinePages[idx] > 0 ? offlinePages[idx] : 1;
        store_entry(offlineIds[idx], NULL, 0, st, sizeof(st), cl, sizeof(cl),
                    NULL, 0, NULL, 0, &page, &pages);
        if (offlineBytes[idx] == ULLONG_MAX)
            offlineBytes[idx] = offline_chapter_size(offlineIds[idx], pages);
        format_bytes(offlineBytes[idx], size, sizeof(size));
        draw_row_shell(y, idx == offlineSel);
        snprintf(row, sizeof(row), "%.34s", st[0] ? st : "(serie)");
        snprintf(meta, sizeof(meta), "%s  offline %d/%d  %s", cl, offlineSaved[idx], pages, size);
        text_draw_fit(gRen, row, 24, y + 9, LW() - 56, idx == offlineSel ? COL_SEL : COL_TEXT, 0);
        text_draw_fit(gRen, meta, 24, y + 38, LW() - 56, COL_SOFT, 0);
    }
    draw_scrollbar(offlineScroll, offlineN, vis);
    if (offline_queue_present()) {
        Btn action = btn_download_progress(), clear = btn_clear_download_queue();
        if (downloadJob.thread && offline_job_cancelled(&downloadJob)) action.label = "Pausando...";
        btn_draw(action);
        btn_draw(clear);
        char line[180];
        if (downloadJob.thread)
            snprintf(line,sizeof(line),"%d/%d salvas | %d na fila | R", SDL_AtomicGet(&downloadJob.saved), downloadJob.total, downloadPendingCount);
        else snprintf(line,sizeof(line),"%s | %d na fila", downloadStatus[0] ? downloadStatus : "Fila pendente", downloadPendingCount);
        int x = action.x+action.w+10;
        text_draw_fit(gRen,line,x,action.y+7,clear.x-x-10,COL_HEAD,0);
    } else if (downloadStatus[0]) {
        text_draw_fit(gRen,downloadStatus,18,LH()-FOOTER_H-33,LW()-36,COL_HEAD,0);
    } else draw_area_hint_line();
    draw_footer(NULL);
    btn_draw(btn_delete_all());
    btn_draw(btn_area());
    btn_draw(btn_search());
    text_draw_fit(gRen, "A abrir  X apagar  Y tudo  B voltar",
                  btn_search().x + btn_search().w + 16, LH() - 41,
                  LW() - (btn_search().x + btn_search().w + 32), COL_DIM, 0);
}

static void draw_area_hint_line(void) {
    char line[180];
    snprintf(line, sizeof(line), "Area atual: %s", current_area_label());
    text_draw_fit(gRen, line, 18, LH() - FOOTER_H - 26, LW() - 36, COL_HEAD, 0);
}

static void render_local_browser(void) {
    draw_background();
    char hd[220];
    snprintf(hd, sizeof(hd), "Local: %.38s", path_basename(g_local_cwd));
    draw_topbar(hd, btn_back());
    int vis = visible_rows();
    if (localLoadFailed) {
        draw_empty_state("Pasta local nao encontrada", "Entre em Conta e escolha outra pasta do SD.");
    } else if (localN == 0) {
        draw_empty_state("Nada local por aqui", localStatus[0] ? localStatus : "Use CBZ, PDF/EPUB ou pastas com imagens.");
    }
    for (int i = 0; i < vis; i++) {
        int idx = localScroll + i;
        if (idx >= localN) break;
        int y = LIST_Y + i * ROW_H;
        LocalItem *it = &localItems[idx];
        char row[260], meta[220], size[40];
        draw_row_shell(y, idx == localSel);
        format_bytes(it->size, size, sizeof(size));
        snprintf(row, sizeof(row), "%.46s", it->name);
        if (it->isCbz) snprintf(meta, sizeof(meta), "CBZ  %d paginas  %s  A: ler", it->cbzPages, size);
        else if (it->isDoc) snprintf(meta, sizeof(meta), "%s  %s  A: ler", doc_format_from_path(it->path), size);
        else if (it->imageCount > 0 && it->dirCount > 0) snprintf(meta, sizeof(meta), "%d imagens  %d pastas  %s", it->imageCount, it->dirCount, size);
        else if (it->imageCount > 0) snprintf(meta, sizeof(meta), "%d imagens  %s  A: ler", it->imageCount, size);
        else if ((it->cbzCount > 0 || it->docCount > 0) && it->dirCount > 0) snprintf(meta, sizeof(meta), "%d CBZ  %d livros  %d pastas  %s", it->cbzCount, it->docCount, it->dirCount, size);
        else if (it->cbzCount > 0 || it->docCount > 0) snprintf(meta, sizeof(meta), "%d CBZ  %d livros  %s", it->cbzCount, it->docCount, size);
        else snprintf(meta, sizeof(meta), "%d pastas", it->dirCount);
        text_draw_fit(gRen, row, 24, y + 9, LW() - 56, idx == localSel ? COL_SEL : COL_TEXT, 0);
        text_draw_fit(gRen, meta, 24, y + 38, LW() - 56, COL_SOFT, 0);
    }
    draw_scrollbar(localScroll, localN, vis);
    draw_more_hint(localScroll, localN, vis);
    if (localStatus[0] && localN > 0) text_draw_fit(gRen, localStatus, 18, LH() - FOOTER_H - 50, LW() - 36, COL_DIM, 0);
    draw_area_hint_line();
    draw_footer(NULL);
    btn_draw(btn_area());
    btn_draw(btn_search());
    text_draw_fit(gRen, "A ler/entrar  Y pasta  X local  B voltar", btn_search().x + btn_search().w + 16, LH() - 41,
                  LW() - (btn_search().x + btn_search().w + 32), COL_DIM, 0);
}

static void render_local_picker(void) {
    draw_background();
    char hd[220];
    snprintf(hd, sizeof(hd), "Escolher pasta: %.34s", path_basename(g_picker_cwd));
    draw_topbar(hd, btn_back());
    int vis = visible_rows();
    if (localLoadFailed) {
        draw_empty_state("Nao consegui abrir esta pasta", localStatus[0] ? localStatus : "Use B para voltar.");
    } else if (localN == 0) {
        draw_empty_state("Sem pastas aqui", "Use X ou o botao abaixo para escolher esta pasta.");
    }
    for (int i = 0; i < vis; i++) {
        int idx = localScroll + i;
        if (idx >= localN) break;
        int y = LIST_Y + i * ROW_H;
        LocalItem *it = &localItems[idx];
        char row[260], meta[180], size[40];
        draw_row_shell(y, idx == localSel);
        format_bytes(it->size, size, sizeof(size));
        snprintf(row, sizeof(row), "%.48s", it->name);
        if (it->imageCount > 0 || it->cbzCount > 0 || it->docCount > 0) snprintf(meta, sizeof(meta), "%d imagens  %d CBZ  %d livros  %d pastas  %s", it->imageCount, it->cbzCount, it->docCount, it->dirCount, size);
        else snprintf(meta, sizeof(meta), "%d pastas", it->dirCount);
        text_draw_fit(gRen, row, 24, y + 9, LW() - 56, idx == localSel ? COL_SEL : COL_TEXT, 0);
        text_draw_fit(gRen, meta, 24, y + 38, LW() - 56, COL_SOFT, 0);
    }
    draw_scrollbar(localScroll, localN, vis);
    draw_more_hint(localScroll, localN, vis);
    if (localStatus[0]) text_draw_fit(gRen, localStatus, 18, LH() - FOOTER_H - 50, LW() - 36, COL_DIM, 0);
    draw_footer("A entrar  X usar esta pasta  B voltar pasta");
    btn_draw(btn_use_folder());
    btn_draw(btn_parent_folder());
}

static void render_reader(void) {
    int currentVisible = pageTex && pageTexPage == curPage;
    int failed = !currentVisible && page_cache_current_failed();
    int waiting = !currentVisible && !failed;
    int canRetry = failed && reader_can_retry_page();
    SDL_SetRenderDrawColor(gRen, 0, 0, 0, 255);
    SDL_RenderClear(gRen);
    if (pageTex) {
        SDL_Rect dst;
        reader_page_rect(&dst);
        if (currentVisible) reader_draw_webtoon_neighbors(dst);
        SDL_RenderCopy(gRen, pageTex, NULL, &dst);
        if (!currentVisible) {
            SDL_SetRenderDrawColor(gRen, 0, 0, 0, 150);
            SDL_Rect shade = { 0, 0, LW(), LH() };
            SDL_RenderFillRect(gRen, &shade);
        }
    }
    if (!currentVisible) {
        int dots = (SDL_GetTicks() / 350) % 4;
        char title[96];
        char line[180];
        SDL_Rect r = { LW()/2 - 270, LH()/2 - 82, 540, canRetry ? 188 : 164 };
        if (!pageTex) {
            SDL_SetRenderDrawColor(gRen, 10, 14, 24, 255);
            SDL_Rect bg = { 0, 0, LW(), LH() };
            SDL_RenderFillRect(gRen, &bg);
        }
        SDL_SetRenderDrawColor(gRen, 20, 24, 36, 238);
        SDL_RenderFillRect(gRen, &r);
        SDL_SetRenderDrawColor(gRen, failed ? 238 : 96, failed ? 92 : 154, failed ? 92 : 232, 235);
        SDL_RenderDrawRect(gRen, &r);
        if (failed) {
            if (g_reader_source == READER_SRC_DOC) {
                snprintf(title, sizeof(title), "Nao consegui renderizar esta pagina");
                snprintf(line, sizeof(line), "O arquivo pode estar corrompido ou pesado demais para esta pagina.");
            } else if (g_reader_source == READER_SRC_LOCAL || g_reader_source == READER_SRC_CBZ) {
                snprintf(title, sizeof(title), "Arquivo local invalido");
                snprintf(line, sizeof(line), "Imagem corrompida, grande demais ou removida do SD.");
            } else if (canRetry) {
                PageError error = page_cache_current()->failed;
                snprintf(title, sizeof(title), "%s", page_error_title(error));
                snprintf(line, sizeof(line), "%s", page_error_hint(error));
            } else {
                if (page_cache_current()->failed == PAGE_ERROR_SAVED_IMAGE) {
                    snprintf(title, sizeof(title), "Imagem salva invalida");
                    snprintf(line, sizeof(line), "Baixe novamente quando tiver internet.");
                } else {
                    snprintf(title, sizeof(title), "Pagina nao salva offline");
                    snprintf(line, sizeof(line), "Baixe este capitulo antes de sair da internet.");
                }
            }
        } else {
            snprintf(title, sizeof(title), "Carregando pagina %d/%d%.*s", curPage, pageCount, dots, "...");
            if (g_reader_source == READER_SRC_DOC) {
                snprintf(line, sizeof(line), "Preparando a pagina do livro.");
            } else {
                snprintf(line, sizeof(line), "%s", page_cache_current_loading() ? "Preparando a imagem em segundo plano." : "Aguardando vaga no cache de paginas.");
            }
        }
        text_draw_fit(gRen, title, r.x + 28, r.y + 30, r.w - 56, COL_HEAD, 1);
        text_draw_fit(gRen, line, r.x + 28, r.y + 82, r.w - 56, COL_SOFT, 0);
        if (canRetry) btn_draw(btn_page_retry());
        if (waiting && pageTex && pageTexPage > 0) {
            char hint[120];
            snprintf(hint, sizeof(hint), "Mantive a pagina %d na tela enquanto isso.", pageTexPage);
            text_draw_fit(gRen, hint, r.x + 28, r.y + 118, r.w - 56, COL_DIM, 0);
        }
    }
    int overlay = SDL_GetTicks() < reader_overlay_until;
    if (overlay) {
        SDL_SetRenderDrawColor(gRen, 0, 0, 0, 175);
        SDL_Rect bar = { 0, 0, LW(), TB };
        SDL_RenderFillRect(gRen, &bar);
        btn_draw(btn_back());
        btn_draw(btn_reader_nav());
        if (g_reader_source == READER_SRC_REMOTE) btn_draw(btn_offline());
        if (g_reader_source == READER_SRC_DOC) { btn_draw(btn_doc_night()); btn_draw(btn_doc_text()); }
        else btn_draw(btn_fit());   // imagens: botao de ajuste (Auto/Conter/Largura)
        btn_draw(btn_rotate());
        char pc[160];
        int rightX = g_reader_source == READER_SRC_REMOTE ? btn_offline().x :
                     (g_reader_source == READER_SRC_DOC ? btn_doc_night().x : btn_fit().x);
        int textX = btn_reader_nav().x + btn_reader_nav().w + 10;
        int maxPcW = rightX - textX - 8;
        snprintf(pc, sizeof(pc), "%s  %d/%d", curChapLabel, curPage, pageCount);
        if (maxPcW > 0) text_draw_fit(gRen, pc, textX, 12, maxPcW, COL_SEL, 0);
        (void)maxPcW;
        // Dica contextual: R/L rolam (modo Largura/zoom/webtoon) ou viram pagina.
        int ptw = 0, pth = 0;
        if (pageTex) SDL_QueryTexture(pageTex, NULL, NULL, &ptw, &pth);
        const char *rl = (reader_effective_fill_width(ptw, pth) ||
                          rd_zoom > reader_default_zoom() + 0.01f) ? "rolar" : "pagina";
        if (g_reader_source == READER_SRC_REMOTE) {
            int off = offline_count_pages(curBookId, pageCount);
            char st[120];
            snprintf(st, sizeof(st), "X: offline %d/%d   Y: ajuste   R/L: %s", off, pageCount, rl);
            text_draw_fit(gRen, st, 18, LH() - 48, LW() - 36, off == pageCount ? COL_HEAD : COL_DIM, 0);
        } else if (g_reader_source == READER_SRC_DOC) {
            // Em livros, nao desenhamos legenda inferior para nao cobrir texto.
        } else {
            char st[120];
            snprintf(st, sizeof(st), "Local (SD)   Y: ajuste   R/L: %s", rl);
            text_draw_fit(gRen, st, 18, LH() - 48, LW() - 36, COL_DIM, 0);
        }
    }
    if (next_prompt_started && !next_prompt_cancelled && reader_has_next_chapter()) {
        Uint32 elapsed = SDL_GetTicks() - next_prompt_started;
        int left = (int)((NEXT_CHAPTER_MS - (elapsed < NEXT_CHAPTER_MS ? elapsed : NEXT_CHAPTER_MS) + 999) / 1000);
        SDL_SetRenderDrawColor(gRen, 0, 0, 0, 205);
        SDL_Rect box = { LW()/2 - 280, LH()/2 - 72, 560, 172 };
        SDL_RenderFillRect(gRen, &box);
        SDL_SetRenderDrawColor(gRen, 250, 215, 120, 230);
        SDL_RenderDrawRect(gRen, &box);
        char msg[160];
        snprintf(msg, sizeof(msg), "Proximo capitulo em %ds", left);
        text_draw_fit(gRen, msg, box.x + 32, box.y + 24, box.w - 64, COL_HEAD, 1);
        cJSON *next = chap_at_real(curChapIndex + 1);
        snprintf(msg, sizeof(msg), "Capitulo #%s", chap_num(next));
        text_draw_fit(gRen, msg, box.x + 32, box.y + 62, box.w - 64, COL_SEL, 0);
        btn_draw(btn_next_open());
        btn_draw(btn_next_cancel());
    }
    if (pageCount > 1) {
        int barW = LW() - 36;
        int filled = (barW * curPage) / pageCount;
        SDL_SetRenderDrawColor(gRen, 26, 30, 44, 210);
        SDL_Rect bg = { 18, LH() - 14, barW, 6 };
        SDL_RenderFillRect(gRen, &bg);
        SDL_SetRenderDrawColor(gRen, 250, 215, 120, 240);
        SDL_Rect fg = { 18, LH() - 14, filled, 6 };
        SDL_RenderFillRect(gRen, &fg);
    }
}

static int local_can_go_parent(const char *cwd, const char *root) {
    if (!cwd || !root) return 0;
    if (!strcmp(cwd, "sdmc:/")) return 0;
    if (!strcmp(cwd, LOCAL_BOOKS_DEFAULT) && strcmp(root, LOCAL_BOOKS_DEFAULT) != 0) return 1;
    size_t booksLen = strlen(LOCAL_BOOKS_DEFAULT);
    if (strncmp(cwd, LOCAL_BOOKS_DEFAULT, booksLen) == 0 &&
        (cwd[booksLen] == '/' || cwd[booksLen] == '\0')) {
        return strcmp(cwd, LOCAL_BOOKS_DEFAULT) != 0;
    }
    return strcmp(cwd, root) != 0;
}

static void local_go_parent(void) {
    char parent[LOCAL_PATH_MAX];
    if (!local_can_go_parent(g_local_cwd, g_local_root)) return;
    if (!strcmp(g_local_cwd, LOCAL_BOOKS_DEFAULT) && strcmp(g_local_root, LOCAL_BOOKS_DEFAULT) != 0) {
        load_local_browser(local_start_path());
        return;
    }
    path_parent(g_local_cwd, parent, sizeof(parent));
    load_local_browser(parent);
}

static void local_open_selected(int enterOnly) {
    if (localN <= 0 || localSel < 0 || localSel >= localN) return;
    LocalItem *it = &localItems[localSel];
    if (it->isCbz) {
        char parent[LOCAL_PATH_MAX];
        path_parent(it->path, parent, sizeof(parent));
        enter_local_reader_from_cbz(it->path, path_basename(parent)[0] ? path_basename(parent) : "Local", it->name, SC_LOCAL);
        return;
    }
    if (it->isDoc) {
        char parent[LOCAL_PATH_MAX];
        path_parent(it->path, parent, sizeof(parent));
        enter_local_reader_from_doc(it->path, path_basename(parent)[0] ? path_basename(parent) : "Local", it->name, SC_LOCAL);
        return;
    }
    if (!enterOnly && it->imageCount > 0) {
        char parent[LOCAL_PATH_MAX];
        const char *seriesTitle;
        const char *chapLabel = it->isReadCurrent ? path_basename(g_local_cwd) : it->name;
        path_parent(it->path, parent, sizeof(parent));
        seriesTitle = strcmp(parent, g_local_root) == 0 ? path_basename(it->path) : path_basename(parent);
        enter_local_reader_from_folder(it->path, seriesTitle[0] ? seriesTitle : "Local", chapLabel, SC_LOCAL);
        return;
    }
    if (!it->isReadCurrent) load_local_browser(it->path);
}

static void picker_go_parent(void) {
    char parent[LOCAL_PATH_MAX];
    if (!strcmp(g_picker_cwd, "sdmc:/")) {
        load_profile();
        screen = SC_SETTINGS;
        return;
    }
    path_parent(g_picker_cwd, parent, sizeof(parent));
    load_local_picker(parent);
}

static void picker_use_current(void) {
    if (!path_is_dir(g_picker_cwd)) {
        message_screen("Pasta invalida.", "Escolha outra pasta no SD.");
        return;
    }
    local_root_save(g_picker_cwd);
    success_screen("Pasta local definida.", "Abra a area Local para ler.");
    load_local_browser(local_start_path());
    areaIdx = AREA_LOCAL;
    save_current_area();
    screen = SC_LOCAL;
}

static void picker_enter_selected(void) {
    if (localN <= 0 || localSel < 0 || localSel >= localN) return;
    load_local_picker(localItems[localSel].path);
}

// ---------------- toque: dispatch de tap ----------------
static int *running_ptr = NULL;
static void handle_tap(int lx, int ly) {
    // botoes comuns no topo
    if (screen != SC_READER && btn_hit(btn_rotate(), lx, ly)) { toggle_orientation(); return; }

    if (is_catalog_screen()) {
        if (btn_hit(btn_exit(), lx, ly)) { if (running_ptr) *running_ptr = 0; return; }
        if (btn_hit(btn_continue(), lx, ly)) { load_continue(); screen = SC_CONTINUE; return; }
        if (catalogFavorites && btn_hit(btn_catalog_home(), lx, ly)) { return_to_library(); return; }
        if (!catalogFavorites && btn_hit(btn_favorites(), lx, ly)) { g_search[0] = '\0'; catPage = 0; catSel = 0; load_favorites(); screen = SC_FAVORITES; return; }
        if (btn_hit(btn_settings(), lx, ly)) { load_profile(); screen = SC_SETTINGS; return; }
        if (catalogLoadFailed && !g_offline_mode && btn_hit(btn_refresh_catalog(), lx, ly)) { retry_catalog(); return; }
        if (btn_hit(btn_prev(), lx, ly)) { catalog_step_page(-1); return; }
        if (btn_hit(btn_next(), lx, ly)) { catalog_step_page(1); return; }
        if (btn_hit(btn_area(), lx, ly)) { g_search[0] = '\0'; switch_area_next(); return; }
        if (g_search[0] && btn_hit(btn_clear_search(), lx, ly)) { clear_catalog_search(); return; }
        if (!g_search[0] && btn_hit(btn_view_mode(), lx, ly)) { toggle_catalog_view(); return; }
        if (btn_hit(btn_search(), lx, ly)) {
            char term[96] = {0};
            int rs = prompt_text(catalog_search_guide(), term, sizeof(term), 0);
            if (rs != -1) {
                snprintf(g_search, sizeof(g_search), "%s", rs == 0 ? term : "");
                catPage = 0;
                catSel = 0;
                catScroll = 0;
                if (!g_search[0]) catalogRandomizeNext = 1;
                screen = SC_SERIES;
                load_catalog();
            }
            return;
        }
        CatalogView view = catalog_view();
        int col = 0;
        if (!catViewMode) {
            int gap = grid_gap(), pitch = grid_card_w() + gap;
            if (lx < gap || (lx - gap) % pitch >= grid_card_w()) return;
            col = (lx - gap) / pitch;
        }
        int idx = catalog_view_hit(view, catScroll, col, ly - catalog_view_top(),
                                   catViewMode ? ROW_H : grid_cover_h() + 32);
        if (idx >= 0) { catSel = idx; enter_series(idx); }
    } else if (screen == SC_SETTINGS) {
        if (btn_hit(btn_other_apps(), lx, ly)) { other_apps_screen(); return; }
        if (btn_hit(btn_library(), lx, ly)) { if (catalogFavorites && area_user_visible(areaIdx)) screen = SC_FAVORITES; else switch_area_to(areaIdx); return; }
        if (btn_hit(btn_areas_top(), lx, ly)) { settingsAreaSel = areaIdx >= 0 && areaIdx < AREA_COUNT ? areaIdx : 0; screen = SC_AREA_SETTINGS; return; }
        if (btn_hit(btn_qr_login(), lx, ly)) {
            catalog_cache_clear_all();
            store_clear_token();
            if (g_token) { free(g_token); g_token = NULL; }
            if (qr_login_screen()) { catPage = 0; catSel = 0; switch_area_to(first_visible_area(areaIdx)); }
            return;
        }
        if (btn_hit(btn_pick_local(), lx, ly)) {
            snprintf(g_picker_cwd, sizeof(g_picker_cwd), "%s", g_local_root[0] ? g_local_root : "sdmc:/");
            if (!path_is_dir(g_picker_cwd)) snprintf(g_picker_cwd, sizeof(g_picker_cwd), "sdmc:/");
            load_local_picker(g_picker_cwd);
            screen = SC_LOCAL_PICKER;
            return;
        }
        if (btn_hit(btn_default_local(), lx, ly)) {
            mkdir(LOCAL_ROOT_DEFAULT, 0777);
            mkdir(LOCAL_BOOKS_DEFAULT, 0777);
            local_root_save(LOCAL_ROOT_DEFAULT);
            success_screen("Pastas padrao definidas.", "Mangas: sdmc:/Mangas  Livros: sdmc:/Livros");
            return;
        }
        if (btn_hit(btn_switch_account(), lx, ly)) {
            catalog_cache_clear_all();
            store_clear_token();
            store_clear_user();
            if (g_token) { free(g_token); g_token = NULL; }
            g_username[0] = '\0';
            if (authenticate()) { catPage = 0; catSel = 0; switch_area_to(first_visible_area(areaIdx)); }
            return;
        }
    } else if (screen == SC_AREA_SETTINGS) {
        if (btn_hit(btn_back(), lx, ly)) { screen = SC_SETTINGS; return; }
        for (int i = 0; i < AREA_COUNT; i++) {
            int y = area_settings_row_y(i);
            if (ly >= y && ly < y + ROW_H) {
                settingsAreaSel = i;
                toggle_area_hidden(i);
                return;
            }
        }
    } else if (screen == SC_CHAPTERS) {
        if (btn_hit(btn_back(), lx, ly)) { leave_chapters(); return; }
        if (chapCount && btn_hit(btn_chapter_filter(), lx, ly)) { chapter_filter_next(); return; }
        if (chapterTarget >= 0 && btn_hit(btn_chapter_shortcut(), lx, ly)) { open_chapter_shortcut(); return; }
        if (chaptersLoadFailed && btn_hit(btn_refresh_list(), lx, ly)) { queue_chapters(); return; }
        if (btn_hit(btn_favorite_series(), lx, ly)) { toggle_current_favorite(); return; }
        if (areaIdx != AREA_BOOKS && chapCount && btn_hit(btn_download_all(), lx, ly)) { offline_download_all_chapters(); return; }
        if (btn_hit(btn_chap_order(), lx, ly)) { chapReversed = !chapReversed; chap_rebuild_visible(); return; }
        if (chap_tabs_visible()) {
            for (int i = 0; i < 3; i++) {
                if (btn_hit(chap_tab_pill(i), lx, ly)) {
                    if (chapTab != i) { chapTab = i; chap_rebuild_visible(); }
                    return;
                }
            }
        }
        if (ly >= chap_list_y() && ly < chap_list_y() + chap_visible_rows() * ROW_H) {
            int idx = chapScroll + (ly - chap_list_y()) / ROW_H;
            if (idx >= 0 && idx < chapVisCount) { chapSel = idx; chapter_selection_changed(); enter_reader(idx); }
        }
    } else if (screen == SC_CONTINUE) {
        if (btn_hit(btn_library(), lx, ly)) { switch_area_to(areaIdx); return; }
        if ((area_user_visible(AREA_DOWNLOADED) || offline_queue_present()) && btn_hit(btn_downloads(), lx, ly)) {
            areaIdx = AREA_DOWNLOADED; save_current_area(); g_offline_back = SC_CONTINUE; load_offline_manager(); screen = SC_OFFLINE;
            return;
        }
        if (area_user_visible(AREA_LOCAL) && btn_hit(btn_local_top(), lx, ly)) { areaIdx = AREA_LOCAL; save_current_area(); g_local_back = SC_CONTINUE; load_local_browser(local_start_path()); screen = SC_LOCAL; return; }
        if (ly >= LIST_Y && ly < LIST_Y + visible_rows() * ROW_H) {
            int row = (ly - LIST_Y) / ROW_H;
            int idx = contScroll + row;
            if (idx >= 0 && idx < contN) {
                if (btn_hit(btn_hide_continue(LIST_Y + row * ROW_H), lx, ly)) continue_hide_selected(idx);
                else { contSel = idx; enter_reader_from_record(contIds[idx]); }
            }
        }
    } else if (screen == SC_OFFLINE) {
        if (btn_hit(btn_back(), lx, ly)) { leave_sd_area(g_offline_back); return; }
        if (offline_queue_present() && btn_hit(btn_download_progress(),lx,ly)) { download_control(); return; }
        if (offline_queue_present() && btn_hit(btn_clear_download_queue(),lx,ly)) { confirm_clear_download_queue(); return; }
        if (btn_hit(btn_area(), lx, ly)) { g_search[0] = '\0'; switch_area_next(); return; }
        if (btn_hit(btn_search(), lx, ly)) {
            char term[96] = {0};
            int rs = prompt_text("Buscar nos baixados (vazio = limpar)", term, sizeof(term), 0);
            if (rs != -1) { snprintf(g_search, sizeof(g_search), "%s", rs == 0 ? term : ""); load_offline_manager(); }
            return;
        }
        if (btn_hit(btn_delete_all(), lx, ly)) { offline_delete_all(); return; }
        if (btn_hit(btn_delete_offline(), lx, ly)) { offline_delete_selected(); return; }
        int rows = offline_visible_rows();
        if (ly >= LIST_Y && ly < LIST_Y + rows * ROW_H) {
            int idx = offlineScroll + (ly - LIST_Y) / ROW_H;
            if (idx >= 0 && idx < offlineN) { offlineSel = idx; enter_reader_from_record_source(offlineIds[idx], READER_SRC_OFFLINE, SC_OFFLINE); }
        }
    } else if (screen == SC_LOCAL) {
        if (btn_hit(btn_back(), lx, ly)) { if (local_can_go_parent(g_local_cwd, g_local_root)) local_go_parent(); else leave_sd_area(g_local_back); return; }
        if (btn_hit(btn_area(), lx, ly)) { g_search[0] = '\0'; switch_area_next(); return; }
        if (btn_hit(btn_search(), lx, ly)) {
            char term[96] = {0};
            int rs = prompt_text("Buscar nesta pasta local (vazio = limpar)", term, sizeof(term), 0);
            if (rs != -1) { snprintf(g_search, sizeof(g_search), "%s", rs == 0 ? term : ""); load_local_browser(g_local_cwd); }
            return;
        }
        if (ly >= LIST_Y && ly < LIST_Y + visible_rows() * ROW_H) {
            int idx = localScroll + (ly - LIST_Y) / ROW_H;
            if (idx >= 0 && idx < localN) { localSel = idx; local_open_selected(0); }
        }
    } else if (screen == SC_LOCAL_PICKER) {
        if (btn_hit(btn_back(), lx, ly) || btn_hit(btn_parent_folder(), lx, ly)) { picker_go_parent(); return; }
        if (btn_hit(btn_use_folder(), lx, ly)) { picker_use_current(); return; }
        if (ly >= LIST_Y && ly < LIST_Y + visible_rows() * ROW_H) {
            int idx = localScroll + (ly - LIST_Y) / ROW_H;
            if (idx >= 0 && idx < localN) { localSel = idx; picker_enter_selected(); }
        }
    } else { // SC_READER
        if (btn_hit(btn_page_retry(), lx, ly) && reader_retry_page()) return;
        if (next_prompt_started && !next_prompt_cancelled && reader_has_next_chapter()) {
            if (btn_hit(btn_next_open(), lx, ly)) { reader_open_next_chapter_now(); return; }
            if (btn_hit(btn_next_cancel(), lx, ly)) { next_prompt_cancelled = 1; next_prompt_started = 0; reader_show_overlay(); return; }
        }
        int overlay = SDL_GetTicks() < reader_overlay_until;
        if (overlay && ly < TB) {
            if (btn_hit(btn_back(), lx, ly)) { reader_leave(); screen = g_reader_back; return; }
            if (btn_hit(btn_reader_nav(), lx, ly)) { reader_navigation(); return; }
            if (g_reader_source == READER_SRC_REMOTE && btn_hit(btn_offline(), lx, ly)) { offline_download_current_chapter(); return; }
            if (g_reader_source == READER_SRC_DOC && btn_hit(btn_doc_night(), lx, ly)) { doc_toggle_night_mode(); return; }
            if (g_reader_source == READER_SRC_DOC && btn_hit(btn_doc_text(), lx, ly)) { doc_cycle_text_size(); return; }
            if (g_reader_source != READER_SRC_DOC && btn_hit(btn_fit(), lx, ly)) { reader_cycle_fit(); return; }
            if (btn_hit(btn_rotate(), lx, ly)) { toggle_orientation(); reader_clamp_pan(); reader_show_overlay(); return; }
            return;
        }
        if (rd_zoom <= reader_default_zoom() + 0.01f || (g_reader_source == READER_SRC_DOC && g_doc_reflowable)) {
            if (lx < LW() * 34 / 100) { reader_scroll_or_turn(-1); return; }
            if (lx > LW() * 66 / 100) { reader_scroll_or_turn(1); return; }
        }
        reader_show_overlay();
    }
}

static int reader_touch_count(void) {
    int n = 0;
    for (int i = 0; i < 2; i++) if (readerTouches[i].active) n++;
    return n;
}

static int reader_touch_find(SDL_FingerID id) {
    for (int i = 0; i < 2; i++) if (readerTouches[i].active && readerTouches[i].id == id) return i;
    return -1;
}

static int reader_touch_free_slot(void) {
    for (int i = 0; i < 2; i++) if (!readerTouches[i].active) return i;
    return -1;
}

static float reader_touch_dist(void) {
    float dx = (float)(readerTouches[0].x - readerTouches[1].x);
    float dy = (float)(readerTouches[0].y - readerTouches[1].y);
    return SDL_sqrtf(dx * dx + dy * dy);
}

static void reader_touch_begin(SDL_FingerID id, float nx, float ny) {
    int lx, ly;
    screen_to_logical(nx, ny, &lx, &ly);
    int slot = reader_touch_free_slot();
    if (slot < 0) {
        reader_reset_touch();
        slot = 0;
    }
    readerTouches[slot].active = 1;
    readerTouches[slot].id = id;
    readerTouches[slot].x = readerTouches[slot].startX = lx;
    readerTouches[slot].y = readerTouches[slot].startY = ly;
    readerSwipeMoved = 0;
    if (reader_touch_count() == 2) {
        readerPinching = 1;
        readerPinchLive = 0;
        readerPinchBaseDist = reader_touch_dist();
        readerPinchBaseZoom = rd_zoom;
    }
}

static void reader_touch_move(SDL_FingerID id, float nx, float ny) {
    int slot = reader_touch_find(id);
    if (slot < 0) return;
    int lx, ly;
    screen_to_logical(nx, ny, &lx, &ly);
    int dx = lx - readerTouches[slot].x;
    int dy = ly - readerTouches[slot].y;
    readerTouches[slot].x = lx;
    readerTouches[slot].y = ly;
    int totalMove = abs(lx - readerTouches[slot].startX) + abs(ly - readerTouches[slot].startY);
    if (totalMove > readerSwipeMoved) readerSwipeMoved = totalMove;

    if (reader_touch_count() == 2 && readerPinching && !(g_reader_source == READER_SRC_DOC && g_doc_reflowable)) {
        float dist = reader_touch_dist();
        if (readerPinchBaseDist < 8.0f) readerPinchBaseDist = dist;
        float ratio = readerPinchBaseDist > 0.0f ? dist / readerPinchBaseDist : 1.0f;
        if (readerPinchLive || ratio < 1.0f - READER_PINCH_DEADZONE || ratio > 1.0f + READER_PINCH_DEADZONE) {
            readerPinchLive = 1;
            rd_zoom = readerPinchBaseZoom * ratio;
            if (rd_zoom < READER_ZOOM_MIN) rd_zoom = READER_ZOOM_MIN;
            if (rd_zoom > READER_ZOOM_MAX) rd_zoom = READER_ZOOM_MAX;
            reader_clamp_pan();
            reader_show_overlay();
        }
        return;
    }

    if (reader_touch_count() == 1) {
        int ptw = 0, pth = 0;
        if (pageTex) SDL_QueryTexture(pageTex, NULL, NULL, &ptw, &pth);
        if (abs(ly-readerTouches[slot].startY) > TAP_THRESH &&
            abs(ly-readerTouches[slot].startY) >= abs(lx-readerTouches[slot].startX) &&
            reader_webtoon_scroll((float)dy)) return;
        // Arrasta com 1 dedo quando ha zoom, quando a pagina e alta (rola a tira)
        // ou no modo paisagem "preencher largura" (rola a pagina na vertical).
        if (rd_zoom > reader_default_zoom() + 0.01f || reader_effective_fill_width(ptw, pth) ||
            (g_reader_source == READER_SRC_DOC && !g_doc_page_fill_view)) {
            rd_pan_x += dx;
            rd_pan_y += dy;
            reader_clamp_pan();
        }
    }
}

// Toque duplo: alterna entre 1x e ~2.2x, centralizando no ponto tocado.
static void reader_double_tap_zoom(int lx, int ly) {
    if (g_reader_source == READER_SRC_DOC && g_doc_reflowable) {  // EPUB nao tem zoom; PDF sim
        reader_show_overlay();
        return;
    }
    float baseZoom = reader_default_zoom();
    if (rd_zoom > baseZoom + 0.01f) {
        rd_zoom = baseZoom;
        rd_pan_x = 0.0f;
        // Tira alta continua rolavel: mantem a posicao vertical (so reclampa depois).
        int tw = 0, th = 0;
        if (pageTex) SDL_QueryTexture(pageTex, NULL, NULL, &tw, &th);
        if (!reader_page_is_tall(tw, th)) rd_pan_y = 0.0f;
    } else {
        float target = baseZoom * 1.72f;
        if (target < 2.2f) target = 2.2f;
        if (target > READER_ZOOM_MAX) target = READER_ZOOM_MAX;
        // Zoom mantendo o ponto tocado fixo, considerando o scroll atual (tira alta).
        // k = escala nova / escala atual; reduz a (lx-centro)*(1-target) quando pan=0.
        float k = rd_zoom > 0.0f ? target / rd_zoom : target;
        SDL_Rect view;
        reader_view_rect(&view);
        rd_pan_x = (lx - (view.x + view.w / 2.0f)) * (1.0f - k) + k * rd_pan_x;
        rd_pan_y = (ly - (view.y + view.h / 2.0f)) * (1.0f - k) + k * rd_pan_y;
        rd_zoom = target;
    }
    reader_clamp_pan();
    reader_show_overlay();
}

static void reader_touch_end(SDL_FingerID id, float nx, float ny) {
    int slot = reader_touch_find(id);
    if (slot < 0) return;
    int lx, ly;
    screen_to_logical(nx, ny, &lx, &ly);
    int dx = lx - readerTouches[slot].startX;
    int dy = ly - readerTouches[slot].startY;
    int wasPinching = readerPinching || readerPinchLive || reader_touch_count() > 1;
    readerTouches[slot].active = 0;

    if (reader_touch_count() == 0) {
        if (!wasPinching) {
            int adx = abs(dx), ady = abs(dy);
            if ((rd_zoom <= reader_default_zoom() + 0.01f || (g_reader_source == READER_SRC_DOC && g_doc_reflowable)) && adx > 70 && adx > ady + 30) {
                reader_scroll_or_turn(dx < 0 ? 1 : -1);
            } else if (readerSwipeMoved <= TAP_THRESH && adx + ady <= TAP_THRESH) {
                Uint32 now = SDL_GetTicks();
                int zoomed = rd_zoom > reader_default_zoom() + 0.01f;
                int centerZone = (lx > LW() * 34 / 100 && lx < LW() * 66 / 100);
                int isDouble = (now - rd_lastTapTime < 320) &&
                               (abs(lx - rd_lastTapX) < 80) && (abs(ly - rd_lastTapY) < 80);
                if (!(g_reader_source == READER_SRC_DOC && g_doc_reflowable) && isDouble && (zoomed || centerZone)) {
                    rd_lastTapTime = 0;
                    reader_double_tap_zoom(lx, ly);
                } else {
                    rd_lastTapTime = now; rd_lastTapX = lx; rd_lastTapY = ly;
                    handle_tap(lx, ly);
                }
            }
        }
        reader_reset_touch();
    } else {
        for (int i = 0; i < 2; i++) {
            if (readerTouches[i].active) {
                readerTouches[i].startX = readerTouches[i].x;
                readerTouches[i].startY = readerTouches[i].y;
            }
        }
        readerPinching = 0;
        readerPinchLive = 0;
        readerSwipeMoved = 0;
    }
}

// arrasto vertical nas listas -> rola
static void scroll_current_view(int delta) {
    if (delta == 0) return;
    int *scroll = NULL, count = 0, vis = visible_rows();
    if (screen == SC_CONTINUE) { scroll = &contScroll; count = contN; }
    else if (screen == SC_OFFLINE) { scroll = &offlineScroll; count = offlineN; vis = offline_visible_rows(); }
    else if (screen == SC_LOCAL || screen == SC_LOCAL_PICKER) { scroll = &localScroll; count = localN; }
    else if (screen == SC_CHAPTERS) { scroll = &chapScroll; count = chapVisCount; vis = chap_visible_rows(); }
    else return;
    int maxs = count - vis;
    if (maxs < 0) maxs = 0;
    *scroll += delta;
    if (*scroll < 0) *scroll = 0;
    if (*scroll > maxs) *scroll = maxs;
}

static void handle_swipe_release(int dx, int dy) {
    int adx = abs(dx), ady = abs(dy);
    if (ady < 34 || ady < adx) return;
    int steps = 1;
    if (ady > 210) steps = 3;
    else if (ady > 110) steps = 2;
    scroll_current_view(dy < 0 ? steps : -steps);
}

static void handle_drag(int curLY) {
    if (screen == SC_READER) {
        return;
    }
    if (is_catalog_screen()) {
        if (catalogGesturePending) {
            catScroll = catalog_scroll_clamp(catalog_view(), catalogDragOrigin + downLY - curLY);
            catalog_focus_visible();
        }
        return;
    }
    int *scroll = NULL, count = 0;
    if (screen == SC_CONTINUE)  { scroll = &contScroll; count = contN; }
    else if (screen == SC_OFFLINE)  { scroll = &offlineScroll; count = offlineN; }
    else if (screen == SC_LOCAL || screen == SC_LOCAL_PICKER)  { scroll = &localScroll; count = localN; }
    else if (screen == SC_CHAPTERS)  { scroll = &chapScroll; count = chapVisCount; }
    else return;
    dragAccum += (float)(curLY - lastLY);
    while (dragAccum >= ROW_H)  { (*scroll)--; dragAccum -= ROW_H; }
    while (dragAccum <= -ROW_H) { (*scroll)++; dragAccum += ROW_H; }
    int vis = screen == SC_CHAPTERS ? chap_visible_rows() : screen == SC_OFFLINE ? offline_visible_rows() : visible_rows();
    int maxs = count - vis; if (maxs < 0) maxs = 0;
    if (*scroll < 0) *scroll = 0;
    if (*scroll > maxs) *scroll = maxs;
}

// Ha alguma capa carregando em segundo plano?
static int covers_busy(void) {
    for (int i = 0; i < COVER_CACHE_MAX; i++)
        if (g_cover_cache[i].thread) return 1;
    return 0;
}

// Precisa redesenhar (algo se mexendo)? Senao, o loop dorme mais e poupa bateria.
static int app_is_animating(void) {
    Uint32 now = SDL_GetTicks();
    if (now - g_last_activity < 900) return 1;     // acabou de interagir: mantem fluido
    if ((is_catalog_screen() || screen == SC_CONTINUE) && covers_busy()) return 1; // capas chegando em telas com capas
    if (screen == SC_READER) {
        if (readerTouches[0].active || readerTouches[1].active) return 1;
        if (!(pageTex && pageTexPage == curPage) && !page_cache_current_failed()) return 1;
        if (now < reader_overlay_until) return 1;                    // overlay some sozinho
        if (next_prompt_started && !next_prompt_cancelled) return 1; // contagem do proximo cap
    }
    return 0;
}

int main(int argc, char **argv) {
    update_resolve_target_path((argc > 0 && argv) ? argv[0] : NULL, g_self_path, sizeof(g_self_path));

    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER);
    srand((unsigned)time(NULL) ^ (unsigned)SDL_GetTicks());
    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG | IMG_INIT_WEBP);
    pageDecodeLock = SDL_CreateMutex();
    // Filtro linear: ao reduzir paginas grandes de manga, suaviza em vez de
    // serrar (nearest). Melhora muito a leitura do texto. Setar ANTES das texturas.
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_Window *win = SDL_CreateWindow("Meruem", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, WIN_W, WIN_H, SDL_WINDOW_SHOWN);
    gRen = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_SetRenderDrawBlendMode(gRen, SDL_BLENDMODE_BLEND);
    SDL_InitSubSystem(SDL_INIT_JOYSTICK);
    SDL_JoystickEventState(SDL_ENABLE);
    g_joy = SDL_JoystickOpen(0);
    if (g_joy) g_joy_axes = SDL_JoystickNumAxes(g_joy);

    int text_ok = (text_init() == 0);
    int doc_ok = doc_engine_init();
    (void)doc_ok;
    ensure_canvas();
    present_color(20, 20, 40);

    int net_ok = 0, curl_ok = 0;

    if (!text_ok) {
        present_color(150, 0, 0); SDL_Delay(2500);
    } else if (R_FAILED(socketInitializeDefault())) {
        message_screen("Falha ao iniciar a rede do Switch.", NULL);
    } else if ((net_ok = 1) && net_init() != 0) {
        message_screen("Falha ao iniciar o curl.", NULL);
    } else {
        curl_ok = 1;
        store_init();
        // Restaura a ultima orientacao escolhida (antes era sempre retrato no boot).
        { int savedPortrait; if (store_load_orientation(&savedPortrait) && savedPortrait != g_portrait) { g_portrait = savedPortrait; ensure_canvas(); } }
        { int savedNight; if (store_load_doc_night(&savedNight)) g_doc_night_mode = savedNight ? 1 : 0; }
        load_area_visibility();
        books_ensure_dir();
        local_root_load_config();
        if (configure_server() && authenticate()) {
            if (!g_offline_mode && maybe_install_update()) goto cleanup;
            char lastAreaKey[32] = {0};
            int savedArea = AREA_MANGA;
            if (store_load_last_area(lastAreaKey, sizeof(lastAreaKey))) savedArea = area_from_storage_key(lastAreaKey);
            savedArea = first_visible_area(savedArea);
            areaIdx = savedArea;
            load_continue();
            if (g_offline_mode) {
                load_offline_manager();
                if (savedArea == AREA_DOWNLOADED) {
                    areaIdx = AREA_DOWNLOADED;
                    g_offline_back = SC_CONTINUE;
                    screen = SC_OFFLINE;
                } else if (savedArea == AREA_LOCAL && local_root_has_visible_content(g_local_root)) {
                    areaIdx = AREA_LOCAL;
                    g_local_back = SC_CONTINUE;
                    load_local_browser(local_start_path());
                    screen = SC_LOCAL;
                } else if (contN > 0) {
                    screen = SC_CONTINUE;
                } else if (area_user_visible(AREA_DOWNLOADED) && offlineN > 0) {
                    areaIdx = AREA_DOWNLOADED;
                    g_offline_back = SC_CONTINUE;
                    screen = SC_OFFLINE;
                } else if (area_user_visible(AREA_LOCAL) && local_root_has_visible_content(g_local_root)) {
                    areaIdx = AREA_LOCAL;
                    g_local_back = SC_CONTINUE;
                    load_local_browser(local_start_path());
                    screen = SC_LOCAL;
                } else {
                    screen = SC_CONTINUE;
                }
            } else {
                if (savedArea == AREA_DOWNLOADED) {
                    areaIdx = AREA_DOWNLOADED;
                    g_offline_back = SC_CONTINUE;
                    load_offline_manager();
                    screen = SC_OFFLINE;
                } else if (savedArea == AREA_LOCAL) {
                    if (local_root_has_visible_content(g_local_root)) {
                        areaIdx = AREA_LOCAL;
                        g_local_back = SC_CONTINUE;
                        load_local_browser(local_start_path());
                        screen = SC_LOCAL;
                    } else {
                        areaIdx = AREA_MANGA;
                        load_catalog();
                        screen = contN > 0 ? SC_CONTINUE : SC_SERIES;
                    }
                } else {
                    areaIdx = savedArea;
                    load_catalog();
                    screen = SC_SERIES;
                }
            }
            int running = 1;
            running_ptr = &running;
            SDL_Event e;
            int firstFrame = 1;
            Uint32 lastRender = 0;
            int catalogRepeat = -1;
            Uint32 repeatAfter = 0;
            while (running && appletMainLoop()) {
                Uint32 frameStart = SDL_GetTicks();
                int hadEvent = 0;
                while (SDL_PollEvent(&e)) {
                    hadEvent = 1;
                    if (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERMOTION ||
                        e.type == SDL_FINGERUP || e.type == SDL_JOYBUTTONDOWN) g_last_activity = SDL_GetTicks();
                    if (e.type == SDL_QUIT) { running = 0; break; }

                    if (e.type == SDL_FINGERDOWN) {
                        if (screen == SC_READER) {
                            reader_touch_begin(e.tfinger.fingerId, e.tfinger.x, e.tfinger.y);
                        } else {
                            screen_to_logical(e.tfinger.x, e.tfinger.y, &downLX, &downLY);
                            lastLY = downLY; movedMax = 0; dragAccum = 0; fingerDown = 1;
                            catalogDragOrigin = catScroll;
                            catalogGesturePending = is_catalog_screen() && downLY >= catalog_view_top() &&
                                                    downLY < catalog_list_bottom();
                        }
                    } else if (e.type == SDL_FINGERMOTION) {
                        if (screen == SC_READER) {
                            reader_touch_move(e.tfinger.fingerId, e.tfinger.x, e.tfinger.y);
                        } else if (fingerDown) {
                            int cx, cy; screen_to_logical(e.tfinger.x, e.tfinger.y, &cx, &cy);
                            int d = abs(cx - downLX) + abs(cy - downLY);
                            if (d > movedMax) movedMax = d;
                            if (movedMax > TAP_THRESH) handle_drag(cy);
                            lastLY = cy;
                        }
                    } else if (e.type == SDL_FINGERUP) {
                        if (screen == SC_READER) {
                            reader_touch_end(e.tfinger.fingerId, e.tfinger.x, e.tfinger.y);
                        } else {
                            if (fingerDown) {
                                int ux, uy;
                                screen_to_logical(e.tfinger.x, e.tfinger.y, &ux, &uy);
                                if (is_catalog_screen()) {
                                    if (movedMax <= TAP_THRESH && abs(ux-downLX)+abs(uy-downLY) <= TAP_THRESH)
                                        handle_tap(downLX, downLY);
                                    else handle_drag(uy);
                                } else if (movedMax <= TAP_THRESH) handle_tap(downLX, downLY);
                                else handle_swipe_release(ux - downLX, uy - downLY);
                            }
                            fingerDown = 0;
                            catalogGesturePending = 0;
                        }
                    } else if (e.type == SDL_JOYBUTTONDOWN) {
                        int b = e.jbutton.button;
                        if (b == JOY_PLUS) { running = 0; break; }
                        if (b == JOY_ZL || b == JOY_ZR) { toggle_orientation(); continue; }

                        if (is_catalog_screen()) {
                            if (catalog_move_selection(b)) {
                                catalogRepeat = b;
                                repeatAfter = SDL_GetTicks() + 260;
                            }
                            else if (b == JOY_L) catalog_step_page(-1);
                            else if (b == JOY_R) catalog_step_page(1);
                            else if (b == JOY_Y) { g_search[0] = '\0'; switch_area_next(); }
                            else if (b == JOY_X) {
                                if (g_search[0]) clear_catalog_search();
                                else toggle_catalog_view();
                            }
                            else if (b == JOY_MINUS) { catalog_cache_clear_all(); store_clear_token(); if (g_token) { free(g_token); g_token = NULL; } if (!authenticate()) { running = 0; break; } switch_area_to(first_visible_area(areaIdx)); }
                            else if (b == JOY_B) {
                                if (g_search[0] && !catalogFavorites) clear_catalog_search();
                                else if (catalogFavorites) return_to_library();
                                else { load_continue(); screen = SC_CONTINUE; }
                            }
                            else if (b == JOY_A && catCount > 0) enter_series(catSel);
                            else if (b == JOY_A && catalogLoadFailed && !g_offline_mode) retry_catalog();
                        } else if (screen == SC_CHAPTERS) {
                            if (b == JOY_UP && chapSel > 0) { chapSel--; chapter_selection_changed(); }
                            else if (b == JOY_DOWN && chapSel < chapVisCount - 1) { chapSel++; chapter_selection_changed(); }
                            else if (b == JOY_DRIGHT && chap_tabs_visible()) { chapTab = (chapTab + 1) % 3; chap_rebuild_visible(); }
                            else if (b == JOY_DLEFT) chapter_filter_next();
                            else if (b == JOY_L && chapVisCount) {
                                chapSel -= chap_visible_rows();
                                if (chapSel < 0) chapSel = 0;
                                chapter_selection_changed();
                            }
                            else if (b == JOY_R) open_chapter_shortcut();
                            else if (b == JOY_MINUS) { toggle_current_favorite(); }
                            else if (b == JOY_Y) { chapReversed = !chapReversed; chap_rebuild_visible(); }
                            else if (b == JOY_X && areaIdx != AREA_BOOKS) { offline_download_all_chapters(); }
                            else if (b == JOY_A && chapVisCount > 0) enter_reader(chapSel);
                            else if (b == JOY_A && chaptersLoadFailed) queue_chapters();
                            else if (b == JOY_B) leave_chapters();
                            if (chapSel < chapScroll) chapScroll = chapSel;
                            if (chapSel >= chapScroll + chap_visible_rows()) chapScroll = chapSel - chap_visible_rows() + 1;
                        } else if (screen == SC_CONTINUE) {
                            if (b == JOY_UP && contSel > 0) contSel--;
                            else if (b == JOY_DOWN && contSel < contN - 1) contSel++;
                            else if (b == JOY_A && contN > 0) enter_reader_from_record(contIds[contSel]);
                            else if (b == JOY_MINUS) continue_hide_selected(contSel);
                            else if (b == JOY_X && (area_user_visible(AREA_DOWNLOADED) || offline_queue_present())) { areaIdx = AREA_DOWNLOADED; save_current_area(); g_offline_back = SC_CONTINUE; load_offline_manager(); screen = SC_OFFLINE; }
                            else if (b == JOY_Y && area_user_visible(AREA_LOCAL)) { areaIdx = AREA_LOCAL; save_current_area(); g_local_back = SC_CONTINUE; load_local_browser(local_start_path()); screen = SC_LOCAL; }
                            else if (b == JOY_B) switch_area_to(areaIdx);
                            if (contSel < contScroll) contScroll = contSel;
                            if (contSel >= contScroll + visible_rows()) contScroll = contSel - visible_rows() + 1;
                        } else if (screen == SC_OFFLINE) {
                            if (b == JOY_UP && offlineSel > 0) offlineSel--;
                            else if (b == JOY_DOWN && offlineSel < offlineN - 1) offlineSel++;
                            else if (b == JOY_A && offlineN > 0) enter_reader_from_record_source(offlineIds[offlineSel], READER_SRC_OFFLINE, SC_OFFLINE);
                            else if (b == JOY_X && offlineN > 0) offline_delete_selected();
                            else if (b == JOY_Y) offline_delete_all();
                            else if (b == JOY_L) { offlineSel -= offline_visible_rows(); if (offlineSel < 0) offlineSel = 0; }
                            else if (b == JOY_R && offline_queue_present()) download_control();
                            else if (b == JOY_R) { offlineSel += offline_visible_rows(); if (offlineSel > offlineN - 1) offlineSel = offlineN - 1; }
                            else if (b == JOY_DLEFT && offline_queue_present()) confirm_clear_download_queue();
                            else if (b == JOY_MINUS) { g_search[0] = '\0'; load_offline_manager(); }
                            else if (b == JOY_B) leave_sd_area(g_offline_back);
                            if (offlineN <= 0) offlineSel = 0;
                            else if (offlineSel > offlineN - 1) offlineSel = offlineN - 1;
                            if (offlineSel < 0) offlineSel = 0;
                            if (offlineSel < offlineScroll) offlineScroll = offlineSel;
                            if (offlineSel >= offlineScroll + offline_visible_rows()) offlineScroll = offlineSel - offline_visible_rows() + 1;
                        } else if (screen == SC_LOCAL) {
                            if (b == JOY_UP && localSel > 0) localSel--;
                            else if (b == JOY_DOWN && localSel < localN - 1) localSel++;
                            else if (b == JOY_L) { localSel -= visible_rows(); if (localSel < 0) localSel = 0; }
                            else if (b == JOY_R) { localSel += visible_rows(); if (localSel > localN - 1) localSel = localN - 1; }
                            else if (b == JOY_A && localN > 0) local_open_selected(0);
                            else if (b == JOY_Y && localN > 0) local_open_selected(1);
                            else if (b == JOY_X) { snprintf(g_picker_cwd, sizeof(g_picker_cwd), "%s", g_local_root); load_local_picker(g_picker_cwd); screen = SC_LOCAL_PICKER; }
                            else if (b == JOY_MINUS) { g_search[0] = '\0'; load_local_browser(g_local_cwd); }
                            else if (b == JOY_B) { if (local_can_go_parent(g_local_cwd, g_local_root)) local_go_parent(); else leave_sd_area(g_local_back); }
                            if (localN <= 0) localSel = 0;
                            else if (localSel > localN - 1) localSel = localN - 1;
                            if (localSel < 0) localSel = 0;
                            if (localSel < localScroll) localScroll = localSel;
                            if (localSel >= localScroll + visible_rows()) localScroll = localSel - visible_rows() + 1;
                        } else if (screen == SC_LOCAL_PICKER) {
                            if (b == JOY_UP && localSel > 0) localSel--;
                            else if (b == JOY_DOWN && localSel < localN - 1) localSel++;
                            else if (b == JOY_L) { localSel -= visible_rows(); if (localSel < 0) localSel = 0; }
                            else if (b == JOY_R) { localSel += visible_rows(); if (localSel > localN - 1) localSel = localN - 1; }
                            else if (b == JOY_A && localN > 0) picker_enter_selected();
                            else if (b == JOY_X) picker_use_current();
                            else if (b == JOY_B) picker_go_parent();
                            if (localN <= 0) localSel = 0;
                            else if (localSel > localN - 1) localSel = localN - 1;
                            if (localSel < 0) localSel = 0;
                            if (localSel < localScroll) localScroll = localSel;
                            if (localSel >= localScroll + visible_rows()) localScroll = localSel - visible_rows() + 1;
                        } else if (screen == SC_SETTINGS) {
                            if (b == JOY_MINUS) {
                                other_apps_screen();
                            } else if (b == JOY_A) {
                                catalog_cache_clear_all();
                                store_clear_token();
                                store_clear_user();
                                if (g_token) { free(g_token); g_token = NULL; }
                                g_username[0] = '\0';
                                if (authenticate()) { catPage = 0; catSel = 0; switch_area_to(first_visible_area(areaIdx)); }
                            } else if (b == JOY_PLUS) {
                                catalog_cache_clear_all();
                                store_clear_token();
                                if (g_token) { free(g_token); g_token = NULL; }
                                if (qr_login_screen()) { catPage = 0; catSel = 0; switch_area_to(first_visible_area(areaIdx)); }
                            } else if (b == JOY_X) {
                                snprintf(g_picker_cwd, sizeof(g_picker_cwd), "%s", g_local_root[0] ? g_local_root : "sdmc:/");
                                if (!path_is_dir(g_picker_cwd)) snprintf(g_picker_cwd, sizeof(g_picker_cwd), "sdmc:/");
                                load_local_picker(g_picker_cwd);
                                screen = SC_LOCAL_PICKER;
                            } else if (b == JOY_Y) {
                                mkdir(LOCAL_ROOT_DEFAULT, 0777);
                                mkdir(LOCAL_BOOKS_DEFAULT, 0777);
                                local_root_save(LOCAL_ROOT_DEFAULT);
                                success_screen("Pastas padrao definidas.", "Mangas: sdmc:/Mangas  Livros: sdmc:/Livros");
                            } else if (b == JOY_L || b == JOY_R) {
                                settingsAreaSel = areaIdx >= 0 && areaIdx < AREA_COUNT ? areaIdx : 0;
                                screen = SC_AREA_SETTINGS;
                            } else if (b == JOY_B) {
                                if (catalogFavorites && area_user_visible(areaIdx)) screen = SC_FAVORITES;
                                else switch_area_to(areaIdx);
                            }
                        } else if (screen == SC_AREA_SETTINGS) {
                            if (b == JOY_UP && settingsAreaSel > 0) settingsAreaSel--;
                            else if (b == JOY_DOWN && settingsAreaSel < AREA_COUNT - 1) settingsAreaSel++;
                            else if (b == JOY_A) toggle_area_hidden(settingsAreaSel);
                            else if (b == JOY_B) screen = SC_SETTINGS;
                        } else {
                            if (b == JOY_A && reader_retry_page()) { /* Permanece na pagina atual. */ }
                            else if (b == JOY_A && next_prompt_started && !next_prompt_cancelled && reader_has_next_chapter()) reader_open_next_chapter_now();
                            else if (b == JOY_X && next_prompt_started) { next_prompt_cancelled = 1; next_prompt_started = 0; reader_show_overlay(); }
                            else if (b == JOY_X && g_reader_source == READER_SRC_DOC) doc_toggle_night_mode();
                            else if (b == JOY_X && g_reader_source == READER_SRC_REMOTE) offline_download_current_chapter();
                            else if (b == JOY_Y) { if (g_reader_source == READER_SRC_DOC) doc_cycle_text_size(); else reader_cycle_fit(); }
                            else if (b == JOY_MINUS) reader_navigation();
                            else if (b == JOY_DOWN) reader_scroll_or_turn(1);
                            else if (b == JOY_UP) reader_scroll_or_turn(-1);
                            else if (b == JOY_R || b == JOY_DRIGHT || b == JOY_A) reader_scroll_or_turn(1);
                            else if (b == JOY_L || b == JOY_DLEFT) reader_scroll_or_turn(-1);
                            else if (b == JOY_B) { reader_leave(); screen = g_reader_back; }
                        }
                    } else if (e.type == SDL_JOYBUTTONUP && e.jbutton.button == catalogRepeat) {
                        catalogRepeat = -1;
                    }
                }

                if (!is_catalog_screen() || fingerDown) catalogRepeat = -1;
                if (catalogRepeat >= 0 && SDL_TICKS_PASSED(SDL_GetTicks(), repeatAfter)) {
                    catalog_move_selection(catalogRepeat);
                    g_last_activity = SDL_GetTicks();
                    repeatAfter = g_last_activity + 90;
                    hadEvent = 1;
                }
                if (!is_catalog_screen() && browse_busy(&catalogJob)) browse_cancel(&catalogJob);
                if (!is_catalog_screen() && screen != SC_CONTINUE) {
                    cover_cache_cancel_pending();
                    cover_cache_pump();
                }
                hadEvent |= tick_catalog();
                hadEvent |= tick_chapters();
                if (!fingerDown) hadEvent |= tick_chapter_scan();
                hadEvent |= tick_download_job(0);
                hadEvent |= tick_download_progress();
                if (offlineRefreshPending && screen == SC_OFFLINE && !fingerDown) {
                    load_offline_manager();
                    hadEvent = 1;
                }
                reader_tick();
                int analogActive = (screen == SC_READER) ? reader_analog_update() : 0;
                int animating = app_is_animating() || analogActive;
                Uint32 nowMs = SDL_GetTicks();
                static Uint32 lastProgressSave = 0;
                if (nowMs - lastProgressSave >= 2000) {
                    lastProgressSave = nowMs;
                    store_flush();
                }
                if (hadEvent || animating || firstFrame || (nowMs - lastRender >= 1000)) {
                    firstFrame = 0;
                    lastRender = nowMs;
                    begin_frame();
                    if (is_catalog_screen()) render_series();
                    else if (screen == SC_CONTINUE) render_continue();
                    else if (screen == SC_OFFLINE) render_offline_manager();
                    else if (screen == SC_LOCAL) render_local_browser();
                    else if (screen == SC_LOCAL_PICKER) render_local_picker();
                    else if (screen == SC_SETTINGS) render_settings();
                    else if (screen == SC_AREA_SETTINGS) render_area_settings();
                    else if (screen == SC_CHAPTERS) render_chapters();
                    else render_reader();
                    end_frame();
                }
                int interval = animating ? 16 : is_catalog_screen() ? 32 : 80;
                int elapsed = (int)(SDL_GetTicks() - frameStart);
                if (running && elapsed < interval) SDL_Delay(interval - elapsed);
            }
            store_flush();
        }
    }

cleanup:
    wait_download_cancel();
    browse_close(&catalogJob);
    browse_close(&chapterJob);
    browse_close(&favoriteJob);
    doc_engine_exit();
    page_cache_clear();
    if (g_ser)   cJSON_Delete(g_ser);
    catalog_cache_clear_all();
    if (pageDecodeLock) SDL_DestroyMutex(pageDecodeLock);
    if (g_token) free(g_token);
    if (curl_ok) net_exit();
    if (net_ok)  socketExit();
    if (text_ok) text_exit();
    if (gCanvas) SDL_DestroyTexture(gCanvas);
    if (gRen)    SDL_DestroyRenderer(gRen);
    if (win)     SDL_DestroyWindow(win);
    IMG_Quit();
    SDL_Quit();
    return 0;
}
