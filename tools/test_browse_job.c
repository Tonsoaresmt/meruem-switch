#define _POSIX_C_SOURCE 200809L
#include "browse_job.h"
#include "net.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static atomic_int calls, live, peak, slow, cancelled_calls;
static void pause_ms(long ms) { struct timespec t = {ms / 1000, ms % 1000 * 1000000}; nanosleep(&t, NULL); }

void membuf_free(struct membuf *m) { free(m->data); m->data = NULL; m->len = 0; }
long net_get_bounded(const char *url, const char *bearer, struct membuf *out,
                     size_t limit, long ct, long tt, int (*cancel)(void *), void *arg) {
    (void)bearer; (void)limit; (void)ct; (void)tt;
    atomic_fetch_add(&calls,1);
    int count=atomic_fetch_add(&live,1)+1;
    int prev=atomic_load(&peak);
    while (count>prev && !atomic_compare_exchange_weak(&peak,&prev,count)) {}
    if (strstr(url,"SLOW")) {
        atomic_store(&slow,1);
        for (int i=0;i<2000;i++) {
            if (cancel(arg)) {
                atomic_fetch_add(&cancelled_calls,1);
                atomic_fetch_sub(&live,1);
                return -42;
            }
            pause_ms(1);
        }
    }
    atomic_fetch_sub(&live,1);
    if (strstr(url,"500")) return 500;
    const char *payload = "{\"series\":[{}, {}, {}, {}, {}, {}, {}, {}],\"totalPages\":14}";
    if (strstr(url,"chapters")) payload="{\"chapters\":[{\"id\":\"chapter\"}]}";
    if (strstr(url,"page=13") || strstr(url,"page=2")) payload="{\"series\":[{}],\"totalPages\":14}";
    if (strstr(url,"HTML")) payload="<html>not an API response</html>";
    if (strstr(url,"BAD")) payload="{\"series\":[]}trailing";
    out->data=strdup(payload);
    assert(out->data);
    out->len=strlen(out->data);
    return 200;
}

static BrowseResult get(BrowseJob *job) {
    BrowseResult out;
    for (int i=0;i<300;i++) {
        if (browse_poll(job,&out)) return out;
        pause_ms(1);
    }
    assert(0 && "queue failed to complete");
    return (BrowseResult){0};
}

int main(void) {
    BrowseJob job={0};
    BrowseRequest req={.kind=BROWSE_CATALOG,.discovery=1,.random=11};
    strcpy(req.base,"https://local.test/catalog?page=");
    browse_submit(&job,&req);
    BrowseResult result=get(&job);
    assert(result.page==12 && result.json && atomic_load(&calls)==2);
    cJSON_Delete(result.json);
    req.random=1;
    browse_submit(&job,&req);
    result=get(&job);
    assert(result.page==0 && result.json);
    cJSON_Delete(result.json);
    req.discovery=0; req.page=13;
    browse_submit(&job,&req);
    result=get(&job);
    assert(result.page==13 && cJSON_GetArraySize(cJSON_GetObjectItem(result.json,"series"))==1);
    cJSON_Delete(result.json);
    for (int i=0;i<32;i++) {
        atomic_store(&slow,0);
        strcpy(req.query,"&search=SLOW");
        browse_submit(&job,&req);
        for (int j=0;j<150 && !atomic_load(&slow);j++) pause_ms(1);
        assert(atomic_load(&slow));
        for (int n=0;n<1000;n++) {
            snprintf(req.query,sizeof(req.query),"&search=%d",n);
            browse_submit(&job,&req);
        }
        result=get(&job);
        assert(result.json && !strcmp(result.request.query,"&search=999"));
        assert(!browse_busy(&job) && atomic_load(&live)==0);
        cJSON_Delete(result.json);
    }
    assert(atomic_load(&cancelled_calls)==32 && atomic_load(&peak)==1);
    for (int i=0;i<3;i++) {
        strcpy(req.query,i==0 ? "&search=HTML" : i==1 ? "&search=BAD" : "&search=500");
        browse_submit(&job,&req);
        result=get(&job);
        assert(!result.json && !browse_busy(&job));
    }
    req.kind=BROWSE_CHAPTERS;
    strcpy(req.base,"https://local.test/chapters");
    browse_submit(&job,&req);
    result=get(&job);
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(result.json,"chapters"))==1);
    cJSON_Delete(result.json);
    req.kind=BROWSE_CATALOG;
    strcpy(req.query,"&search=SLOW");
    browse_submit(&job,&req);
    browse_close(&job);
    assert(!browse_busy(&job) && atomic_load(&live)==0);
    puts("PASS: discovery tail, sparse fallback, manual tail, 32000 superseded requests, malformed/HTML/500, chapters, cancellation and shutdown");
}
