import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {mkdirSync, readFileSync, writeFileSync} from 'node:fs';

const source = readFileSync('source/main.c', 'utf8');
function extract(name) {
    const match = source.match(new RegExp(`^static [^\\n]+\\b${name}\\([^\\n]*\\) \\{(?:[^\\n]*}\\r?$|[\\s\\S]*?^})`, 'm'));
    assert(match, name);
    return match[0];
}

const types = ['ReaderSource', 'PageError'].map((name) =>
    source.match(new RegExp(`typedef enum \\{[^}]+} ${name};`))[0]).join('\n');
const code = `
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#define CURLE_WRITE_ERROR 23
${types}
typedef struct { void *thread; void *tex; PageError failed; int skipOffline; int retrying; } PageCacheEntry;
typedef struct { int x,y,w,h; const char *label; } Btn;
static ReaderSource g_reader_source;
static int curPage = 7, g_offline_mode, g_doc_failed_page, pageTexPage, requests, requestedPage, startThread = 1;
static int width = 720, height = 1280;
static void *pageTex;
static PageCacheEntry entries[2];
static int LW(void) { return width; }
static int LH(void) { return height; }
static PageCacheEntry *page_cache_current(void) { return &entries[0]; }
static void page_cache_request(int page) {
    requests++;
    requestedPage = page;
    assert(!entries[0].thread && !entries[0].failed);
    if (startThread) entries[0].thread = &entries[0];
    else entries[0].failed = PAGE_ERROR_OTHER;
}
${['btn_page_retry', 'page_http_error', 'page_cache_current_failed', 'reader_can_retry_page',
    'reader_retry_page', 'page_error_title'].map(extract).join('\n')}
int main(void) {
    assert(!strcmp(page_error_title(page_http_error(500)), "Servidor indisponivel"));
    assert(page_http_error(502) == PAGE_ERROR_SERVER && page_http_error(503) == PAGE_ERROR_SERVER);
    assert(page_http_error(504) == PAGE_ERROR_SERVER && page_http_error(-28) == PAGE_ERROR_CONNECTION);
    assert(page_http_error(401) == PAGE_ERROR_ACCESS && page_http_error(403) == PAGE_ERROR_ACCESS);
    assert(page_http_error(404) == PAGE_ERROR_MISSING && page_http_error(429) == PAGE_ERROR_LIMIT);
    assert(page_http_error(200) == PAGE_ERROR_IMAGE && page_http_error(-23) == PAGE_ERROR_OTHER);
    entries[1].tex = &entries[1];
    entries[0].failed = PAGE_ERROR_SERVER;
    assert(reader_retry_page() && requests == 1 && requestedPage == 7 && curPage == 7);
    assert(!reader_can_retry_page());
    assert(reader_retry_page() && requests == 1 && entries[1].tex == &entries[1]);
    entries[0].thread = NULL;
    entries[0].retrying = 0;
    entries[0].failed = PAGE_ERROR_SAVED_IMAGE;
    assert(reader_retry_page() && requests == 2 && entries[0].skipOffline);
    entries[0].thread = NULL;
    entries[0].retrying = 0;
    entries[0].failed = PAGE_ERROR_SERVER;
    g_offline_mode = 1;
    assert(!reader_retry_page() && requests == 2);
    g_offline_mode = 0;
    g_reader_source = READER_SRC_LOCAL;
    assert(!reader_retry_page() && requests == 2);
    g_reader_source = READER_SRC_DOC;
    g_doc_failed_page = 1;
    assert(!reader_retry_page() && requests == 2);
    g_reader_source = READER_SRC_REMOTE;
    startThread = 0;
    assert(reader_retry_page() && reader_can_retry_page() && requests == 3);
    pageTex = &entries[0];
    pageTexPage = curPage;
    assert(!reader_retry_page() && requests == 3);
    for (int i = 0; i < 2; ++i) {
        Btn b = btn_page_retry();
        assert(b.x > 0 && b.x + b.w < width && b.y > 58 && b.y + b.h < height);
        assert(b.y >= height/2 && b.y + b.h < height/2 + 106);
        width = 1280; height = 720;
    }
    puts("PASS: error status, same page retry, repeated A, neighbor cache, corrupt SD fallback, offline, thread failure, portrait/landscape");
}
`;
assert.match(source, /btn_hit\(btn_page_retry\(\), lx, ly\) && reader_retry_page\(\)/);
assert.match(source, /b == JOY_A && reader_retry_page\(\)/);
assert.match(source, /if \(canRetry\) btn_draw\(btn_page_retry\(\)\)/);
mkdirSync('build', {recursive: true});
writeFileSync('build/test_reader_retry.c', code);
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe',
    ['-std=c11', '-Wall', '-Wextra', '-Werror', 'build/test_reader_retry.c', '-o', 'build/test_reader_retry.exe'], {stdio: 'inherit'});
execFileSync('build/test_reader_retry.exe', [], {stdio: 'inherit'});
