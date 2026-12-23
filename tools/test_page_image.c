#include "page_image.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void size_is(const unsigned char *p, size_t n, uint32_t w, uint32_t h) {
    uint32_t x, y;
    assert(page_image_size(p, n, &x, &y) && x == w && y == h);
}

int main(void) {
    const unsigned char png[] = "\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR\0\0\x06\x40\0\0\x10\0";
    const unsigned char gif[] = "GIF89a\x20\x03\x58\x02";
    const unsigned char webp[] = "RIFF\x1e\0\0\0WEBPVP8X\x0a\0\0\0\0\0\0\0\x1f\x03\0\x57\x02\0";
    const unsigned char jpeg[] = {0xff,0xd8,0xff,0xe0,0,2,0xff,0xc2,0,8,8,2,88,3,32,1};
    unsigned char bmp[54] = {'B','M'};
    bmp[14]=40; bmp[18]=32; bmp[19]=3; bmp[22]=0xa8; bmp[23]=0xfd; bmp[24]=bmp[25]=0xff;
    size_is(png,24,1600,4096);
    size_is(gif,10,800,600);
    size_is(webp,30,800,600);
    size_is(jpeg,sizeof(jpeg),800,600);
    size_is(bmp,sizeof(bmp),800,600);
    int w,h;
    assert(page_image_target(800,600,1600,16384,&w,&h) && w==800 && h==600);
    assert(page_image_target(1200,25000,1600,16384,&w,&h) && w>=620 && h>=13000 && (uint64_t)w*h <= 8u*1024u*1024u);
    assert(!page_image_target(1000000,1000000,1600,16384,&w,&h));
    assert(!page_image_target(0,1,1600,16384,&w,&h));
    unsigned x=123456789;
    unsigned char data[256];
    for (unsigned i=0;i<180000;i++) {
        for (size_t j=0;j<sizeof(data);j++) { x=x*1664525u+1013904223u; data[j]=(unsigned char)(x>>24); }
        size_t n=x%sizeof(data);
        const unsigned char *sample=i%3==0 ? png : i%3==1 ? jpeg : webp;
        size_t count=i%3==0 ? 24 : i%3==1 ? sizeof(jpeg) : 30;
        memcpy(data,sample,count);
        data[(x>>16)%count]^=(unsigned char)x;
        uint32_t ww,hh;
        if (page_image_size(data,n,&ww,&hh) && page_image_target(ww,hh,1600,16384,&w,&h)) {
            assert(w>0 && w<=1600 && h>0 && h<=16384 && (uint64_t)w*h<=8u*1024u*1024u);
        }
    }
    puts("PASS: image formats, webtoon limits, and 180000 mutated/truncated headers");
}
