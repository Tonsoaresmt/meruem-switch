import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {mkdirSync, readFileSync, writeFileSync} from 'node:fs';

const source = readFileSync('source/main.c', 'utf8');
function extract(name) {
    const match = source.match(new RegExp(`^static [^\\n]+\\b${name}\\([^\\n]*\\) \\{(?:[^\\n]*}\\r?$|[\\s\\S]*?^})`, 'm'));
    assert(match, name);
    return match[0];
}
const code = `
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#define DISCOVERY_MIN_SERIES ${source.match(/#define DISCOVERY_MIN_SERIES (\d+)/)[1]}
#define CAT_CACHE_TTL_MS 180000
#define AREA_COUNT 5
typedef unsigned Uint32;
typedef struct { int total, count; } cJSON;
static int catalogRandomizeNext, areaIdx, catPage, catTotal, catCount, catSel, catScroll;
static int catalogFavorites, catalogLoadFailed, g_offline_mode;
static int catalogTotalCache[AREA_COUNT], catCachePage[AREA_COUNT];
static Uint32 catCacheTime[AREA_COUNT], ticks = 100;
static cJSON *g_cat, *catCache[AREA_COUNT];
static Uint32 SDL_GetTicks(void) { return ticks; }
static char g_search[12];
static int counts[14], fetches, last[4], failPage;
static int randomValue;
static int testRand(void) { return randomValue; }
#define rand testRand
static int json_int(const cJSON *j, const char *key, int fallback) { (void)key; return j ? j->total : fallback; }
static const cJSON *cJSON_GetObjectItemCaseSensitive(const cJSON *j, const char *key) { (void)key; return j; }
static int cJSON_GetArraySize(const cJSON *j) { return j ? j->count : 0; }
static void cJSON_Delete(cJSON *j) { free(j); }
static cJSON *cJSON_Duplicate(const cJSON *j, int deep) { (void)deep; cJSON *copy = malloc(sizeof(*copy)); *copy = *j; return copy; }
static cJSON *fetch_catalog_json_page(int page, int *failed) {
    assert(page >= 0 && page < 14 && fetches < 4);
    last[fetches++] = page;
    *failed = page == failPage;
    if (*failed) return NULL;
    cJSON row = {14, counts[page]};
    return cJSON_Duplicate(&row, 1);
}
static void shuffle_catalog_series_if_needed(int shouldShuffle) { (void)shouldShuffle; }
static void draw_catalog_loading(void) {}
${['catalog_discovery_page','catalog_series_count','catalog_discovery_cache_ok','load_catalog'].map(extract).join('\n')}
static void reset(void) {
    cJSON_Delete(g_cat); g_cat = NULL;
    cJSON_Delete(catCache[0]); catCache[0] = NULL;
    catalogRandomizeNext = 1;
    catPage = catSel = catScroll = fetches = randomValue = 0;
    catalogTotalCache[0] = 0;
    failPage = -1;
    g_search[0] = 0;
    for (int i = 0; i < 14; ++i) counts[i] = 40;
    counts[0] = 25;
    counts[13] = 1;
}
int main(void) {
    for (randomValue = 0; randomValue < 1024; ++randomValue) {
        assert(catalog_discovery_page(14) >= 1 && catalog_discovery_page(14) <= 12);
    }
    assert(catalog_discovery_page(2) == 0 && catalog_discovery_page(1) == 0);
    reset(); randomValue = 12; load_catalog();
    assert(catPage == 1 && catCount == 40 && catTotal == 14 && fetches == 2);
    reset(); counts[1] = 1; load_catalog();
    assert(catPage == 0 && catCount == 25 && fetches == 2);
    reset(); counts[1] = 1; catalogTotalCache[0] = 14; load_catalog();
    assert(last[0] == 1 && catPage == 0 && catCount == 25 && fetches == 2);
    reset(); counts[0] = 0; counts[1] = 3; load_catalog();
    assert(catPage == 1 && catCount == 3 && !catCache[0]);
    reset(); catalogRandomizeNext = 0; catPage = 13; load_catalog();
    assert(catPage == 13 && catCount == 1 && fetches == 1 && !catCache[0]);
    reset(); g_search[0] = 'x'; counts[0] = 1; load_catalog();
    assert(catPage == 0 && catCount == 1 && fetches == 1 && !catCache[0]);
    reset(); catCache[0] = cJSON_Duplicate(&(cJSON){14,1}, 1); catCachePage[0] = 13; catCacheTime[0] = ticks;
    load_catalog();
    assert(catCount == 40 && catPage != 13 && fetches == 2);
    reset(); catalogTotalCache[0] = 14; failPage = 1; load_catalog();
    assert(catPage == 0 && catCount == 25 && !catalogLoadFailed);
    reset();
    puts("PASS: discovery skips short tail, falls back on sparse/error, keeps manual pagination and search");
}
`;
assert.match(source, /Pagina %d\/%d/);
mkdirSync('build', {recursive: true});
writeFileSync('build/test_catalog_discovery.c', code);
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe',
    ['-std=c11', '-Wall', '-Wextra', '-Werror', 'build/test_catalog_discovery.c', '-o', 'build/test_catalog_discovery.exe'], {stdio: 'inherit'});
execFileSync('build/test_catalog_discovery.exe', [], {stdio: 'inherit'});
