// Offline asset compiler, Node >=22.2. This has no serial or upload path.
// Convert the exact LVGL portrait to Sugarat's launcher-owned SDGCOVER v1.
// The PNG is decoded from the same bytes the launcher will interpret.
import { readFileSync, writeFileSync } from 'node:fs';
import { crc32, deflateSync } from 'node:zlib';
import { strict as assert } from 'node:assert';
const local = file => new URL(file,import.meta.url);
const source = file => readFileSync(local('../firmware/'+file),'utf8');
const project = source('CMakeLists.txt').match(/^project\((\w+)\)/m)[1];
assert.equal(project,'LumaVoice');
const spec = source('components/sdgoods_launcher/include/sdgoods_slot_cover.h');
const number = key => Number(spec.match(new RegExp('#define\\s+SDGOODS_SLOT_COVER_'+key+'\\s+(0x[0-9a-fA-F]+|\\d+)'))[1]);
const edge=number('EDGE'), head=number('HDR_BYTES'), reserve=number('RESERVE_BYTES');
assert.deepEqual([edge,head,reserve,number('VERSION'),number('FMT_RGB565A8')],[132,64,57344,1,1]);
const art = source('main/apps/luma_portrait.h');
const [w,h]=['w','h'].map(k=>Number(art.match(new RegExp('luma_portrait_'+k+'=(\\d+)'))[1]));
const frame=Buffer.from(art.match(/luma_portrait_pixels[^=]*=\s*\{([^}]*)\}/)[1].match(/\d+/g).map(Number));
assert.deepEqual([w,h,frame.length],[198,209,1024+198*209]);
const bg=Number(source('main/apps/ui_helloapp.c').match(/#define BG (0x[a-f\d]+)/i)[1]);
const rgb=[bg>>>16,(bg>>>8)&255,bg&255];
const n=edge*edge;
const blob=Buffer.alloc(head+3*n);
assert(blob.length<=reserve);
blob.write('SDGCOVER',0,'ascii');
blob[8]=blob[9]=1;
blob.writeUInt16LE(edge,10);
blob.writeUInt16LE(edge,12);
blob.writeUInt32LE(3*n,16);
blob.write(project,24,'ascii');
const pixels=blob.subarray(head);

// Center the open-eyed expression in the round launcher viewport. Integrate
// alpha over each footprint, compositing indexed BGRA onto the app's navy.
const side=188, left=(w-side)/2, top=18, samples=8;
for(let y=0;y<edge;y++) for(let x=0;x<edge;x++){
    const sum=[0,0,0];
    let covered=0;
    for(let j=0;j<samples;j++) for(let i=0;i<samples;i++){
        const u=(x+(i+.5)/samples)/edge,v=(y+(j+.5)/samples)/edge;
        if ((u-.5)**2+(v-.5)**2>0.25) continue;
        const pos=Math.floor(top+side*v)*w+Math.floor(left+side*u);
        const p=frame[1024+pos]*4, a=frame[p+3]/255;
        for(let c=0;c<3;c++) sum[c]+=rgb[c]*(1-a)+frame[p+2-c]*a;
        covered++;
    }
    if(!covered) continue;
    const idx=y*edge+x;
    const [r,g,b]=sum.map((s,k)=>Math.round(s*(k===1?63:31)/(covered*255)));
    // Header is little endian. The LVGL 16-bit pixel plane has byte swap enabled.
    pixels.writeUInt16BE((r<<11)|(g<<5)|b,idx*2);
    pixels[2*n+idx]=Math.round(255*covered/(samples*samples));
}
blob.writeUInt32LE(crc32(pixels),20);

function chunk(name,bytes) {
    const data=Buffer.alloc(bytes.length+12);
    data.writeUInt32BE(bytes.length);
    data.write(name,4);
    bytes.copy(data,8);
    data.writeUInt32BE(crc32(data.subarray(4,-4)),data.length-4);
    return data;
}
const ihdr=Buffer.alloc(13), stride=1+edge*4, rgba=Buffer.alloc(edge*stride);
ihdr.writeUInt32BE(edge);ihdr.writeUInt32BE(edge,4);
ihdr[8]=8;ihdr[9]=6;
for(let i=0;i<n;i++) {
    const v=pixels.readUInt16BE(i*2);
    rgba.set([Math.round((v>>>11)*255/31),Math.round(((v>>>5)&63)*255/63),
              Math.round((v&31)*255/31),pixels[2*n+i]],1+4*i+Math.floor(i/edge));
}
const png=Buffer.concat([Buffer.from('89504e470d0a1a0a','hex'),chunk('IHDR',ihdr),
                         chunk('IDAT',deflateSync(rgba)),chunk('IEND',Buffer.alloc(0))]);
for(const [name,data] of [['LumaVoice.cover.raw',blob],['Luma-icon.png',png]]) {
    if(process.argv.includes('--check')) assert(readFileSync(local(name)).equals(data),name+' is stale');
    else writeFileSync(local(name),data);
}
console.log(project,edge+'x'+edge,blob.length+' bytes','CRC32 '+blob.readUInt32LE(20).toString(16));
