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
    'continue_hide_selected', 'page_cache_apply_current'].map(extract).join('\n');
const code = `
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "store.h"
#define LIST_Y 76
#define ROW_H 74
#define FOOTER_H 58
#define FIXTURE STORE_SD_ROOT "/switch/Meruem"
#define DOWNLOADED FIXTURE "/offline/online/page1.jpg"
typedef struct { int x,y,w,h; const char *label; } Btn;
typedef struct { void *tex; unsigned lastUsed; } PageCacheEntry;
enum { READER_SRC_REMOTE, READER_SRC_OFFLINE, READER_SRC_LOCAL, READER_SRC_CBZ, READER_SRC_DOC };
static int portrait = 1;
static int contN, contSel, contScroll, g_offline_mode, g_reader_source, curPage = 7, pageTexPage, reader_pending_view_reset;
static int confirm, prompts, messages, docReady;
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
        int y = LIST_Y + (visible_rows()-1)*ROW_H;
        Btn b = btn_hide_continue(y);
        assert(b.x > 90 && b.x+b.w < LW() && b.y+b.h < LH()-FOOTER_H);
        assert(btn_hit(b,b.x,b.y) && !btn_hit(b,b.x-1,b.y) && !btn_hit(b,b.x,b.y+b.h));
    }
}
int main(int argc, char **argv) {
    assert(argc == 2);
    assert(mkdir(STORE_SD_ROOT,0777)==0 || file_exists(STORE_SD_ROOT));
    store_init();
    if (!strcmp(argv[1],"hide")) {
        store_record("online",7,"series","Volume","#1","https://example.test/pages/","",25);
        store_record("pdf",12,"series","Livro","#2","doc:" FIXTURE "/book.pdf","",50);
        store_set_doc_scale("pdf",3);
        store_set_series_offline("series",2);
        assert(!mkdir(FIXTURE "/offline",0777));
        assert(!mkdir(FIXTURE "/offline/online",0777));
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
        verify_offline_and_progress();
    } else if (!strcmp(argv[1],"resume")) {
        verify_offline_and_progress();
        load_continue();
        assert(contN==0);
        curPage=store_get_progress("online");
        g_reader_source=READER_SRC_OFFLINE;
        g_offline_mode=1;
        assert(!page_cache_apply_current());
        load_continue();
        assert(contN==0);
        cache.tex=&cache;
        assert(page_cache_apply_current() && pageTexPage==7);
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
        store_continue_restore("../local/Volume:2");
    }
    return 0;
}
`;
assert.match(source, /if \(ok\) \{\s*store_continue_restore\(curBookId\);/);
assert.match(source, /if \(btn_hit\(btn_hide_continue\(LIST_Y \+ row \* ROW_H\), lx, ly\)\) continue_hide_selected\(idx\);/);
assert.match(source, /else if \(b == JOY_MINUS\) continue_hide_selected\(contSel\);/);
assert.match(source, /static void load_offline_manager\(void\) \{\s*char ids\[60\]\[96\];\s*int n = store_recent\(ids, 60\);/);
mkdirSync('build', {recursive: true});
const fixture = basename(mkdtempSync('build/continue-test-'));
writeFileSync('build/continue_test_config.h', `#define STORE_SD_ROOT "build/${fixture}/sd"\n`);
writeFileSync('build/test_continue.c', code);
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe', [
    '-std=c11', '-Wall', '-Wextra', '-Werror', '-Iinclude', '-include', 'build/continue_test_config.h',
    'source/cJSON.c', 'source/store.c', 'build/test_continue.c', '-lm', '-o', 'build/test_continue.exe'
], {stdio: 'inherit'});
for (const stage of ['hide', 'resume', 'verify']) {
    execFileSync('build/test_continue.exe', [stage], {stdio: 'inherit'});
}
console.log('PASS: cancel, SD error, hide, restart, offline visibility, failed open, resume and unchanged progress/download');
