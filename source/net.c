// net.c - implementacao da camada de HTTP (libcurl).
#include "net.h"
#include "cacert_bin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <sys/stat.h>
#include <curl/curl.h>
#include <SDL.h>

// User-Agent de navegador: o Cloudflare do servidor bloqueia UAs "de bot".
// TODO: trocar por "Meruem-Switch/x" + regra de allowlist no Cloudflare.
#define USER_AGENT "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 " \
                   "(KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36"

void membuf_free(struct membuf *m) {
    if (!m) return;
    free(m->data);
    m->data = NULL;
    m->len = 0;
}

struct response_sink {
    struct membuf *out;
    size_t limit;
    size_t capacity;
    int (*cancel)(void *);
    void *userdata;
};

static size_t write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    struct response_sink *sink = userdata;
    struct membuf *m = sink->out;
    if (size && nmemb > SIZE_MAX / size) return 0;
    size_t add = size * nmemb;
    if (m->len > sink->limit || add > sink->limit - m->len) return 0;
    size_t needed = m->len + add + 1;
    if (needed > sink->capacity) {
        size_t capacity = sink->capacity ? sink->capacity * 2 : 4096;
        if (capacity > sink->limit + 1) capacity = sink->limit + 1;
        if (capacity < needed) capacity = needed;
        char *np = realloc(m->data, capacity);
        if (!np) return 0;
        m->data = np;
        sink->capacity = capacity;
    }
    memcpy(m->data + m->len, ptr, add);
    m->len += add;
    m->data[m->len] = '\0';
    return add;
}

static size_t file_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    FILE *f = (FILE *)userdata;
    if (size && nmemb > SIZE_MAX / size) return 0;
    return fwrite(ptr, 1, size * nmemb, f);
}

#ifndef NET_CA_PATH
#define NET_CA_PATH "sdmc:/switch/Meruem/.meruem-ca.pem"
#endif
// libcurl nao suporta compartilhar o pool de conexoes entre workers.
static CURLSH *g_share = NULL;
static SDL_mutex *g_share_mtx[CURL_LOCK_DATA_LAST];
static int g_ca_ready;

static void share_lock(CURL *h, curl_lock_data data, curl_lock_access acc, void *u) {
    (void)h; (void)acc; (void)u;
    if ((int)data >= 0 && data < CURL_LOCK_DATA_LAST && g_share_mtx[data]) SDL_LockMutex(g_share_mtx[data]);
}
static void share_unlock(CURL *h, curl_lock_data data, void *u) {
    (void)h; (void)u;
    if ((int)data >= 0 && data < CURL_LOCK_DATA_LAST && g_share_mtx[data]) SDL_UnlockMutex(g_share_mtx[data]);
}

int net_init(void) {
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != 0) return -1;
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/Meruem", 0777);
    FILE *ca = fopen(NET_CA_PATH, "wb");
    g_ca_ready = 0;
    if (ca) {
        int written = fwrite(cacert_bin, 1, cacert_bin_size, ca) == cacert_bin_size;
        g_ca_ready = fclose(ca) == 0 && written;
    }
    int locks_ok = 1;
    for (int i = 0; i < CURL_LOCK_DATA_LAST; i++) {
        g_share_mtx[i] = SDL_CreateMutex();
        if (!g_share_mtx[i]) locks_ok = 0;
    }
    g_share = locks_ok ? curl_share_init() : NULL;
    if (g_share) {
        curl_share_setopt(g_share, CURLSHOPT_LOCKFUNC, share_lock);
        curl_share_setopt(g_share, CURLSHOPT_UNLOCKFUNC, share_unlock);
        curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
        curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
    }
    return 0;
}

void net_exit(void) {
    if (g_share) { curl_share_cleanup(g_share); g_share = NULL; }
    for (int i = 0; i < CURL_LOCK_DATA_LAST; i++) {
        if (g_share_mtx[i]) { SDL_DestroyMutex(g_share_mtx[i]); g_share_mtx[i] = NULL; }
    }
    curl_global_cleanup();
}

static void net_apply_shared(CURL *curl) {
    if (g_share) curl_easy_setopt(curl, CURLOPT_SHARE, g_share);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);   // mantem a conexao viva
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
}

static int configure_transport(CURL *curl, const char *url, const char **err) {
    int https = url && strncasecmp(url, "https://", 8) == 0;
    if (!https && (!url || strncasecmp(url, "http://", 7) != 0)) {
        if (err) *err = "URL HTTP invalida";
        return CURLE_UNSUPPORTED_PROTOCOL;
    }
    if (https && !g_ca_ready) {
        if (err) *err = "Certificados HTTPS indisponiveis no SD";
        return CURLE_SSL_CACERT_BADFILE;
    }
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, https ? (long)CURLPROTO_HTTPS : (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    if (g_ca_ready) curl_easy_setopt(curl, CURLOPT_CAINFO, NET_CA_PATH);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    return 0;
}

static int transfer_tick(void *arg, curl_off_t total, curl_off_t now, curl_off_t up, curl_off_t sent) {
    struct response_sink *sink = arg;
    (void)total; (void)now; (void)up; (void)sent;
    return sink->cancel && sink->cancel(sink->userdata);
}

static long request_bounded(const char *url, const char *method,
                         const char *body, const char *bearer,
                         struct membuf *out, const char **err,
                         long connect_timeout, long total_timeout, size_t limit,
                         int (*cancel)(void *), void *userdata) {
    if (err) *err = NULL;
    if (!out || !limit || limit > 64u * 1024u * 1024u) return -(long)CURLE_BAD_FUNCTION_ARGUMENT;
    if (cancel && cancel(userdata)) return -(long)CURLE_ABORTED_BY_CALLBACK;

    CURL *curl = curl_easy_init();
    if (!curl) { if (err) *err = "curl_easy_init falhou"; return -1; }
    int transport = configure_transport(curl, url, err);
    if (transport) { curl_easy_cleanup(curl); return -transport; }
    struct response_sink sink = { out, limit, 0, cancel, userdata };

    // Sem "Accept" fixo: assim o mesmo helper serve para JSON e para imagens.
    struct curl_slist *headers = NULL;
    if (body) {
        headers = curl_slist_append(headers, "Content-Type: application/json");
        if (!headers) { curl_easy_cleanup(curl); return -(long)CURLE_OUT_OF_MEMORY; }
    }
    if (bearer && bearer[0]) {
        curl_easy_setopt(curl, CURLOPT_HTTPAUTH, (long)CURLAUTH_BEARER);
        curl_easy_setopt(curl, CURLOPT_XOAUTH2_BEARER, bearer);
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, connect_timeout);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, total_timeout);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    if (cancel) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, transfer_tick);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &sink);
    }
    net_apply_shared(curl);

    if (method && strcmp(method, "POST") == 0) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body ? body : "");
    }

    CURLcode res = curl_easy_perform(curl);
    long code;
    if (res != CURLE_OK) {
        if (err) *err = curl_easy_strerror(res);
        code = -(long)res;
    } else {
        code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return code;
}

long net_request_timeout(const char *url, const char *method,
                         const char *body, const char *bearer,
                         struct membuf *out, const char **err,
                         long connect_timeout, long total_timeout) {
    return request_bounded(url, method, body, bearer, out, err, connect_timeout, total_timeout,
                           64u * 1024u * 1024u, NULL, NULL);
}

long net_get_bounded(const char *url, const char *bearer, struct membuf *out,
                     size_t limit, long connect_timeout, long total_timeout,
                     int (*cancel)(void *), void *userdata) {
    return request_bounded(url, "GET", NULL, bearer, out, NULL, connect_timeout, total_timeout,
                           limit, cancel, userdata);
}

long net_request(const char *url, const char *method,
                 const char *body, const char *bearer,
                 struct membuf *out, const char **err) {
    return net_request_timeout(url, method, body, bearer, out, err, 15L, 45L);
}

long net_download_file_timeout(const char *url, const char *bearer,
                               const char *path, const char **err,
                               long connect_timeout, long total_timeout) {
    CURL *curl;
    CURLcode res;
    FILE *f;
    long code = -1;

    if (err) *err = NULL;
    if (!path) {
        if (err) *err = "path invalido";
        return -1;
    }

    curl = curl_easy_init();
    if (!curl) {
        if (err) *err = "curl_easy_init falhou";
        return -1;
    }
    int transport = configure_transport(curl, url, err);
    if (transport) { curl_easy_cleanup(curl); return -transport; }
    f = fopen(path, "wb");
    if (!f) {
        curl_easy_cleanup(curl);
        if (err) *err = "fopen falhou";
        return -(long)CURLE_WRITE_ERROR;
    }

    if (bearer && bearer[0]) {
        curl_easy_setopt(curl, CURLOPT_HTTPAUTH, (long)CURLAUTH_BEARER);
        curl_easy_setopt(curl, CURLOPT_XOAUTH2_BEARER, bearer);
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, connect_timeout);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, total_timeout);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 256L * 1024L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, f);
    net_apply_shared(curl);

    res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        if (err) *err = curl_easy_strerror(res);
        code = -(long)res;
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    }

    curl_easy_cleanup(curl);
    if (fclose(f) != 0 && code == 200) {
        if (err) *err = "fclose falhou";
        code = -(long)CURLE_WRITE_ERROR;
    }

    if (code != 200) remove(path);
    return code;
}

long net_download_file(const char *url, const char *bearer,
                       const char *path, const char **err) {
    return net_download_file_timeout(url, bearer, path, err, 15L, 180L);
}

void net_urlencode(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!in || !in[0]) return;
    char *enc = curl_easy_escape(NULL, in, 0);
    if (enc) {
        snprintf(out, cap, "%s", enc);
        curl_free(enc);
    }
}
