// Offline proof for the Sugarat Live launcher cover. Compile the kit's actual
// reader with RAM in place of flash. No installation or device I/O.
import { readFileSync, writeFileSync, mkdtempSync } from 'node:fs';
import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { execFileSync } from 'node:child_process';
import { strict as assert } from 'node:assert';
import { inflateSync, crc32 } from 'node:zlib';

const root='firmware/components/sdgoods_launcher/';
const read=p=>readFileSync(p,'utf8');
const path='artwork/LumaVoice.cover.raw';
const blob=readFileSync(path);
const image=readFileSync(process.argv[2] || 'firmware/build/LumaVoice.bin');
assert.equal(image[0],0xe9);
assert.equal(image.readUInt16LE(12),9);
const str=(s,k,n)=>s.toString('ascii',k,k+n).split('\0')[0];
const project=str(image,80,32);
assert.equal(project,'LumaVoice');
assert.equal(str(blob,24,40),project);
assert.equal(str(image,48,32),read('firmware/version.txt').trim());
// The visible brand changes without creating a new app or credential store.
assert.ok(image.includes('Sugarat Live\0'), 'missing display name');
assert.ok(image.includes('CN=Sugarat Live Setup\0'), 'wrong pairing certificate label');
assert.ok(image.includes('luma_voice\0'), 'missing original settings namespace');
assert.ok(image.includes(read('firmware/main/key_setup.html')), 'stale pairing page');
assert.equal(blob.length,52336);
assert.equal(blob.readUInt32LE(20),crc32(blob.subarray(64)));
const png=readFileSync('artwork/Luma-icon.png');
assert.equal(png.readUInt32BE(16),132);
assert.equal(png.readUInt32BE(20),132);
assert.equal(png.toString('ascii',37,41),'IDAT');
const pixels=inflateSync(png.subarray(41,41+png.readUInt32BE(33)));
assert.equal(pixels.length,132*529);
let coverage=0;
for(let i=0;i<132*132;i++) {
    const at=529*Math.floor(i/132), byte=1+at+(i%132)*4;
    assert.equal(pixels[at],0);
    const [r,g,b,a]=pixels.subarray(byte,byte+4);
    assert.equal(blob.readUInt16BE(64+i*2),((r>>3)<<11)|((g>>2)<<5)|(b>>3));
    assert.equal(blob[64+132*132*2+i],a);
    const distance=Math.hypot(i%132-65.5,Math.floor(i/132)-65.5);
    if(distance<65) assert.equal(a,255);
    if(distance>67) assert.equal(a,0);
    coverage+=a/255;
}
assert(Math.abs(coverage-Math.PI*66**2)<8);
const kit=read(root+'src/slot_cover.c');
const defs=[read(root+'include/sdgoods_slot_cover.h'),read(root+'include/sdgoods_launcher.h')]
    .join('\n').match(/^#define SDGOODS_SLOT_(COVER_\w+|APPID_MAX)\s+.+$/gm).join('\n');
const slice=(first,last)=>{
    const a=kit.indexOf(first),b=last?kit.indexOf(last,a):kit.length;
    assert(a>=0 && b>a);
    return kit.slice(a,b);
};
const impl=slice('static const char *TAG','esp_err_t sdgoods_slot_cover_adopt')+
           slice('esp_err_t sdgoods_slot_cover_load(');
const temp=mkdtempSync(join(tmpdir(),'luma-cover-'));
const src=join(temp,'reader.c'),exe=join(temp,'reader');
writeFileSync(src, [
    '#include <assert.h>','#include <stdint.h>','#include <stdlib.h>','#include <string.h>',
    '#include <stdio.h>','#include <zlib.h>', defs,
    '#define ESP_LOGI(...) ((void)0)','#define ESP_LOGW(...) ((void)0)','#define ESP_LOGE(...) ((void)0)',
    '#define heap_caps_malloc(size, caps) malloc(size)','#define heap_caps_free free',
    '#define esp_rom_crc32_le crc32',
    'typedef int esp_err_t;',
    'enum { ESP_OK, ESP_ERR_INVALID_ARG, ESP_ERR_NOT_FOUND, ESP_ERR_NO_MEM };',
    'typedef struct { unsigned size; } esp_partition_t;',
    'typedef struct { unsigned width,height,data_len; const void *data; void *owner; } sdgoods_slot_cover_t;',
    'static const esp_partition_t ram={ SDGOODS_SLOT_COVER_RESERVE_BYTES };',
    'static unsigned char bytes[SDGOODS_SLOT_COVER_RESERVE_BYTES];',
    'static const char *name;',
    'static const esp_partition_t *sdgoods_slot_partition(int slot) {return &ram;}',
    'static int sdgoods_slot_read_desc(int slot,char *p,void *a,void *b){strcpy(p,name);return 1;}',
    'static int esp_partition_read(const esp_partition_t *p,unsigned off,void *to,size_t n){',
    '  assert(off<=sizeof bytes && n<=sizeof bytes-off); memcpy(to,bytes+off,n);return 0;}',
    impl,
    'int main(int argc,char **argv){',
    '  FILE *f=fopen(argv[1],"rb"); assert(f); size_t n=fread(bytes,1,sizeof bytes,f); fclose(f);',
    '  sdgoods_slot_cover_t result; name=argv[2];',
    '  assert(sdgoods_slot_cover_check(bytes,n)==ESP_OK);',
    '  assert(sdgoods_slot_cover_check(bytes,n-1)!=ESP_OK);',
    '  assert(sdgoods_slot_cover_load(0,&result)==ESP_OK);',
    '  assert(result.width==132 && result.height==132 && result.data_len==52272);',
    '  assert(!memcmp(result.data,bytes+64,52272)); sdgoods_slot_cover_free(&result);',
    '  name="DifferentApp"; assert(sdgoods_slot_cover_load(0,&result)==ESP_ERR_NOT_FOUND);',
    '  name=argv[2]; bytes[70]^=1; assert(sdgoods_slot_cover_load(0,&result)==ESP_ERR_NOT_FOUND);',
    '  puts("PASS launcher reader, project, dimensions, CRC, wrong app, truncated and corrupted covers");',
    '}'
].join('\n'));
execFileSync('cc',['-std=c11','-fsanitize=undefined,bounds','-fno-sanitize-recover=all',src,'-lz','-o',exe],{stdio:'inherit'});
execFileSync(exe,[path,project],{stdio:'inherit'});
console.log('PASS RGB565 big-endian and circular A8 plane match the PNG at all 17,424 pixels');
