import {execFileSync} from 'node:child_process';
import {mkdirSync} from 'node:fs';
mkdirSync('build', {recursive: true});
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe', [
    '-std=c11','-Wall','-Wextra','-Werror','-O2','-pthread',
    '-Itools/host-stubs','-Iinclude','source/cJSON.c','source/browse_job.c',
    'tools/test_browse_job.c','-lm','-o','build/test_browse_job.exe'
], {stdio:'inherit'});
execFileSync('build/test_browse_job.exe', [], {stdio:'inherit'});
