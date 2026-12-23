import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {mkdirSync, mkdtempSync, readFileSync, writeFileSync} from 'node:fs';
import {basename} from 'node:path';

const source = readFileSync('source/main.c', 'utf8');
function extract(name) {
    const match = source.match(new RegExp(`^static [^\\n]+\\b${name}\\([^\\n]*\\) \\{(?:[^\\n]*}\\r?$|[\\s\\S]*?^})`, 'm'));
    assert(match, name);
    return match[0];
}
const functions = ['visible_rows', 'btn_hide_continue', 'btn_hit', 'load_continue',
    'continue_hide_selected', 'page_cache_apply_current', 'reader_parse_page', 'catalog_list_bottom',
    'catalog_visible_rows', 'grid_cols', 'grid_gap', 'grid_card_w', 'grid_cover_h', 'grid_cell_h',
    'catalog_view_top', 'catalog_view', 'btn_refresh_list', 'btn_refresh_catalog', 'offline_file_page',
    'offline_page_name_size', 'offline_count_pages_scan', 'offline_chapter_size',
    'leave_sd_area'].map(extract).join('\n');
const code = `
#define _DEFAULT_SOURCE
#include <assert.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "store.h"
#include "catalog_view.h"
#define LIST_Y 76
#define ROW_H 74
#define FOOTER_H 58
#define CAT_STATUS_H 48
#define FIXTURE STORE_SD_ROOT "/switch/Meruem"
#define DOWNLOADED FIXTURE "/offline/online/page1.jpg"
typedef struct { int x,y,w,h; const char *label; } Btn;
typedef struct { void *tex; unsigned lastUsed; } PageCacheEntry;
enum { READER_SRC_REMOTE, READER_SRC_OFFLINE, READER_SRC_LOCAL, READER_SRC_CBZ, READER_SRC_DOC };
typedef enum { SC_SERIES, SC_CONTINUE, SC_LOCAL, SC_OFFLINE } Screen;
enum { AREA_MANGA, AREA_COMICS, AREA_BOOKS, AREA_DOWNLOADED, AREA_LOCAL, AREA_COUNT };
static Screen screen;
static int catalogShownArea, hidden[AREA_COUNT], switched = -1;
static char g_search[64];
static const char *g_token;
static int portrait = 1;
static int contN, contSel, contScroll, catCount, catViewMode, g_portrait, g_offline_mode, g_reader_source, curPage = 7, pageTexPage, reader_pending_view_reset;
static int confirm, prompts, messages, docReady;
static int pageCount = 25;
static char contIds[60][96];
static const char *curBookId = "online";
static void *pageTex;
static PageCacheEntry cache;
static int LH(void) { return portrait ? 1280 : 720; }
static int LW(void) { return portrait ? 720 : 1280; }
static int path_is_dir(const char *p) { struct stat s; return !stat(p,&s) && S_ISDIR(s.st_mode); }
static int file_exists(const char *p) { struct stat s; return !stat(p,&s); }
static int is_cbz_base(const char *s) { return !strncmp(s,"cbz:",4); }
static int is_doc_base(const char *s) { return !strncmp(s,"doc:",4); }
static int is_local_base(const char *s) { return !strncmp(s,"local:",6); }
static int is_local_id(const char *s) { return !strncmp(s,"local:",6); }
static int area_user_visible(int area) { return !hidden[area]; }
static int area_is_online(int area) { return area >= AREA_MANGA && area <= AREA_BOOKS; }
static void switch_area_to(int area) { switched=area; screen=SC_SERIES; }
static void offline_chapter_dir(const char *id, char *out, size_t cap) { snprintf(out,cap,FIXTURE "/offline/%s",id); }
static const char fixture_page[] = FIXTURE "/offline/online/0001.img";
static void touch_fixture(const char *name) { FILE *f=fopen(name,"wb"); assert(f && fputc('I',f)=='I' && !fclose(f)); }
static int offline_count_pages(const char *s, int pages) { (void)pages; return !strcmp(s,"online") && file_exists(DOWNLOADED); }
static int apps_prompt(const char *title,const char *label,const char *body,const char *action) {
    assert(strstr(title,"Continuar lendo") && strstr(body,"downloads"));
    assert(label[0] && !strcmp(action,"Remover da lista")); prompts++; return confirm;
}
static void message_screen(const char *a,const char *b) { (void)a;(void)b;messages++; }
static int doc_render_current_page(void) { return docReady; }
static PageCacheEntry *page_cache_current(void) { return &cache; }
static unsigned SDL_GetTicks(void) { return 1; }
static void reader_reset_view(void) {}
static void reader_start_next_prompt(void) {}
static void reader_mark_visible(void) { store_mark_page_shown(curBookId,curPage,pageCount); }
${functions}
static int find_id(const char *id) {
    for (int i = 0; i < contN; i++) if (!strcmp(contIds[i], id)) return i;
    return -1;
}
static void verify_offline_and_progress(void) {
    char ids[60][96], title[100], base[100];
    int page, pages, found = 0;
    assert(store_get_progress("online") == 7);
    assert(store_get_doc_scale("pdf", 1) == 3);
    assert(store_get_progress("pdf") == 12);
    assert(store_entry("online",NULL,0,title,sizeof(title),NULL,0,base,sizeof(base),NULL,0,&page,&pages));
    assert(!strcmp(title,"Volume") && !strcmp(base,"https://example.test/pages/") && page == 7 && pages == 25);
    int n = store_recent(ids,60);
    for (int i=0;i<n;i++) if (!strcmp(ids[i],"online")) found++;
    assert(found==1 && store_get_series_offline("series")==2);
    FILE *f=fopen(DOWNLOADED,"rb"); assert(f && fgetc(f)=='U' && fclose(f)==0);
}
static void verify_layout(void) {
    for (portrait = 0; portrait < 2; portrait++) {
        g_portrait = portrait;
        int y = LIST_Y + (visible_rows()-1)*ROW_H;
        Btn b = btn_hide_continue(y);
        assert(b.x > 90 && b.x+b.w < LW() && b.y+b.h < LH()-FOOTER_H);
        assert(btn_hit(b,b.x,b.y) && !btn_hit(b,b.x-1,b.y) && !btn_hit(b,b.x,b.y+b.h));
        catCount = 24;
        b = btn_refresh_catalog();
        assert(b.y >= catalog_list_bottom() && b.y+b.h < LH()-FOOTER_H);
        assert(b.x+b.w < LW() && catalog_visible_rows() > 0 && LIST_Y+catalog_visible_rows()*ROW_H <= b.y);
        CatalogView view = catalog_view();
        assert(catalog_view_top()+view.height <= b.y && view.row_height == grid_cell_h());
    }
}
static void verify_sd_back(void) {
    screen=SC_LOCAL; g_token="fixture"; catalogShownArea=AREA_BOOKS;
    strcpy(g_search,"livros no SD");
    leave_sd_area(SC_SERIES);
    assert(!g_search[0] && screen==SC_SERIES && switched==AREA_BOOKS);
    hidden[AREA_BOOKS]=1; screen=SC_OFFLINE;
    leave_sd_area(SC_SERIES);
    assert(screen==SC_SERIES && switched==AREA_MANGA);
    switched=-1; g_offline_mode=1; screen=SC_LOCAL;
    leave_sd_area(SC_SERIES);
    assert(screen==SC_CONTINUE && switched==-1);
    g_offline_mode=0; catalogShownArea=-1; screen=SC_LOCAL;
    leave_sd_area(SC_SERIES);
    assert(screen==SC_CONTINUE && switched==-1);
}
int main(int argc, char **argv) {
    assert(argc == 2);
    assert(reader_parse_page("0",99)==0 && reader_parse_page("01",99)==1);
    assert(reader_parse_page("10x",99)==0 && reader_parse_page("-1",99)==0);
    assert(reader_parse_page("2147483647",2147483647)==2147483647);
    assert(reader_parse_page("2147483648",2147483647)==0 && reader_parse_page("999999999999999",80)==0);
    assert(mkdir(STORE_SD_ROOT,0777)==0 || file_exists(STORE_SD_ROOT));
    store_init();
    verify_sd_back();
    if (!strcmp(argv[1],"hide")) {
        for (int i=1;i<10001;i++) store_record("online",i,"series","Volume","#1","https://example.test/pages/","",10000);
        assert(store_get_progress("online")==10000 && !file_exists(FIXTURE "/progress.json"));
        assert(store_get_verified_page("online",NULL,NULL)==0);
        store_record("online",7,"series","Volume","#1","https://example.test/pages/","",25);
        store_record("pdf",12,"series","Livro","#2","doc:" FIXTURE "/book.pdf","",50);
        store_mark_page_shown("pdf",12,50);
        store_set_doc_scale("pdf",3);
        store_set_series_offline("series",2);
        assert(!mkdir(FIXTURE "/offline",0777));
        assert(!mkdir(FIXTURE "/offline/online",0777));
        touch_fixture(fixture_page);
        touch_fixture(FIXTURE "/offline/online/10000.img");
        touch_fixture(FIXTURE "/offline/online/00001.img");
        touch_fixture(FIXTURE "/offline/online/0034.img.part");
        touch_fixture(FIXTURE "/offline/online/2147483647.img");
        touch_fixture(FIXTURE "/offline/online/2147483648.img");
        FILE *empty = fopen(FIXTURE "/offline/online/0003.img","wb");
        assert(empty && !fclose(empty));
        assert(!mkdir(FIXTURE "/offline/online/0002.img",0777));
        assert(offline_count_pages_scan("online",1)==1);
        assert(offline_count_pages_scan("online",INT_MAX)==3);
        assert(offline_chapter_size("online",INT_MAX)==3);
        assert(offline_count_pages_scan("missing",INT_MAX)==0);
        FILE *f=fopen(DOWNLOADED,"wb"); assert(f && fputc('U',f)=='U' && !fclose(f));
        f=fopen(FIXTURE "/book.pdf","wb"); assert(f && !fclose(f));
        verify_layout();
        load_continue();
        assert(contN==2);
        int row=find_id("online");
        continue_hide_selected(-1);
        continue_hide_selected(contN);
        assert(!prompts);
        continue_hide_selected(row);
        assert(prompts==1 && find_id("online")>=0);
        confirm=1;
        assert(!mkdir(FIXTURE "/continue_hidden",0777));
        assert(!mkdir(FIXTURE "/continue_hidden/6f6e6c696e65",0777));
        continue_hide_selected(row);
        assert(messages==1 && contN==2);
        assert(!remove(FIXTURE "/continue_hidden/6f6e6c696e65"));
        continue_hide_selected(row);
        assert(contN==1 && find_id("online")==-1 && contSel==0 && contScroll==0);
        continue_hide_selected(find_id("pdf"));
        assert(contN==0 && contSel==0 && contScroll==0);
        assert(!store_continue_hide("missing"));
        assert(store_set_bookmark("online",5,25));
        assert(store_set_bookmark("pdf",11,50));
        assert(!store_set_bookmark("pdf",51,50));
        assert(store_set_bookmark("pdf",10,50));
        verify_offline_and_progress();
        assert(!mkdir(FIXTURE "/progress.json.tmp",0777));
        store_record("online",8,"series","Volume","#1","https://example.test/pages/","",25);
        store_flush();
        assert(store_get_progress("online")==8);
        assert(!remove(FIXTURE "/progress.json.tmp"));
        store_record("online",7,"series","Volume","#1","https://example.test/pages/","",25);
        store_flush();
        assert(!rename(FIXTURE "/progress.json",FIXTURE "/progress.json.bak"));
        assert(!rename(FIXTURE "/bookmarks/706466",FIXTURE "/bookmarks/706466.bak"));
    } else if (!strcmp(argv[1],"resume")) {
        verify_offline_and_progress();
        int total;
        assert(store_get_bookmark("online",&total)==5 && total==25);
        assert(store_get_bookmark("pdf",&total)==10 && total==50);
        assert(store_get_verified_page("pdf",&total,NULL)==12 && total==50);
        assert(store_set_bookmark("pdf",10,50));
        assert(!file_exists(FIXTURE "/bookmarks/706466.bak"));
        assert(store_set_bookmark("online",0,0) && store_get_bookmark("online",NULL)==0);
        load_continue();
        assert(contN==0);
        curPage=store_get_progress("online");
        g_reader_source=READER_SRC_OFFLINE;
        g_offline_mode=1;
        assert(!page_cache_apply_current());
        assert(store_get_verified_page("online",NULL,NULL)==0);
        load_continue();
        assert(contN==0);
        cache.tex=&cache;
        assert(page_cache_apply_current() && pageTexPage==7);
        assert(store_get_verified_page("online",NULL,NULL)==7);
        load_continue();
        assert(contN==1 && find_id("online")>=0 && find_id("pdf")==-1);
        verify_offline_and_progress();
        g_offline_mode=0;
        store_continue_restore("pdf");
        load_continue();
        assert(contN==2);
        assert(store_continue_hide("online"));
        store_continue_restore("online");
        load_continue();
        assert(contN==2);
    } else {
        verify_offline_and_progress();
        load_continue();
        assert(contN==2 && find_id("online")>=0 && find_id("pdf")>=0);
        char ids[1][96];
        int raw = store_recent(ids,1);
        assert(raw==1 && store_continue_hide(ids[0]));
        char second[1][96];
        assert(store_continue_recent(second,1)==1 && strcmp(ids[0],second[0]));
        store_record("../local/Volume:2",1,"local","Teste de nome","#1","local:example","",5);
        assert(store_continue_hide("../local/Volume:2"));
        assert(store_set_bookmark("../local/Volume:2",2,5));
        assert(store_get_bookmark("../local/Volume:2",NULL)==2);
        store_continue_restore("../local/Volume:2");
        for (int i=0;i<180;i++) {
            char id[24];
            snprintf(id,sizeof(id),"download-%d",i);
            store_register_download(id,"queue","Série fixture","Capitulo","https://test.invalid/paginas/","",40);
        }
        int count=0, downloads=0;
        StoreRecent *history=store_recent_snapshot(&count,0);
        for(int i=0;i<count;i++) if (!strncmp(history[i].id,"download-",9)) downloads++;
        free(history);
        assert(downloads==180);
        history=store_recent_snapshot(&count,1);
        for(int i=0;i<count;i++) assert(strncmp(history[i].id,"download-",9));
        free(history);
        store_record("download-10",1,"queue","Fixture","Capitulo","https://test.invalid/paginas/","",40);
        history=store_recent_snapshot(&count,1);
        for(int i=0;i<count;i++) assert(strcmp(history[i].id,"download-10"));
        free(history);
        store_mark_page_shown("download-10",1,40);
        history=store_recent_snapshot(&count,1);
        int found=0;
        for(int i=0;i<count;i++) if (!strcmp(history[i].id,"download-10")) found++;
        free(history);
        assert(found==1 && store_get_verified_page("download-10",NULL,NULL)==1);
        store_register_download("long-single","queue","Fixture","Capitulo","https://test.invalid/paginas/","",1);
        assert(!store_has_started_reading("long-single"));
        store_mark_reading_started("long-single");
        assert(store_has_started_reading("long-single") && store_get_verified_page("long-single",NULL,NULL)==0);
        store_mark_page_shown("long-single",1,1);
        assert(store_has_started_reading("long-single") && store_get_verified_page("long-single",NULL,NULL)==1);
    }
    store_flush();
    return 0;
}
`;
assert.match(source, /if \(ok\) \{\s*store_continue_restore\(curBookId\);/);
assert.match(source, /if \(btn_hit\(btn_hide_continue\(LIST_Y \+ row \* ROW_H\), lx, ly\)\) continue_hide_selected\(idx\);/);
assert.match(source, /else if \(b == JOY_MINUS\) continue_hide_selected\(contSel\);/);
assert.match(source, /StoreRecent \*entries = store_recent_snapshot\(&n, 0\);/);
mkdirSync('build', {recursive: true});
const fixture = basename(mkdtempSync('build/continue-test-'));
writeFileSync('build/continue_test_config.h', `#define STORE_SD_ROOT "build/${fixture}/sd"\n`);
writeFileSync('build/test_continue.c', code);
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe', [
    '-std=c11', '-Wall', '-Wextra', '-Werror', '-Iinclude', '-include', 'build/continue_test_config.h',
    'source/cJSON.c', 'source/store.c', 'source/catalog_view.c', 'build/test_continue.c', '-lm', '-o', 'build/test_continue.exe'
], {stdio: 'inherit'});
for (const stage of ['hide', 'resume', 'verify']) {
    execFileSync('build/test_continue.exe', [stage], {stdio: 'inherit'});
}
console.log('PASS: layout, SD failure and recovery, 10000 batched page saves, hide/resume offline, bookmarks and page bounds');
