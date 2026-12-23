import assert from 'node:assert/strict';
import {execFileSync, spawn} from 'node:child_process';
import {mkdirSync, mkdtempSync, readFileSync, writeFileSync} from 'node:fs';
import {createServer as http} from 'node:http';
import {createServer as https} from 'node:https';
import {once} from 'node:events';

mkdirSync('build', {recursive:true});
const dir=mkdtempSync('build/net-fixture-').replaceAll('\\','/');
const tool='C:/devkitPro/msys2/usr/bin/';
const ca=readFileSync('data/cacert.bin');
writeFileSync(`${dir}/cacert_bin.h`, `static const unsigned char cacert_bin[]={${ca.join(',')}};\nstatic const unsigned cacert_bin_size=sizeof(cacert_bin);\n`);
writeFileSync(`${dir}/config.h`,`#define NET_CA_PATH "${dir}/ca.pem"\n`);
execFileSync(tool+'openssl.exe',['req','-x509','-newkey','rsa:2048','-noenc','-days','1','-subj','/CN=localhost',
    '-addext','subjectAltName=DNS:localhost','-keyout',`${dir}/fixture.key`,'-out',`${dir}/fixture.crt`],{stdio:'pipe'});
execFileSync(tool+'gcc.exe',['-std=gnu11','-Wall','-Wextra','-Werror','-O2','-pthread',`-I${dir}`,
    '-Itools/host-stubs','-Iinclude','-IC:/devkitPro/portlibs/switch/include','-include',`${dir}/config.h`,
    'source/net.c','tools/test_net_transport.c',tool+'msys-curl-4.dll','-o',`${dir}/transport.exe`],{stdio:'inherit'});

const receiver=http((req,res)=>res.end(req.headers.authorization ? 'credential leaked' : 'no credential'));
const server=http((req,res)=>{
    if(req.url==='/auth') { res.statusCode=req.headers.authorization==='Bearer fixture-bearer'?200:401; res.end('authorized'); }
    else if(req.url==='/oversized') res.end(Buffer.alloc(1025,7));
    else if(req.url==='/slow') { res.write('start'); }
    else if(req.url==='/drop') {res.writeHead(200,{'Content-Length':'500'});res.write('only part');setImmediate(()=>req.socket.destroy());}
    else {res.writeHead(302,{Location:`http://localhost:${receiver.address().port}/`});res.end();}
});
const tls=https({key:readFileSync(`${dir}/fixture.key`),cert:readFileSync(`${dir}/fixture.crt`)},(req,res)=>{
    if (req.url==='/redirect') res.writeHead(302,{Location:`http://127.0.0.1:${receiver.address().port}/`});
    res.end('secure');
});
const servers=[receiver,server,tls];
try {
    await Promise.all(servers.map(s=>{s.listen(0,'127.0.0.1');return once(s,'listening');}));
    const proc=spawn(`${dir}/transport.exe`,[`http://127.0.0.1:${server.address().port}`,
        `https://localhost:${tls.address().port}`, `https://127.0.0.1:${tls.address().port}`,
        `${dir}/fixture.crt`],{stdio:'inherit',env:{...process.env,NO_PROXY:'*'}});
    const [exit]=await once(proc,'exit');
    assert.equal(exit,0);
} finally {
    for (const s of servers) {s.closeAllConnections(); s.close();}
}
