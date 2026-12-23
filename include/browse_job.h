#pragma once
#include <SDL.h>
#include "cJSON.h"

enum browse_kind { BROWSE_CATALOG, BROWSE_FAVORITES, BROWSE_CHAPTERS, BROWSE_FAVORITE_STATE };

typedef struct {
    enum browse_kind kind;
    int area, page, discovery, random;
    char base[480], token[1024], query[300], id[96];
} BrowseRequest;

typedef struct {
    BrowseRequest request;
    cJSON *json;
    int page;
} BrowseResult;

typedef struct {
    SDL_Thread *thread;
    SDL_atomic_t cancel, ready;
    int queued, discard;
    BrowseRequest pending;
    BrowseResult result;
} BrowseJob;

void browse_submit(BrowseJob *job, const BrowseRequest *request);
void browse_cancel(BrowseJob *job);
int browse_poll(BrowseJob *job, BrowseResult *out);
int browse_busy(BrowseJob *job);
void browse_close(BrowseJob *job);
