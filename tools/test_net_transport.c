#include "net.h"
#include <curl/curl.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static int cancel_soon(void *arg) {
    int *count = arg;
    return ++*count > 4;
}

int main(int argc, char **argv) {
    assert(argc == 5 && net_init() == 0);
    struct membuf buf={0};
    char url[384];
    snprintf(url,sizeof(url),"%s/auth",argv[1]);
    assert(net_get_bounded(url,"fixture-bearer",&buf,1024,2,3,NULL,NULL)==200);
    assert(!strcmp(buf.data,"authorized"));
    membuf_free(&buf);
    snprintf(url,sizeof(url),"%s/oversized",argv[1]);
    assert(net_get_bounded(url,NULL,&buf,1024,2,3,NULL,NULL)==-(long)CURLE_WRITE_ERROR);
    assert(buf.len<=1024);
    membuf_free(&buf);
    snprintf(url,sizeof(url),"%s/slow",argv[1]);
    int ticks=0;
    assert(net_get_bounded(url,NULL,&buf,1024,2,5,cancel_soon,&ticks)==-(long)CURLE_ABORTED_BY_CALLBACK);
    membuf_free(&buf);
    snprintf(url,sizeof(url),"%s/redirect",argv[1]);
    assert(net_get_bounded(url,"fixture-bearer",&buf,1024,2,3,NULL,NULL)==200);
    assert(!strcmp(buf.data,"no credential"));
    membuf_free(&buf);
    snprintf(url,sizeof(url),"%s/drop",argv[1]);
    assert(net_get_bounded(url,NULL,&buf,1024,2,3,NULL,NULL)<0);
    membuf_free(&buf);
    assert(net_get_bounded("file:///local-fixture",NULL,&buf,1024,2,3,NULL,NULL)<0);
    const char *tls_error = NULL;
    long tls_status = net_request_timeout(argv[2],"GET",NULL,NULL,&buf,&tls_error,2,3);
    if (tls_status != -(long)CURLE_PEER_FAILED_VERIFICATION)
        fprintf(stderr, "TLS fixture: %ld (%s)\n", tls_status, tls_error ? tls_error : "no error");
    assert(tls_status==-(long)CURLE_PEER_FAILED_VERIFICATION);
    membuf_free(&buf);
    FILE *cert = fopen(argv[4],"rb"), *ca = fopen(NET_CA_PATH,"ab");
    assert(cert && ca);
    int c;
    while ((c = fgetc(cert)) != EOF) assert(fputc(c,ca) == c);
    assert(!ferror(cert) && !fclose(cert) && !fclose(ca));
    assert(net_request_timeout(argv[3],"GET",NULL,NULL,&buf,NULL,2,3)==-(long)CURLE_PEER_FAILED_VERIFICATION);
    membuf_free(&buf);
    assert(net_request_timeout(argv[2],"GET",NULL,NULL,&buf,NULL,2,3)==200 && !strcmp(buf.data,"secure"));
    membuf_free(&buf);
    snprintf(url,sizeof(url),"%s/redirect",argv[2]);
    assert(net_request_timeout(url,"GET",NULL,NULL,&buf,NULL,2,3)==-(long)CURLE_UNSUPPORTED_PROTOCOL);
    membuf_free(&buf);
    net_exit();
    puts("PASS: bearer, response limit, cancel, drops, redirect scoping, trusted TLS, hostname check and HTTPS downgrade rejection");
    return 0;
}
