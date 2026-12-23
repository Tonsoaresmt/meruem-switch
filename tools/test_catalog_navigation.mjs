import {execFileSync} from 'node:child_process';
import {mkdirSync} from 'node:fs';

mkdirSync('build', {recursive: true});
execFileSync('C:/devkitPro/msys2/usr/bin/gcc.exe', [
    '-std=c11', '-Wall', '-Wextra', '-Werror', '-O2', '-Iinclude',
    'source/cJSON.c', 'source/catalog_view.c', 'source/catalog_cache.c',
    'tools/test_catalog_navigation.c', '-lm', '-o', 'build/test_catalog_navigation.exe'
], {stdio:'inherit'});
execFileSync('build/test_catalog_navigation.exe', [], {stdio:'inherit'});
