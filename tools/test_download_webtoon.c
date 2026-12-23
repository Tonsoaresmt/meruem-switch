#include "download_job.h"
#include "webtoon_scroll.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int mode, calls, stored[4][101], attempts[4][101];
static int write_page(DownloadJob *job, const DownloadChapter *chapter, int page) {
    int chapter_index=(int)(chapter-job->chapters);
    calls++;
    if (stored[chapter_index][page]) return DOWNLOAD_SAVED;
    ++attempts[chapter_index][page];
    if (mode==1 && page==4) return DOWNLOAD_RETRY;
    if (mode==2 && page==5) {SDL_AtomicSet(&job->cancel,1); return DOWNLOAD_STOP;}
    if (mode==3) return DOWNLOAD_FAILED;
    if (mode==4) return DOWNLOAD_STOP;
    stored[chapter_index][page]=1;
    if (mode==5) SDL_AtomicSet(&job->cancel,1);
    return DOWNLOAD_SAVED;
}

static void reset(DownloadJob *job, DownloadChapter *chapters, int mode_value) {
    memset(job,0,sizeof(*job));
    job->chapters=chapters;job->count=4;job->total=400;
    mode=mode_value;calls=0;
}

int main(void) {
    DownloadJob job;
    DownloadChapter chapters[4]={{.pages=100},{.pages=100},{.pages=100},{.pages=100}};
    reset(&job,chapters,1);
    download_job_run(&job,write_page);
    assert(calls==404 && SDL_AtomicGet(&job.done)==400 && SDL_AtomicGet(&job.saved)==396);
    assert(SDL_AtomicGet(&job.failed)==4 && attempts[0][4]==2);
    reset(&job,chapters,0);
    download_job_run(&job,write_page);
    assert(SDL_AtomicGet(&job.saved)==400 && attempts[0][4]==3 && attempts[0][5]==1);
    memset(stored,0,sizeof(stored));
    reset(&job,chapters,2);
    download_job_run(&job,write_page);
    assert(calls==5 && SDL_AtomicGet(&job.saved)==4 && !SDL_AtomicGet(&job.failed));
    assert(!stored[0][5]);
    memset(stored,0,sizeof(stored));
    reset(&job,chapters,3);
    download_job_run(&job,write_page);
    assert(calls==3 && SDL_AtomicGet(&job.failed)==3);
    reset(&job,chapters,4);
    download_job_run(&job,write_page);
    assert(calls==1 && SDL_AtomicGet(&job.failed)==1);
    reset(&job,chapters,5);
    download_job_run(&job,write_page);
    assert(calls==1 && stored[0][1] && chapters[0].saved==1);
    assert(SDL_AtomicGet(&job.saved)==1 && SDL_AtomicGet(&job.done)==1 && !SDL_AtomicGet(&job.failed));

    float pan=100, limit=webtoon_limit(500,300);
    assert(limit==100 && webtoon_limit(250,300)==0);
    assert(webtoon_step(&pan,-210,limit,160,150)==0 && pan==-110);
    assert(webtoon_step(&pan,-160,limit,160,150)==1 && pan==290);
    assert(webtoon_step(&pan,30,160,100,150)==-1 && pan==-240);
    pan=-100;
    assert(webtoon_step(&pan,-100,limit,-1,150)==0 && pan==-100);
    assert(webtoon_step(&pan,40,limit,-1,150)==0 && pan==-60);
    for (int i=0;i<100000;i++) {
        float here=(float)(i%1400+1), there=(float)(i%917+1);
        float half=(float)(i%740+150), current=0;
        float delta=(float)(i%4001-2000);
        int dir=webtoon_step(&current,delta,here,there,half);
        assert(dir>=-1 && dir<=1);
        float bound=dir ? there+half : here+half;
        assert(current>=-bound && current<=bound);
        current=0;
        assert(!webtoon_step(&current,delta,here,-1,half));
        assert(current>=-here && current<=here);
    }
    puts("PASS: resume without re-fetch, transient faults, cancel, stop, webtoon seam both directions and unready neighbor");
}
