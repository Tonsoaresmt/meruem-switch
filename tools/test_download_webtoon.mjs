import {execFileSync} from 'node:child_process';
import {mkdirSync} from 'node:fs';

mkdirSync('build',{recursive:true});
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe',[
    '-std=c11','-Wall','-Wextra','-Werror','-O2','-pthread','-Iinclude','-Itools/host-stubs',
    'source/download_job.c','source/webtoon_scroll.c','tools/test_download_webtoon.c','-o','build/test_download_webtoon.exe'
],{stdio:'inherit'});
execFileSync('build/test_download_webtoon.exe',[],{stdio:'inherit'});
