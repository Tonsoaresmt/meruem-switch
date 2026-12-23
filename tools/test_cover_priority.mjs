import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {mkdirSync, readFileSync, writeFileSync} from 'node:fs';

const source = readFileSync('source/main.c', 'utf8');
function extract(name) {
    const match = source.match(new RegExp(`^static [^\\n]+\\b${name}\\([^\\n]*\\) \\{[\\s\\S]*?^}`, 'm'));
    assert(match, name);
    return match[0];
}
const functions = ['cover_cancelled','cover_cache_pump','cover_texture_for_key','cover_priority_begin','cover_priority_end']
    .map(extract).join('\n');
mkdirSync('build', {recursive: true});
writeFileSync('build/test_cover_priority.c', `
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define COVER_CACHE_MAX 8
#define COVER_STARTS_PER_FRAME 3
#define COVER_WORKERS_MAX 4
#define SDL_ScaleModeLinear 0
typedef uint32_t Uint32;
typedef int SDL_Thread, SDL_Texture, SDL_Surface, SDL_atomic_t;
typedef struct {
    char id[96],url[640],token[512];
    SDL_Texture *tex;
    SDL_Thread *thread;
    SDL_Surface *surface;
    SDL_atomic_t ready,cancel;
    int failed;
    Uint32 failedAt;
    uint64_t used;
    int wanted;
} CoverCacheEntry;
static CoverCacheEntry g_cover_cache[COVER_CACHE_MAX];
static int g_offline_mode,g_cover_started_this_frame,requests,joins,freed,uploads;
static uint64_t g_cover_clock;
static Uint32 ticks;
static SDL_Texture texture;
static int gRen;
static const char *g_server="https://fixture.test",*g_token="test-token";
static int SDL_AtomicGet(SDL_atomic_t *a) {return *a;}
static void SDL_AtomicSet(SDL_atomic_t *a,int value) {*a=value;}
static Uint32 SDL_GetTicks(void) {return ticks;}
static void SDL_DestroyTexture(SDL_Texture *t) {(void)t;}
static void SDL_FreeSurface(SDL_Surface *s) {(void)s;freed++;}
static void SDL_WaitThread(SDL_Thread *t,void *exit) {(void)t;(void)exit;joins++;}
static SDL_Texture *SDL_CreateTextureFromSurface(int r, SDL_Surface *s) {(void)r;(void)s;uploads++;return &texture;}
static void SDL_SetTextureScaleMode(SDL_Texture *t,int mode) {(void)t;(void)mode;}
static int cover_download_thread(void *arg) {(void)arg;return 0;}
static SDL_Thread *SDL_CreateThread(int (*fn)(void *),const char *name,void *arg) {
    (void)fn;(void)name;(void)arg;requests++;return &requests;
}
${functions}
static CoverCacheEntry *entry(const char *tail) {
    for (int i=0;i<COVER_CACHE_MAX;i++) if (strstr(g_cover_cache[i].url,tail)) return &g_cover_cache[i];
    return NULL;
}
static void ready(CoverCacheEntry *e) {assert(e&&e->thread);e->ready=1;e->surface=&texture;}
int main(void) {
    cover_priority_begin();
    cover_texture_for_key("a","/a",1);
    cover_texture_for_key("b","/b",1);
    cover_texture_for_key("c","/c",1);
    cover_texture_for_key("d","/d",1);
    assert(requests==3 && !entry("/d"));
    cover_priority_begin();
    cover_texture_for_key("a","/a",0);
    cover_texture_for_key("q","/q",1);
    cover_texture_for_key("r","/r",1);
    cover_priority_end();
    assert(requests==4 && entry("/q") && !entry("/r"));
    assert(!entry("/a")->cancel && entry("/b")->cancel && entry("/c")->cancel);
    ready(entry("/b"));ready(entry("/c"));
    cover_cache_pump();
    assert(joins==2 && freed==2 && !uploads && !entry("/b") && !entry("/c"));
    ready(entry("/a"));ready(entry("/q"));
    cover_cache_pump();
    assert(uploads==1);
    cover_cache_pump();
    assert(uploads==2);
    cover_priority_begin();
    assert(cover_texture_for_key("different-id","/a",1)==&texture && requests==4);
    for (int i=0;i<20;i++) {
        char url[32];
        snprintf(url,sizeof(url),"/item-%d",i);
        cover_priority_begin();
        assert(cover_texture_for_key("a","/a",0)==&texture);
        cover_texture_for_key("id",url,1);
        ready(entry(url));
        cover_cache_pump();
    }
    assert(entry("/a")&& !entry("/item-0"));
    cover_priority_begin();
    cover_texture_for_key("fail","/failure",1);
    CoverCacheEntry *fail=entry("/failure");
    fail->ready=1;fail->failed=1;
    cover_cache_pump();
    int prior=requests;
    ticks=19999;
    cover_texture_for_key("fail","/failure",1);
    assert(requests==prior);
    ticks=20000;
    cover_texture_for_key("fail","/failure",1);
    assert(requests==prior+1);
    g_offline_mode=1;
    cover_texture_for_key("x","/not-requested",1);
    assert(requests==prior+1);
    puts("PASS: cover priority, worker budget, cancellation, one upload per pump, cache retention and retry cooldown");
}
`);
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe', [
    '-std=c11','-Wall','-Wextra','-Werror','-O2',
    'build/test_cover_priority.c','-o','build/test_cover_priority.exe'
], {stdio:'inherit'});
execFileSync('build/test_cover_priority.exe', [], {stdio:'inherit'});
