#include "download_job.h"

int download_job_run(DownloadJob *job, DownloadPage write_page) {
    int consecutive_errors = 0;
    for (int c = 0; c < job->count && !SDL_AtomicGet(&job->cancel); c++) {
        DownloadChapter *chapter = &job->chapters[c];
        chapter->saved = 0;
        for (int page = 1; page <= chapter->pages && !SDL_AtomicGet(&job->cancel); page++) {
            int result = write_page(job, chapter, page);
            if (result == DOWNLOAD_RETRY && !SDL_AtomicGet(&job->cancel)) result = write_page(job, chapter, page);
            if (result == DOWNLOAD_SAVED) {
                chapter->saved++;
                consecutive_errors = 0;
                SDL_AtomicAdd(&job->saved, 1);
            } else {
                if (SDL_AtomicGet(&job->cancel)) break;
                consecutive_errors++;
                SDL_AtomicAdd(&job->failed, 1);
            }
            SDL_AtomicAdd(&job->done, 1);
            if (result == DOWNLOAD_STOP || consecutive_errors >= 3) return 0;
        }
    }
    return 0;
}
