import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {mkdirSync, readFileSync, writeFileSync} from 'node:fs';

const source = readFileSync('source/main.c', 'utf8');
function extract(name) {
    const match = new RegExp(`^static [^;{\\n]+\\b${name}\\([^;{}]*\\)\\s*\\{[\\s\\S]*?^}`, 'm').exec(source);
    assert(match,name);
    return match[0];
}
const names = ['start_offline_download','queue_offline_download','start_pending_download','download_control',
    'tick_download_job','discard_pending_downloads','wait_download_cancel','offline_queue_present','download_is_queued'];
mkdirSync('build',{recursive:true});
writeFileSync('build/test_download_queue.c',`
#include "download_job.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
enum {SC_OFFLINE};
typedef int PageError;
static DownloadJob downloadJob,downloadPaused,downloadPending[2];
static int downloadPendingCount,downloadDiscardCurrent,g_offline_mode,offlineRefreshPending;
static const char *g_token="fixture-a";
static char curSeriesId[96]="Series",curSeriesTitle[256],curSeriesCover[640],downloadStatus[160];
static int persisted, invalidated;
static int offline_job_worker(void *arg) {
    DownloadJob *job=arg;
    if (!strcmp(job->chapters[0].bookId,"a") && !job->whole_series) {
        job->chapters[0].saved=1;
        SDL_AtomicSet(&job->saved,1);
    } else {
        job->chapters[0].saved=job->total;
        SDL_AtomicSet(&job->saved,job->total);
    }
    SDL_AtomicSet(&job->ready,1);
    return 0;
}
static void offline_count_invalidate(const char *id) {assert(id[0]);invalidated++;}
static void page_cache_invalidate_saved_failure(const char *id) {assert(id[0]);}
static int store_get_series_offline(const char *id) {(void)id;return 0;}
static void store_set_series_offline(const char *id,int state) {assert(id[0]&&(state==1||state==2));}
static const char *page_error_title(PageError e) {(void)e;return "falha simulada";}
static void store_register_download(const char *id,const char *s,const char *t,const char *l,const char *b,const char *c,int p) {
    (void)t;(void)l;(void)b;(void)c;assert(id[0] && s[0] && p>0);persisted++;
}
static void store_flush(void) {}
static void chap_download_status_changed(void) {}
${names.map(extract).join('\n')}
static DownloadChapter *make(const char *id) {
    DownloadChapter *c=calloc(1,sizeof(*c));
    assert(c);
    snprintf(c->bookId,sizeof(c->bookId),"%s",id);c->pages=3;
    return c;
}
static void join_and_finish(void) {
    assert(downloadJob.thread && downloadJob.chapters);
    SDL_WaitThread(downloadJob.thread,NULL);
    downloadJob.thread=NULL;
    assert(tick_download_job(0));
}
int main(void) {
    assert(queue_offline_download(make("a"),1,3,0));
    assert(queue_offline_download(make("b"),1,3,1));
    assert(queue_offline_download(make("c"),1,3,1));
    DownloadChapter *extra=make("d");
    assert(!queue_offline_download(extra,1,3,1));
    free(extra);
    assert(offline_queue_present() && download_is_queued("a") && download_is_queued("c") && !download_is_queued("d"));
    download_control();
    assert(SDL_AtomicGet(&downloadJob.cancel));
    join_and_finish();
    assert(downloadPaused.chapters && !downloadJob.thread && downloadPendingCount==2 && persisted==1);
    g_offline_mode=1;
    download_control();
    assert(!downloadJob.thread && downloadPaused.chapters);
    g_offline_mode=0;
    downloadPaused.whole_series=1;
    download_control();
    assert(downloadJob.thread && !downloadPaused.chapters && !strcmp(downloadJob.token,"fixture-a"));
    join_and_finish();
    assert(downloadPendingCount==1 && !strcmp(downloadJob.chapters[0].bookId,"b"));
    join_and_finish();
    assert(downloadPendingCount==0 && !strcmp(downloadJob.chapters[0].bookId,"c"));
    wait_download_cancel();
    assert(!offline_queue_present() && !download_is_queued("c"));
    assert(invalidated==4 && persisted==4 && offlineRefreshPending);
    puts("PASS: queue boundary, pause, offline resume rejection, FIFO handoff, and session cleanup");
}
`);
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe',[
    '-std=c11','-Wall','-Wextra','-Werror','-O2','-pthread','-Iinclude','-Itools/host-stubs',
    'build/test_download_queue.c','-o','build/test_download_queue.exe'
],{stdio:'inherit'});
execFileSync('build/test_download_queue.exe',[],{stdio:'inherit'});
