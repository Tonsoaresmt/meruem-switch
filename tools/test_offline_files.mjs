import assert from 'node:assert/strict';
import {execFileSync, spawn} from 'node:child_process';
import {once} from 'node:events';
import {mkdirSync, mkdtempSync, readFileSync, writeFileSync} from 'node:fs';
import {createServer} from 'node:http';

const source = readFileSync('source/main.c','utf8');
function extract(name) {
    const match = new RegExp(`^static [^;{\\n]+\\b${name}\\([^;{}]*\\)\\s*\\{[\\s\\S]*?^}`, 'm').exec(source);
    assert(match,name);
    return match[0];
}
const scripts = ['page_http_error','read_file_bytes','offline_job_cancelled','download_one_page'];
const compiler = 'C:/devkitPro/msys2/usr/bin/';
mkdirSync('build',{recursive:true});
const dir = mkdtempSync('build/offline-fixture-').replaceAll('\\','/');
writeFileSync(`${dir}/config.h`,`#define NET_CA_PATH "${dir}/ca.pem"\n`);
writeFileSync(`${dir}/test.c`,`
#define _DEFAULT_SOURCE
#include "net.h"
#include "download_job.h"
#include <curl/curl.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#define PAGE_TRANSFER_LIMIT 32768
${source.match(/typedef enum \{[^}]+} PageError;/)[0]}
static const char *root;
static int fail_dir, cancel_after_decode;
static void offline_page_path(const char *id,int page,char *out,size_t cap) {
    snprintf(out,cap,"%s/%s-%d.img",root,id,page);
}
static int offline_ensure_dirs(const char *id) { (void)id; return !fail_dir; }
static int download_image_is_readable(DownloadJob *job,const unsigned char *data,size_t n) {
    if (cancel_after_decode) SDL_AtomicSet(&job->cancel,1);
    return n==12 && data && !memcmp(data,"fixture-page",12);
}
${scripts.map(extract).join('\n')}
static void seed(const char *path,const char *value) {
    FILE *f=fopen(path,"wb");assert(f);
    assert(fputs(value,f)>=0 && !fclose(f));
}
static void verify(const char *path,const char *expected) {
    unsigned char *contents=NULL;
    size_t n=0;
    assert(read_file_bytes(path,&contents,&n));
    assert(n==strlen(expected) && !memcmp(contents,expected,n));
    free(contents);
}
static void prepare(DownloadJob *job,DownloadChapter *ch,const char *base,const char *key) {
    memset(job,0,sizeof(*job));
    snprintf(ch->base,sizeof(ch->base),"%s/%s/",base,key);
    snprintf(ch->bookId,sizeof(ch->bookId),"%s",key);
    strcpy(job->token,"fixture");
}
int main(int argc,char **argv) {
    assert(argc==3 && net_init()==0);
    root=argv[1];
    DownloadJob job;
    DownloadChapter ch={.pages=1};
    char path[320], tmp[328];
    const char *ids[]={"valid","repair","invalid","drop","deny","sd-failure","cancel","mkdir-failure"};
    for (int i=0;i<8;i++) {
        prepare(&job,&ch,argv[2],ids[i]);
        offline_page_path(ch.bookId,1,path,sizeof(path));
        snprintf(tmp,sizeof(tmp),"%s.part",path);
        if (i==0) seed(path,"fixture-page");
        if (i==1 || i==2) seed(path,"corrupt");
        if (i==5) assert(!mkdir(tmp,0700));
        if (i==6) cancel_after_decode=1;
        if (i==7) {cancel_after_decode=0; fail_dir=1;}
        int result=download_one_page(&job,&ch,1);
        if (i<2) {assert(result==DOWNLOAD_SAVED);verify(path,"fixture-page");}
        if (i==2) {assert(result==DOWNLOAD_FAILED);verify(path,"corrupt");}
        if (i==3) assert(result==DOWNLOAD_RETRY);
        if (i>=4) assert(result==DOWNLOAD_STOP);
        if (i==4) assert(SDL_AtomicGet(&job.error)==PAGE_ERROR_ACCESS);
        if (i==5 || i==7) assert(SDL_AtomicGet(&job.error)==PAGE_ERROR_STORAGE);
        if (i>=3) assert(stat(path,&(struct stat){0})!=0);
        if (i!=5) assert(stat(tmp,&(struct stat){0})!=0);
    }
    net_exit();
    puts("PASS: real HTTP and SD fixture: reuse, repair, invalid data, truncation, rejection, write failure and cancellation");
}
`);
execFileSync(compiler+'gcc.exe',['-std=gnu11','-Wall','-Wextra','-Werror','-O2','-pthread',
    '-Iinclude','-Itools/host-stubs','-IC:/devkitPro/portlibs/switch/include','-include',`${dir}/config.h`,
    'source/net.c',`${dir}/test.c`,compiler+'msys-curl-4.dll','-o',`${dir}/offline.exe`],{stdio:'inherit'});

const urls=[];
const server=createServer((req,res)=>{
    urls.push(req.url);
    if (req.headers.authorization!=='Bearer fixture' || req.url==='/deny/1') {
        res.writeHead(403);res.end();
    } else if (req.url==='/invalid/1') res.end('invalid-data');
    else if (req.url==='/drop/1') {
        res.writeHead(200,{'Content-Length':'900'});res.write('too short');
        setImmediate(()=>req.socket.destroy());
    } else res.end('fixture-page');
});
try {
    server.listen(0,'127.0.0.1');
    await once(server,'listening');
    const proc=spawn(`${dir}/offline.exe`,[dir,`http://127.0.0.1:${server.address().port}`],{
        stdio:'inherit',env:{...process.env,NO_PROXY:'*'}
    });
    const [code]=await once(proc,'close');
    assert.equal(code,0);
    assert.deepEqual(urls,['/repair/1','/invalid/1','/drop/1','/deny/1','/sd-failure/1','/cancel/1']);
} finally {
    server.closeAllConnections();
    server.close();
}
