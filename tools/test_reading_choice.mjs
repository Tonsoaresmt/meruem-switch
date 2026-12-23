import {execFileSync} from 'node:child_process';
import {mkdirSync} from 'node:fs';

mkdirSync('build', {recursive:true});
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe', [
    '-std=c11','-O2','-Wall','-Wextra','-Werror','-Iinclude',
    'source/reading_choice.c','tools/test_reading_choice.c','-o','build/test_reading_choice.exe'
], {stdio:'inherit'});
execFileSync('build/test_reading_choice.exe', [], {stdio:'inherit'});
