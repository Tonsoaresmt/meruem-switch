#pragma once
#include <SDL.h>

typedef struct {
    char base[512], bookId[96], label[96];
    int pages, saved;
} DownloadChapter;

typedef struct {
    DownloadChapter *chapters;
    int count, total, whole_series;
    char token[512];
    char series[96], title[256], cover[640];
    SDL_Thread *thread;
    SDL_atomic_t cancel, done, saved, failed, error, ready;
} DownloadJob;

enum download_result { DOWNLOAD_FAILED, DOWNLOAD_SAVED, DOWNLOAD_STOP, DOWNLOAD_RETRY };
typedef int (*DownloadPage)(DownloadJob *job, const DownloadChapter *chapter, int page);

int download_job_run(DownloadJob *job, DownloadPage write_page);
