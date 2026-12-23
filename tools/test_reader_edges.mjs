import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {mkdirSync,readFileSync,writeFileSync} from 'node:fs';

const source = readFileSync('source/main.c','utf8');
function extract(name) {
    const match = new RegExp(`^static [^;{\\n]+\\b${name}\\([^;{}]*\\)\\s*\\{[\\s\\S]*?^}`, 'm').exec(source);
    assert(match,name);
    return match[0];
}
const functions = ['reader_has_next_chapter','reader_start_next_prompt','reader_mark_visible','reader_tick'];
mkdirSync('build',{recursive:true});
writeFileSync('build/test_reader_edges.c',`
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef struct {const char *id,*pageBase;} cJSON;
enum {SC_READER,SC_CATALOG};
enum {READER_SRC_DOC,READER_SRC_LOCAL,READER_SRC_CBZ,READER_SRC_REMOTE,READER_SRC_OFFLINE};
#define NEXT_CHAPTER_MS 5000
static cJSON items[]={{"first","/first/"},{"second","/second/"}};
static cJSON *g_ser=items;
static void *pageTex=items;
static int g_reader_source=READER_SRC_REMOTE,g_offline_mode,curChapIndex,chapCount=2;
static int curPage=1,pageCount=1,pageTexPage=1,g_doc_failed_page,screen=SC_READER;
static int fingerDown,tall,atEnd,started,highest,advanced;
static unsigned next_prompt_started,next_prompt_cancelled,now=10;
static struct {int active;} readerTouches[2];
static const char *curBookId="first";
static cJSON *chap_at_raw(int raw) { return &items[raw]; }
static const char *json_str(cJSON *entry,const char *key,const char *fallback) {
    const char *value=!strcmp(key,"id") ? entry->id : entry->pageBase;
    return value ? value : fallback;
}
static int webtoon_at_page_end(void) {return !tall || atEnd;}
static float webtoon_current_limit(void) {return tall ? 30 : -1;}
static unsigned SDL_GetTicks(void) {return now;}
static void store_mark_page_shown(const char *id,int page,int total) {
    assert(id&&page<=total);if (page>highest) highest=page;started=1;
}
static void store_mark_reading_started(const char *id) {assert(id);started=1;}
static void page_cache_pump(int visible) {(void)visible;}
static int page_cache_apply_current(void) {return 1;}
static void page_cache_prefetch_around(void) {}
static void reader_open_next_chapter_now(void) {advanced++;next_prompt_started=0;}
${functions.map(extract).join('\n')}
int main(void) {
    assert(reader_has_next_chapter());
    items[1].id="";
    assert(!reader_has_next_chapter());
    items[1].id="second";items[1].pageBase="";
    assert(!reader_has_next_chapter());
    items[1].pageBase="/second/";
    g_reader_source=READER_SRC_OFFLINE;
    assert(!reader_has_next_chapter());
    g_reader_source=READER_SRC_REMOTE;g_offline_mode=1;
    assert(!reader_has_next_chapter());g_offline_mode=0;
    tall=1;
    reader_mark_visible();
    assert(started && highest==0);
    reader_tick();assert(!next_prompt_started && highest==0);
    atEnd=1;readerTouches[0].active=1;
    reader_tick();assert(!next_prompt_started && highest==1);
    readerTouches[0].active=0;
    reader_tick();assert(next_prompt_started==now && !advanced);
    readerTouches[1].active=1;now+=NEXT_CHAPTER_MS+1;
    reader_tick();assert(!advanced && next_prompt_started==now);
    readerTouches[1].active=0;
    reader_tick();assert(!advanced);
    atEnd=0;reader_tick();assert(!next_prompt_started);
    atEnd=1;reader_tick();assert(next_prompt_started==now);
    now+=NEXT_CHAPTER_MS;
    reader_tick();assert(advanced==1);
    next_prompt_cancelled=1;highest=0;
    reader_tick();assert(highest==1 && advanced==1 && !next_prompt_started);
    pageTexPage=0;highest=0;
    reader_tick();assert(highest==0);
    puts("PASS: unavailable next chapter, offline isolation, one-strip completion, touch deferral and stale texture");
}
`);
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe',[
    '-std=c11','-O2','-Wall','-Wextra','-Werror','build/test_reader_edges.c','-o','build/test_reader_edges.exe'
],{stdio:'inherit'});
execFileSync('build/test_reader_edges.exe',[],{stdio:'inherit'});
