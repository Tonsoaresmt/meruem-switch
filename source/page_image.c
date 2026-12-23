#include "page_image.h"
#include <string.h>

static uint32_t le(const unsigned char *p, int n) {
    uint32_t v = 0;
    while (n) v = (v << 8) | p[--n];
    return v;
}

static uint32_t be(const unsigned char *p, int n) {
    uint32_t v = 0;
    while (n--) v = (v << 8) | *p++;
    return v;
}

int page_image_size(const unsigned char *p, size_t n, uint32_t *w, uint32_t *h) {
    if (!w || !h) return 0;
    *w = *h = 0;
    if (!p || n < 10) return 0;
    if (n >= 24 && !memcmp(p, "\x89PNG\r\n\x1a\n", 8) && !memcmp(p+12, "IHDR", 4) && be(p+8,4)==13) {
        *w = be(p+16,4); *h = be(p+20,4);
    } else if (!memcmp(p, "GIF87a", 6) || !memcmp(p, "GIF89a", 6)) {
        *w = le(p+6,2); *h = le(p+8,2);
    } else if (n >= 26 && !memcmp(p, "BM", 2)) {
        uint32_t dib = le(p+14,4);
        if (dib == 12) { *w = le(p+18,2); *h = le(p+20,2); }
        else if (dib >= 40 && dib <= n - 14) {
            *w = le(p+18,4); *h = le(p+22,4);
            if (*h > 0x80000000u) *h = 0u - *h;
        }
    } else if (n >= 25 && !memcmp(p, "RIFF", 4) && !memcmp(p+8, "WEBP", 4)) {
        if (n >= 30 && !memcmp(p+12,"VP8X",4) && le(p+16,4)>=10) {
            *w = 1 + le(p+24,3); *h = 1 + le(p+27,3);
        } else if (n >= 30 && !memcmp(p+12,"VP8 ",4) && le(p+16,4)>=10 &&
                   !memcmp(p+23,"\x9d\x01\x2a",3)) {
            *w = le(p+26,2)&0x3fff; *h = le(p+28,2)&0x3fff;
        } else if (!memcmp(p+12,"VP8L",4) && le(p+16,4)>=5 && p[20]==0x2f) {
            uint32_t d = le(p+21,4);
            *w = 1 + (d & 0x3fff); *h = 1 + ((d >> 14) & 0x3fff);
        }
    } else if (p[0]==0xff && p[1]==0xd8) {
        size_t i = 2;
        while (i < n && p[i++] == 0xff) {
            while (i < n && p[i] == 0xff) i++;
            if (i >= n) break;
            unsigned marker = p[i++];
            if (marker == 0xd9 || marker == 0xda) break;
            if (marker == 1 || (marker >= 0xd0 && marker <= 0xd7)) continue;
            if (n-i < 2) break;
            uint32_t size = be(p+i,2);
            if (size < 2 || size > n-i) break;
            if ((marker >= 0xc0 && marker <= 0xcf) && marker != 0xc4 && marker != 0xc8 && marker != 0xcc) {
                if (size >= 8) { *h = be(p+i+3,2); *w = be(p+i+5,2); }
                break;
            }
            i += size;
        }
    }
    return *w && *h;
}

int page_image_target(uint32_t w, uint32_t h, int max_width, int max_height, int *dw, int *dh) {
    if (!w || !h || w > 32768 || h > 65535 || (uint64_t)w*h > 40u*1024u*1024u ||
        max_width < 1 || max_height < 1 || !dw || !dh) return 0;
    double scale = 1;
    if (w > (uint32_t)max_width) scale = (double)max_width / w;
    if (h * scale > max_height) scale = (double)max_height / h;
    if (w * h * scale * scale > 8u*1024u*1024u) {
        // Preserve the aspect ratio without depending on the GPU allocation limit.
        double lo = 0, hi = scale;
        for (int i = 0; i < 24; i++) {
            double mid = (lo + hi) / 2;
            if (w * h * mid * mid > 8u*1024u*1024u) hi = mid;
            else lo = mid;
        }
        scale = lo;
    }
    *dw = (int)(w * scale); *dh = (int)(h * scale);
    if (*dw < 1) *dw = 1;
    if (*dh < 1) *dh = 1;
    return 1;
}
