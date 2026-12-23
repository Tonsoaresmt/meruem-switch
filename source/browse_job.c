#include "browse_job.h"
#include "net.h"
#include <stdio.h>
#include <string.h>

#define DISCOVERY_MIN_SERIES 8

static int cancelled(void *arg) {
    return SDL_AtomicGet(&((BrowseJob *)arg)->cancel);
}

static int series_count(const cJSON *root) {
    return cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(root, "series"));
}

static int total_pages(const cJSON *root) {
    const cJSON *total = cJSON_GetObjectItemCaseSensitive(root, "totalPages");
    return cJSON_IsNumber(total) && total->valueint > 0 ? total->valueint : 1;
}

static cJSON *fetch(BrowseJob *job, int page) {
    const BrowseRequest *req = &job->result.request;
    char url[820];
    int n = strlen(req->base);
    if (req->kind == BROWSE_CATALOG || req->kind == BROWSE_FAVORITES)
        n = snprintf(url, sizeof(url), "%s%d%s", req->base, page, req->query);
    else
        n = snprintf(url, sizeof(url), "%s", req->base);
    if (n <= 0 || (size_t)n >= sizeof(url)) return NULL;
    struct membuf buf = {0};
    long code = net_get_bounded(url, req->token, &buf, 8u * 1024u * 1024u, 5, 12, cancelled, job);
    cJSON *root = code == 200 && buf.data && !cancelled(job) ?
        cJSON_ParseWithLengthOpts(buf.data, buf.len + 1, NULL, 1) : NULL;
    membuf_free(&buf);
    const char *array = req->kind == BROWSE_CHAPTERS ? "chapters" :
        req->kind == BROWSE_FAVORITE_STATE ? "items" : "series";
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, array);
    int paged = req->kind == BROWSE_CATALOG || req->kind == BROWSE_FAVORITES;
    if (!cJSON_IsArray(items) || (paged && cJSON_GetArraySize(items) > 80)) {
        cJSON_Delete(root);
        return NULL;
    }
    return root;
}

static int browse_worker(void *arg) {
    BrowseJob *job = arg;
    BrowseResult *result = &job->result;
    const BrowseRequest *req = &result->request;
    int page = req->page;
    cJSON *root = fetch(job, page);
    if (req->kind == BROWSE_CATALOG && !req->query[0] && !cancelled(job)) {
        if (page > 0 && (!root || (req->discovery &&
            (page >= total_pages(root) - 1 || series_count(root) < DISCOVERY_MIN_SERIES)))) {
            cJSON *first = fetch(job, 0);
            if (first && (!root || series_count(first) >= series_count(root))) {
                cJSON_Delete(root);
                root = first;
                page = 0;
            } else cJSON_Delete(first);
        } else if (page == 0 && root && req->discovery && total_pages(root) > 2) {
            int candidate = 1 + req->random % (total_pages(root) - 2);
            cJSON *other = fetch(job, candidate);
            if (other && candidate < total_pages(other) - 1 &&
                (series_count(other) >= DISCOVERY_MIN_SERIES || series_count(other) > series_count(root))) {
                cJSON_Delete(root);
                root = other;
                page = candidate;
            } else cJSON_Delete(other);
        }
    }
    result->json = root;
    result->page = page;
    SDL_AtomicSet(&job->ready, 1);
    return 0;
}

static void start_pending(BrowseJob *job) {
    job->result = (BrowseResult){ .request = job->pending, .page = job->pending.page };
    memset(&job->pending, 0, sizeof(job->pending));
    job->queued = job->discard = 0;
    SDL_AtomicSet(&job->cancel, 0);
    SDL_AtomicSet(&job->ready, 0);
    job->thread = SDL_CreateThread(browse_worker, "browse", job);
    if (!job->thread) SDL_AtomicSet(&job->ready, 1);
}

void browse_cancel(BrowseJob *job) {
    job->queued = 0;
    job->discard = 1;
    memset(&job->pending, 0, sizeof(job->pending));
    SDL_AtomicSet(&job->cancel, 1);
}

void browse_submit(BrowseJob *job, const BrowseRequest *request) {
    browse_cancel(job);
    job->pending = *request;
    job->queued = 1;
    if (!job->thread && !SDL_AtomicGet(&job->ready)) start_pending(job);
}

int browse_poll(BrowseJob *job, BrowseResult *out) {
    if (!SDL_AtomicGet(&job->ready)) return 0;
    if (job->thread) SDL_WaitThread(job->thread, NULL);
    job->thread = NULL;
    SDL_AtomicSet(&job->ready, 0);
    int deliver = !job->discard;
    if (deliver) *out = job->result;
    else cJSON_Delete(job->result.json);
    memset(&job->result, 0, sizeof(job->result));
    if (job->queued) start_pending(job);
    return deliver;
}

int browse_busy(BrowseJob *job) {
    return job->queued || (!job->discard && (job->thread || SDL_AtomicGet(&job->ready)));
}

void browse_close(BrowseJob *job) {
    browse_cancel(job);
    if (job->thread) SDL_WaitThread(job->thread, NULL);
    cJSON_Delete(job->result.json);
    memset(job, 0, sizeof(*job));
}
