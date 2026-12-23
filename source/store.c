// store.c - token + historico de leitura no SD (sdmc:/switch/Meruem).
// progress.json: { "<bookId>": { p, sid, st, cl, pb, cv, pg, ts }, ... }
#include "store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>
#include "cJSON.h"

#ifndef STORE_SD_ROOT
#define STORE_SD_ROOT "sdmc:"
#endif
#define DIR_BASE STORE_SD_ROOT "/switch"
#define DIR_APP  DIR_BASE "/Meruem"
#define TOKEN_F  DIR_APP "/token.txt"
#define SERVER_F DIR_APP "/server.txt"
#define USER_F   DIR_APP "/user.txt"
#define SEEN_F   DIR_APP "/update_seen.txt"
#define LOCAL_F  DIR_APP "/local_root.txt"
#define AREA_F   DIR_APP "/last_area.txt"
#define AREAS_F  DIR_APP "/hidden_areas.txt"
#define ORIENT_F DIR_APP "/orientation.txt"
#define DOCNIGHT_F DIR_APP "/doc_night.txt"
#define PROG_F   DIR_APP "/progress.json"
#define OFFSER_F DIR_APP "/offline_series.json"
#define FITM_F   DIR_APP "/fit_modes.json"
#define CONTINUE_DIR DIR_APP "/continue_hidden"
#define CONTINUE_MARKER_CAP (sizeof(CONTINUE_DIR) + 2 * 95 + 1)
#define BOOKMARK_DIR DIR_APP "/bookmarks"

static cJSON *g_prog = NULL;
static int g_progress_dirty;
static cJSON *g_offser = NULL;   // { seriesId: estado offline 0/1/2 }
static cJSON *g_fitm = NULL;     // { seriesId: modo de ajuste 0=Auto 1=Conter 2=Largura }
static char g_continue_restored[96];

static int replace_staged_file(const char *path, const char *tmp, const char *bak) {
    if (rename(tmp, path) == 0) {
        remove(bak);
        return 1;
    }
    struct stat st;
    if (stat(path, &st) || !S_ISREG(st.st_mode)) return 0;
    // FAT implementations may refuse to rename over an existing file.
    if (remove(bak) != 0 && errno != ENOENT) return 0;
    if (rename(path, bak) != 0) return 0;
    if (rename(tmp, path) != 0) { rename(bak, path); return 0; }
    remove(bak);
    return 1;
}

void store_init(void) {
    mkdir(DIR_BASE, 0777);
    mkdir(DIR_APP, 0777);
    FILE *f = fopen(PROG_F, "rb");
    if (!f) f = fopen(PROG_F ".bak", "rb");
    if (f) {
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        if (n > 0 && n < 8 * 1024 * 1024) {
            char *buf = (char *)malloc((size_t)n + 1);
            if (buf) { size_t rd = fread(buf, 1, (size_t)n, f); buf[rd] = '\0'; g_prog = cJSON_Parse(buf); free(buf); }
        }
        fclose(f);
    }
    if (!g_prog) g_prog = cJSON_CreateObject();

    FILE *fo = fopen(OFFSER_F, "rb");
    if (fo) {
        fseek(fo, 0, SEEK_END); long n2 = ftell(fo); fseek(fo, 0, SEEK_SET);
        if (n2 > 0 && n2 < 4 * 1024 * 1024) {
            char *b2 = (char *)malloc((size_t)n2 + 1);
            if (b2) { size_t rd = fread(b2, 1, (size_t)n2, fo); b2[rd] = '\0'; g_offser = cJSON_Parse(b2); free(b2); }
        }
        fclose(fo);
    }
    if (!g_offser) g_offser = cJSON_CreateObject();

    FILE *ff = fopen(FITM_F, "rb");
    if (ff) {
        fseek(ff, 0, SEEK_END); long n3 = ftell(ff); fseek(ff, 0, SEEK_SET);
        if (n3 > 0 && n3 < 2 * 1024 * 1024) {
            char *b3 = (char *)malloc((size_t)n3 + 1);
            if (b3) { size_t rd = fread(b3, 1, (size_t)n3, ff); b3[rd] = '\0'; g_fitm = cJSON_Parse(b3); free(b3); }
        }
        fclose(ff);
    }
    if (!g_fitm) g_fitm = cJSON_CreateObject();
}

int store_get_fit_mode(const char *seriesId, int fallback) {
    if (!g_fitm || !seriesId || !seriesId[0]) return fallback;
    cJSON *it = cJSON_GetObjectItemCaseSensitive(g_fitm, seriesId);
    return cJSON_IsNumber(it) ? it->valueint : fallback;
}

void store_set_fit_mode(const char *seriesId, int mode) {
    if (!g_fitm || !seriesId || !seriesId[0]) return;
    cJSON_DeleteItemFromObjectCaseSensitive(g_fitm, seriesId);
    if (mode > 0) cJSON_AddNumberToObject(g_fitm, seriesId, mode);  // 0=Auto = default, nao guarda
    char *s = cJSON_PrintUnformatted(g_fitm);
    if (s) {
        FILE *f = fopen(FITM_F, "wb");
        if (f) { fwrite(s, 1, strlen(s), f); fclose(f); }
        free(s);
    }
}

int store_get_series_offline(const char *seriesId) {
    if (!g_offser || !seriesId || !seriesId[0]) return 0;
    cJSON *it = cJSON_GetObjectItemCaseSensitive(g_offser, seriesId);
    return cJSON_IsNumber(it) ? it->valueint : 0;
}

void store_set_series_offline(const char *seriesId, int state) {
    if (!g_offser || !seriesId || !seriesId[0]) return;
    cJSON_DeleteItemFromObjectCaseSensitive(g_offser, seriesId);
    if (state > 0) cJSON_AddNumberToObject(g_offser, seriesId, state);
    char *s = cJSON_PrintUnformatted(g_offser);
    if (s) {
        FILE *f = fopen(OFFSER_F, "wb");
        if (f) { fwrite(s, 1, strlen(s), f); fclose(f); }
        free(s);
    }
}

void store_clear_series_offline_all(void) {
    if (g_offser) cJSON_Delete(g_offser);
    g_offser = cJSON_CreateObject();
    remove(OFFSER_F);
}

int store_load_token(char *out, size_t cap) {
    if (!out || cap == 0) return 0;
    FILE *f = fopen(TOKEN_F, "rb");
    if (!f) return 0;
    size_t n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    size_t len = strlen(out);
    while (len > 0 && (out[len-1]=='\n'||out[len-1]=='\r'||out[len-1]==' '||out[len-1]=='\t')) out[--len] = '\0';
    return len > 0 ? 1 : 0;
}
void store_save_token(const char *token) {
    if (!token) return;
    FILE *f = fopen(TOKEN_F, "wb");
    if (!f) return;
    fwrite(token, 1, strlen(token), f);
    fclose(f);
}
void store_clear_token(void) { remove(TOKEN_F); }

static void trim_line(char *s) {
    size_t len;
    if (!s) return;
    len = strlen(s);
    while (len > 0 && (s[len-1]=='\n'||s[len-1]=='\r'||s[len-1]==' '||s[len-1]=='\t'||s[len-1]=='/')) {
        s[--len] = '\0';
    }
}

int store_load_server(char *out, size_t cap) {
    FILE *f;
    size_t n;
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    f = fopen(SERVER_F, "rb");
    if (!f) return 0;
    n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    trim_line(out);
    return out[0] ? 1 : 0;
}

void store_save_server(const char *url) {
    FILE *f;
    char clean[256];
    if (!url || !url[0]) return;
    snprintf(clean, sizeof(clean), "%s", url);
    trim_line(clean);
    f = fopen(SERVER_F, "wb");
    if (!f) return;
    fwrite(clean, 1, strlen(clean), f);
    fclose(f);
}

int store_load_user(char *out, size_t cap) {
    FILE *f;
    size_t n;
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    f = fopen(USER_F, "rb");
    if (!f) return 0;
    n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    trim_line(out);
    return out[0] ? 1 : 0;
}

void store_save_user(const char *user) {
    FILE *f;
    char clean[128];
    if (!user || !user[0]) return;
    snprintf(clean, sizeof(clean), "%s", user);
    trim_line(clean);
    f = fopen(USER_F, "wb");
    if (!f) return;
    fwrite(clean, 1, strlen(clean), f);
    fclose(f);
}

void store_clear_user(void) { remove(USER_F); }

int store_load_update_seen(char *out, size_t cap) {
    FILE *f;
    size_t n;
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    f = fopen(SEEN_F, "rb");
    if (!f) return 0;
    n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    trim_line(out);
    return out[0] ? 1 : 0;
}

void store_save_update_seen(const char *tag) {
    FILE *f;
    char clean[64];
    if (!tag || !tag[0]) return;
    snprintf(clean, sizeof(clean), "%s", tag);
    trim_line(clean);
    f = fopen(SEEN_F, "wb");
    if (!f) return;
    fwrite(clean, 1, strlen(clean), f);
    fclose(f);
}

int store_load_local_root(char *out, size_t cap) {
    FILE *f;
    size_t n;
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    f = fopen(LOCAL_F, "rb");
    if (!f) return 0;
    n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    trim_line(out);
    if (strcmp(out, "sdmc:") == 0 && cap > 6) snprintf(out, cap, "sdmc:/");
    return out[0] ? 1 : 0;
}

void store_save_local_root(const char *path) {
    FILE *f;
    char clean[512];
    if (!path || !path[0]) return;
    snprintf(clean, sizeof(clean), "%s", path);
    trim_line(clean);
    if (strcmp(clean, "sdmc:") == 0) snprintf(clean, sizeof(clean), "sdmc:/");
    f = fopen(LOCAL_F, "wb");
    if (!f) return;
    fwrite(clean, 1, strlen(clean), f);
    fclose(f);
}

int store_load_last_area(char *out, size_t cap) {
    FILE *f;
    size_t n;
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    f = fopen(AREA_F, "rb");
    if (!f) return 0;
    n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    trim_line(out);
    return out[0] ? 1 : 0;
}

void store_save_last_area(const char *area) {
    FILE *f;
    char clean[32];
    if (!area || !area[0]) return;
    snprintf(clean, sizeof(clean), "%s", area);
    trim_line(clean);
    f = fopen(AREA_F, "wb");
    if (!f) return;
    fwrite(clean, 1, strlen(clean), f);
    fclose(f);
}

int store_load_area_hidden_mask(unsigned *mask) {
    FILE *f;
    char buf[32];
    size_t n;
    if (!mask) return 0;
    *mask = 0;
    f = fopen(AREAS_F, "rb");
    if (!f) return 0;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    trim_line(buf);
    if (!buf[0]) return 0;
    *mask = (unsigned)strtoul(buf, NULL, 10);
    return 1;
}

void store_save_area_hidden_mask(unsigned mask) {
    FILE *f = fopen(AREAS_F, "wb");
    char buf[32];
    if (!f) return;
    snprintf(buf, sizeof(buf), "%u", mask);
    fwrite(buf, 1, strlen(buf), f);
    fclose(f);
}

int store_load_orientation(int *portrait) {
    FILE *f;
    char buf[16];
    size_t n;
    if (!portrait) return 0;
    f = fopen(ORIENT_F, "rb");
    if (!f) return 0;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    trim_line(buf);
    if (!buf[0]) return 0;
    *portrait = (int)strtol(buf, NULL, 10) ? 1 : 0;
    return 1;
}

void store_save_orientation(int portrait) {
    FILE *f = fopen(ORIENT_F, "wb");
    if (!f) return;
    fwrite(portrait ? "1" : "0", 1, 1, f);
    fclose(f);
}

int store_load_doc_night(int *enabled) {
    FILE *f;
    char buf[16];
    size_t n;
    if (!enabled) return 0;
    f = fopen(DOCNIGHT_F, "rb");
    if (!f) return 0;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    trim_line(buf);
    if (!buf[0]) return 0;
    *enabled = (int)strtol(buf, NULL, 10) ? 1 : 0;
    return 1;
}

void store_save_doc_night(int enabled) {
    FILE *f = fopen(DOCNIGHT_F, "wb");
    if (!f) return;
    fwrite(enabled ? "1" : "0", 1, 1, f);
    fclose(f);
}

void store_flush(void) {
    if (!g_prog || !g_progress_dirty) return;
    char *s = cJSON_PrintUnformatted(g_prog);
    if (!s) return;
    FILE *f = fopen(PROG_F ".tmp", "wb");
    if (f) {
        size_t n = strlen(s);
        int written = n < 8u * 1024u * 1024u && fwrite(s, 1, n, f) == n;
        if (fclose(f) == 0 && written &&
            replace_staged_file(PROG_F, PROG_F ".tmp", PROG_F ".bak")) g_progress_dirty = 0;
        else remove(PROG_F ".tmp");
    }
    free(s);
}

int store_get_progress(const char *bookId) {
    if (!g_prog || !bookId || !bookId[0]) return 1;
    cJSON *it = cJSON_GetObjectItemCaseSensitive(g_prog, bookId);
    if (!it) return 1;
    if (cJSON_IsNumber(it)) return it->valueint >= 1 ? it->valueint : 1;  // formato antigo
    cJSON *p = cJSON_GetObjectItemCaseSensitive(it, "p");
    int v = cJSON_IsNumber(p) ? p->valueint : 1;
    return v >= 1 ? v : 1;
}

int store_get_verified_page(const char *bookId, int *pages, double *touched) {
    if (pages) *pages = 0;
    if (touched) *touched = 0;
    if (!g_prog || !bookId || !bookId[0]) return 0;
    cJSON *it = cJSON_GetObjectItemCaseSensitive(g_prog, bookId);
    if (cJSON_IsNumber(it)) return it->valueint > 1 ? it->valueint : 0;
    cJSON *p = cJSON_GetObjectItemCaseSensitive(it, "pg");
    cJSON *ts = cJSON_GetObjectItemCaseSensitive(it, "ts");
    cJSON *shown = cJSON_GetObjectItemCaseSensitive(it, "shown");
    if (pages && cJSON_IsNumber(p)) *pages = p->valueint;
    if (touched && cJSON_IsNumber(ts)) *touched = ts->valuedouble;
    if (cJSON_IsNumber(shown)) return shown->valueint;
    p = cJSON_GetObjectItemCaseSensitive(it, "p");
    return cJSON_IsNumber(p) && p->valueint > 1 ? p->valueint : 0;
}

int store_get_doc_scale(const char *bookId, int fallback) {
    if (fallback < 0) fallback = 0;
    if (fallback > 3) fallback = 3;
    if (!g_prog || !bookId || !bookId[0]) return fallback;
    cJSON *it = cJSON_GetObjectItemCaseSensitive(g_prog, bookId);
    if (!it || !cJSON_IsObject(it)) return fallback;
    cJSON *x = cJSON_GetObjectItemCaseSensitive(it, "ds");
    if (!cJSON_IsNumber(x)) return fallback;
    int v = x->valueint;
    if (v < 0) v = 0;
    if (v > 3) v = 3;
    return v;
}

static void jset_num(cJSON *o, const char *k, double v) {
    cJSON *it = cJSON_GetObjectItemCaseSensitive(o, k);
    if (it) cJSON_SetNumberValue(it, v);
    else cJSON_AddNumberToObject(o, k, v);
}
static void jset_str(cJSON *o, const char *k, const char *v) {
    cJSON *item = cJSON_GetObjectItemCaseSensitive(o, k);
    if (cJSON_IsString(item) && item->valuestring && !strcmp(item->valuestring, v ? v : "")) return;
    cJSON_DeleteItemFromObjectCaseSensitive(o, k);
    cJSON_AddStringToObject(o, k, v ? v : "");
}

void store_mark_page_shown(const char *bookId, int page, int pages) {
    if (!g_prog || !bookId || page < 1 || pages < page) return;
    cJSON *item = cJSON_GetObjectItemCaseSensitive(g_prog, bookId);
    if (!cJSON_IsObject(item)) return;
    store_mark_reading_started(bookId);
    if (page > store_get_verified_page(bookId, NULL, NULL)) {
        jset_num(item, "shown", page);
        g_progress_dirty = 1;
    }
}

void store_mark_reading_started(const char *bookId) {
    if (!g_prog || !bookId || !*bookId) return;
    cJSON *item = cJSON_GetObjectItemCaseSensitive(g_prog, bookId);
    if (!cJSON_IsObject(item)) return;
    if (cJSON_GetObjectItemCaseSensitive(item, "downloadOnly")) {
        cJSON_DeleteItemFromObjectCaseSensitive(item, "downloadOnly");
        g_progress_dirty = 1;
    }
    if (!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "started"))) {
        cJSON_DeleteItemFromObjectCaseSensitive(item, "started");
        if (cJSON_AddBoolToObject(item, "started", 1)) g_progress_dirty = 1;
    }
}

int store_has_started_reading(const char *bookId) {
    const cJSON *item = g_prog && bookId && *bookId ? cJSON_GetObjectItemCaseSensitive(g_prog,bookId) : NULL;
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item,"started"));
}

void store_record(const char *bookId, int page, const char *seriesId,
                  const char *seriesTitle, const char *chapLabel,
                  const char *pageBase, const char *seriesCover, int pages) {
    if (!g_prog || !bookId || !bookId[0]) return;
    int oldPages = 0;
    int shown = store_get_verified_page(bookId, &oldPages, NULL);
    cJSON *it = cJSON_GetObjectItemCaseSensitive(g_prog, bookId);
    if (!it || !cJSON_IsObject(it)) {
        cJSON *entry = cJSON_CreateObject();
        if (!entry) return;
        int installed = it ? cJSON_ReplaceItemInObjectCaseSensitive(g_prog,bookId,entry) :
                             cJSON_AddItemToObject(g_prog,bookId,entry);
        if (!installed) { cJSON_Delete(entry); return; }
        it = entry;
    }
    if (oldPages > 0 && oldPages != pages && pageBase && !strncmp(pageBase, "doc:", 4)) {
        shown = shown >= oldPages ? pages : (int)((double)shown * pages / oldPages);
    }
    jset_num(it, "shown", shown);
    jset_num(it, "p", page);
    jset_str(it, "sid", seriesId);
    jset_str(it, "st", seriesTitle);
    jset_str(it, "cl", chapLabel);
    jset_str(it, "pb", pageBase);
    jset_str(it, "cv", seriesCover);
    jset_num(it, "pg", pages);
    jset_num(it, "ts", (double)time(NULL));
    g_progress_dirty = 1;
}

void store_register_download(const char *bookId, const char *seriesId, const char *seriesTitle,
                             const char *chapLabel, const char *pageBase, const char *cover, int pages) {
    if (!g_prog || !bookId || !*bookId || cJSON_GetObjectItemCaseSensitive(g_prog, bookId)) return;
    store_record(bookId, 1, seriesId, seriesTitle, chapLabel, pageBase, cover, pages);
    cJSON *item = cJSON_GetObjectItemCaseSensitive(g_prog, bookId);
    if (item) jset_num(item, "downloadOnly", 1);
}

void store_set_doc_scale(const char *bookId, int scale) {
    if (!g_prog || !bookId || !bookId[0]) return;
    if (scale < 0) scale = 0;
    if (scale > 3) scale = 3;
    cJSON *it = cJSON_GetObjectItemCaseSensitive(g_prog, bookId);
    if (!it || !cJSON_IsObject(it)) {
        if (it) cJSON_DeleteItemFromObjectCaseSensitive(g_prog, bookId);
        it = cJSON_CreateObject();
        cJSON_AddItemToObject(g_prog, bookId, it);
    }
    jset_num(it, "ds", scale);
    jset_num(it, "ts", (double)time(NULL));
    g_progress_dirty = 1;
    store_flush();
}

static int recent_cmp(const void *a, const void *b) {
    double ta = ((const StoreRecent *)a)->ts, tb = ((const StoreRecent *)b)->ts;
    return (tb > ta) - (tb < ta);  // decrescente
}

static int book_marker(const char *directory, const char *bookId, char *path, size_t cap) {
    static const char hex[] = "0123456789abcdef";
    if (!bookId || !bookId[0]) return 0;
    size_t len = strlen(bookId);
    size_t prefix = strlen(directory);
    if (len > 95 || cap < prefix + 1 + len * 2 + 1) return 0;
    memcpy(path, directory, prefix);
    path[prefix] = '/';
    char *name = path + prefix + 1;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)bookId[i];
        name[i * 2] = hex[c >> 4];
        name[i * 2 + 1] = hex[c & 15];
    }
    name[len * 2] = '\0';
    return 1;
}

int store_continue_hide(const char *bookId) {
    char marker[CONTINUE_MARKER_CAP];
    if (!book_marker(CONTINUE_DIR, bookId, marker, sizeof(marker)) ||
        !cJSON_GetObjectItemCaseSensitive(g_prog, bookId)) return 0;
    mkdir(CONTINUE_DIR, 0777);
    FILE *f = fopen(marker, "ab");
    if (!f) return 0;
    g_continue_restored[0] = '\0';
    return fclose(f) == 0;
}

void store_continue_restore(const char *bookId) {
    char marker[CONTINUE_MARKER_CAP];
    if (book_marker(CONTINUE_DIR, bookId, marker, sizeof(marker)) && strcmp(bookId, g_continue_restored) != 0 &&
        (remove(marker) == 0 || errno == ENOENT)) {
        snprintf(g_continue_restored, sizeof(g_continue_restored), "%s", bookId);
    }
}

StoreRecent *store_recent_snapshot(int *count, int visibleOnly) {
    *count = 0;
    if (!g_prog) return NULL;
    int cnt = cJSON_GetArraySize(g_prog);
    if (cnt <= 0) return NULL;
    StoreRecent *arr = malloc(sizeof(*arr) * (size_t)cnt);
    if (!arr) return NULL;
    int k = 0;
    for (cJSON *ch = g_prog->child; ch; ch = ch->next) {
        if (!ch->string) continue;
        if (visibleOnly && cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(ch, "downloadOnly"))) continue;
        double ts = 0;
        if (cJSON_IsObject(ch)) {
            cJSON *t = cJSON_GetObjectItemCaseSensitive(ch, "ts");
            if (cJSON_IsNumber(t)) ts = t->valuedouble;
        }
        snprintf(arr[k].id, sizeof(arr[k].id), "%s", ch->string);
        arr[k].ts = ts;
        k++;
    }
    qsort(arr, k, sizeof(*arr), recent_cmp);
    *count = k;
    return arr;
}

static int recent_ids(char ids[][96], int max, int visibleOnly) {
    if (max <= 0) return 0;
    int k;
    StoreRecent *arr = store_recent_snapshot(&k, visibleOnly);
    int out = 0;
    struct stat st;
    int checkHidden = visibleOnly && stat(CONTINUE_DIR, &st) == 0 && S_ISDIR(st.st_mode);
    for (int i = 0; i < k && out < max; i++) {
        char marker[CONTINUE_MARKER_CAP];
        if (checkHidden && book_marker(CONTINUE_DIR, arr[i].id, marker, sizeof(marker)) && stat(marker, &st) == 0) continue;
        snprintf(ids[out++], 96, "%s", arr[i].id);
    }
    free(arr);
    return out;
}

int store_recent(char ids[][96], int max) {
    return recent_ids(ids, max, 0);
}

int store_continue_recent(char ids[][96], int max) {
    return recent_ids(ids, max, 1);
}

int store_get_bookmark(const char *bookId, int *pages) {
    char path[sizeof(BOOKMARK_DIR) + 192], bak[sizeof(path) + 4];
    if (pages) *pages = 0;
    if (!book_marker(BOOKMARK_DIR, bookId, path, sizeof(path))) return 0;
    FILE *f = fopen(path, "rb");
    if (!f && errno == ENOENT) {
        snprintf(bak, sizeof(bak), "%s.bak", path);
        f = fopen(bak, "rb");
    }
    if (!f) return 0;
    char data[40] = {0}, extra;
    size_t n = fread(data, 1, sizeof(data)-1, f);
    fclose(f);
    long page = 0, count = 0;
    if (n == sizeof(data)-1 || sscanf(data, "%9ld %9ld %c", &page, &count, &extra) != 2 ||
        page < 1 || count < page) return 0;
    if (pages) *pages = (int)count;
    return (int)page;
}

int store_set_bookmark(const char *bookId, int page, int pages) {
    char path[sizeof(BOOKMARK_DIR) + 192], temp[sizeof(path)+4], bak[sizeof(path)+4];
    if (!book_marker(BOOKMARK_DIR, bookId, path, sizeof(path))) return 0;
    snprintf(bak, sizeof(bak), "%s.bak", path);
    if (!page) {
        if (remove(bak) != 0 && errno != ENOENT) return 0;
        return remove(path) == 0 || errno == ENOENT;
    }
    if (page < 1 || pages < page || pages > 999999999) return 0;
    mkdir(BOOKMARK_DIR, 0777);
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    FILE *f = fopen(temp, "wb");
    if (!f) return 0;
    int written = fprintf(f, "%d %d\n", page, pages) > 0;
    if (fclose(f) == 0 && written && replace_staged_file(path, temp, bak)) return 1;
    remove(temp);
    return 0;
}

int store_entry(const char *bookId,
                char *seriesId, size_t sidCap,
                char *seriesTitle, size_t stCap,
                char *chapLabel, size_t clCap,
                char *pageBase, size_t pbCap,
                char *seriesCover, size_t cvCap,
                int *page, int *pages) {
    if (seriesId && sidCap) seriesId[0] = '\0';
    if (seriesTitle && stCap) seriesTitle[0] = '\0';
    if (chapLabel && clCap) chapLabel[0] = '\0';
    if (pageBase && pbCap) pageBase[0] = '\0';
    if (seriesCover && cvCap) seriesCover[0] = '\0';
    if (page) *page = 1;
    if (pages) *pages = 1;
    if (!g_prog || !bookId) return 0;
    cJSON *it = cJSON_GetObjectItemCaseSensitive(g_prog, bookId);
    if (!it || !cJSON_IsObject(it)) return 0;
    cJSON *x;
    x = cJSON_GetObjectItemCaseSensitive(it, "sid"); if (seriesId && cJSON_IsString(x))    snprintf(seriesId, sidCap, "%s", x->valuestring);
    x = cJSON_GetObjectItemCaseSensitive(it, "st");  if (seriesTitle && cJSON_IsString(x)) snprintf(seriesTitle, stCap, "%s", x->valuestring);
    x = cJSON_GetObjectItemCaseSensitive(it, "cl");  if (chapLabel && cJSON_IsString(x))   snprintf(chapLabel, clCap, "%s", x->valuestring);
    x = cJSON_GetObjectItemCaseSensitive(it, "pb");  if (pageBase && cJSON_IsString(x))    snprintf(pageBase, pbCap, "%s", x->valuestring);
    x = cJSON_GetObjectItemCaseSensitive(it, "cv");  if (seriesCover && cJSON_IsString(x)) snprintf(seriesCover, cvCap, "%s", x->valuestring);
    x = cJSON_GetObjectItemCaseSensitive(it, "p");   if (page && cJSON_IsNumber(x))        *page = x->valueint;
    x = cJSON_GetObjectItemCaseSensitive(it, "pg");  if (pages && cJSON_IsNumber(x))       *pages = x->valueint;
    return 1;
}
