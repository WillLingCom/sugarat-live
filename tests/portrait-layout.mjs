// Static layout proof using the actual indexed assets and bundled ASCII glyphs.
// No device access. Checks that visible pixels fit the round aperture. This
// output documents the layout, it is not a capture of the physical panel.
import { strict as assert } from 'node:assert';
import { readFileSync, writeFileSync, mkdtempSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { crc32, deflateSync } from 'node:zlib';
const here=name=>new URL(name,import.meta.url);
const source=readFileSync(here('../firmware/main/apps/luma_portrait.h'),'utf8');
const font=readFileSync(here('../firmware/components/sdgoods_board/fonts/si_yuan_black_icon_16.c'),'utf8');
const ui=readFileSync(here('../firmware/main/apps/ui_helloapp.c'),'utf8');
const data=s=>Buffer.from(s.replace(/\/\*[\s\S]*?\*\//g,'').split(',').map(x=>x.trim()).filter(Boolean).map(Number));
const glyphs=[...font.matchAll(/\.bitmap_index\s*=\s*(\d+),\s*\.adv_w\s*=\s*(\d+),\s*\.box_w\s*=\s*(\d+),\s*\.box_h\s*=\s*(\d+),\s*\.ofs_x\s*=\s*(-?\d+),\s*\.ofs_y\s*=\s*(-?\d+)/g)].map(m=>m.slice(1).map(Number));
const bits=data(font.match(/glyph_bitmap\[\]\s*=\s*\{([\s\S]*?)\};/)[1]);
assert(glyphs.length>=96 && bits.length>1000);
const sprites={};
let total=0;
for(const name of ['portrait','blink','smile','round']) {
    const [x,y,w,h]=['x','y','w','h'].map(k=>+source.match(new RegExp('luma_'+name+'_'+k+'=(\\d+)'))[1]);
    const bytes=data(source.match(new RegExp('luma_'+name+'_pixels[^=]*= \\{([^}]*)\\};'))[1]);
    assert.equal(bytes.length,1024+w*h);
    sprites[name]={x,y,w,h,bytes};
    total+=bytes.length;
}
assert.deepEqual([sprites.smile.x,sprites.smile.y,sprites.smile.w,sprites.smile.h],
                 [sprites.round.x,sprites.round.y,sprites.round.w,sprites.round.h]);
const width=1128,height=376,stride=width*4+1,rgba=Buffer.alloc(height*stride);
let left=0;
const palette=Object.fromEntries([...ui.matchAll(/#define ([A-Z]+) 0x([0-9a-fA-F]{6})/g)].map(([,key,val])=>[key,parseInt(val,16)]));
const {BG,INK,MINT,CORAL,VIOLET,GOLD,ICE}=palette;
const colors={...palette,'0xffffea':0xffffea,'0xfff9e5':0xfff9e5};
let clipChat=false, imageLayer=false;
function dot(x,y,c,opacity=255) {
    if(!opacity || (clipChat && (y<56 || y>=260)))return;
    const edge=180-Math.hypot(x-179.5,y-179.5);
    if (edge<0 && imageLayer) return;
    assert(edge>=0,'Outside aperture: '+[x,y]);
    const i=(y+8)*stride+1+4*(x+left+8);
    const a=opacity/255;
    for(let k=0;k<3;k++){
        const level=(c>>(16-k*8))&255;
        rgba[i+k]=Math.round(rgba[i+k]*(1-a)+level*a);
    }
    rgba[i+3]=255;
}
function pill(cx,cy,w,h,c,r=Math.min(w,h)/2,opacity=255) {
    for(let y=0;y<h;y++) for(let x=0;x<w;x++){
        const dx=Math.max(0,Math.abs(x+0.5-w/2)-w/2+r);
        const dy=Math.max(0,Math.abs(y+0.5-h/2)-h/2+r);
        const a=Math.min(1,Math.max(0,r+0.5-Math.hypot(dx,dy)));
        dot(cx+x-(w>>1),cy+y-(h>>1),c,opacity*a);
    }
}
function glyph(c){return glyphs[c.charCodeAt(0)-31]}
function extent(str){return [...str].reduce((w,c)=>w+Math.round(glyph(c)[1]/16),0)}
function label(str,y,col,cx=180){
    let x=cx-Math.floor(extent(str)/2);
    for(const c of str) {
        const [base,adv,w,h,ox,oy]=glyph(c);
        for(let i=0;i<w*h;i++){
            const a=(bits[base+(i>>1)]>>(i%2?0:4))&15;
            dot(x+ox+i%w,y+5-oy-h+Math.floor(i/w),col,17*a);
        }
        x+=Math.round(adv/16);
    }
}
const labels=[...ui.matchAll(/\[LUMA_\w+\]\s*=\s*"([^"]*)"/g)].map(m=>m[1]);
assert(labels.length>=50);
// The About panel formats the application label with a 20-byte limit.
const displayName=readFileSync(here('../firmware/CMakeLists.txt'),'utf8').match(/set\(SUGARAT_APP_DISPLAY_NAME "([^"]+)"\)/)[1];
assert.equal(displayName,'Sugarat Live');
assert(Buffer.byteLength(displayName)<=20 && extent(displayName)<300);
for (const s of labels) assert(extent(s)<=222,s);
const captions=process.argv.includes('--captions');
const packed=readFileSync(here('../firmware/main/caption_font.dat'));
const index=readFileSync(here('../firmware/main/apps/caption_index.h'),'utf8');
const ranges=[...index.matchAll(/if\(c>=(0x\w+) && c<=(0x\w+)\) return (\d+)u\+\(c-\d+u\)\*(\d+)u;/g)].map(m=>m.slice(1).map(Number));
assert.equal(ranges.length,6);
for(const [lo,hi,base,step] of ranges) assert.ok(base+(hi-lo+1)*step<=packed.length);
function textWidth(str){return [...str].reduce((w,c)=>w+(c.codePointAt(0)<128?8:16),0)}
function captionText(str,x,y,ink) {
    if(x==null) x=180-textWidth(str)/2;
    for(const char of str) {
        const cp=char.codePointAt(0);
        const range=ranges.find(([lo,hi])=>cp>=lo && cp<=hi);
        assert.ok(range,'No glyph for '+char);
        const [lo,,base,bytes]=range;
        const start=base+(cp-lo)*bytes;
        const width=bytes/2;
        let set=0;
        for(let j=0;j<16;j++)for(let i=0;i<width;i++){
            if(packed[start+j*width/8+(i>>3)]&(128>>(i&7))){
                dot(x+i,y+j,ink);
                set++;
            }
        }
        assert(set||char===' ','Empty glyph '+char);
        x+=width;
    }
}
function windows(){
    const cwd=fileURLToPath(here('../'));
    const binary=join(mkdtempSync(join(tmpdir(),'luma-layout-')),'chat');
    execFileSync('cc',['-std=c11','-Ifirmware/main/apps','tests/caption.c',
        'firmware/main/apps/luma_caption.c','-o',binary],{cwd,stdio:'inherit'});
    return execFileSync(binary,['--layout'],{encoding:'utf8'}).trim().split('\n').map(JSON.parse);
}
function conversation({top,limit,follow,messages},mode){
    assert.equal(follow===1,top===limit);
    assert(messages.length>=3 && messages.length<=5);
    label('Captions',37,ICE);
    clipChat=true;
    for(const {user,x,y,w,h,rows} of messages) {
        if (y+h<=62 || y>=254) continue;
        const name=user?'You':'Luma';
        const fill=user?0x163b46:0x332952;
        assert(user?x+w===306:x===54);
        assert(w>=extent(name)+24 && w<=232,name+' needs '+extent(name));
        pill(x+w/2,y+h/2,w,h,fill,14);
        pill(user?x+w-7:x+7,y+h-7,14,14,fill,4);
        label(name,y+14,user?MINT:GOLD,user?x+w-12-Math.ceil(extent(name)/2):x+12+Math.floor(extent(name)/2));
        rows.forEach((line,i)=>{
            assert(textWidth(line)<=w-24 && 27+20*i+16<h,line);
            captionText(line,x+12,y+27+20*i,0xf7f4ff);
        });
    }
    clipChat=false;
    const h=Math.max(16,Math.floor(116*204/(limit+204)));
    pill(313,160,3,116,0x332952);
    pill(313,102+Math.floor((116-h)*top/limit)+(h>>1),3,h,VIOLET);
    if (!follow) {
        pill(180,310,110,32,0x203953);
        label('Latest',310,MINT);
    }
}

const {PANEL}=palette;

// Use the same 4 bpp font and C sampler as the badge, including the fade's
// transparent edges. Exercise every transient message against the motion range.
function checkRim() {
    const spec=readFileSync(here('../firmware/main/apps/luma_rim.h'),'utf8');
    const [x,y,w,h]=['X','Y','W','H'].map(k=>Number(spec.match(new RegExp('RIM_'+k+'=(\\d+)'))[1]));
    const hint=ui.match(/rim_text\(ctx,"([^"]+)",ICE,launch_hint.opacity\)/)[1];
    const strings=[hint,...labels.filter(Boolean),'WS closed 65535'];
    const payload=[];
    for (const str of strings) {
        const width=extent(str)+(str.length-1)*0.5;
        assert(width<=180 && str.length<32,str);
        payload.push(Buffer.from([str.length,extent(str)]));
        for (const c of str) {
            const [start,advance,gw,gh,ox,oy]=glyph(c);
            payload.push(Buffer.from([gw,gh,ox,oy,Math.round(advance/16)]),
                         bits.subarray(start,start+Math.ceil(gw*gh/2)));
        }
    }
    const cwd=fileURLToPath(here('../'));
    const binary=join(mkdtempSync(join(tmpdir(),'luma-rim-')),'rim');
    execFileSync('cc',['-std=c11','-Wall','-Werror','-Ifirmware/main/apps',
        'tests/rim.c','-lm','-o',binary],{cwd,stdio:'inherit'});
    const masks=execFileSync(binary,[],{input:Buffer.concat(payload),maxBuffer:2<<20});
    assert.equal(masks.length,strings.length*w*h);
    const t=sprites.portrait;
    let edge=180, gap=40;
    for (const [n,str] of strings.entries()) {
        let pixels=0;
        for (let i=0;i<w*h;i++) {
            if (!masks[n*w*h+i]) continue;
            ++pixels;
            const px=x+i%w,py=y+Math.floor(i/w);
            assert(i%w && i%w<w-1 && i>=w && i<w*(h-1),'Cropped '+str);
            edge=Math.min(edge,180-Math.hypot(px-179.5,py-179.5));
            // Search a vertical envelope including every animation offset, +/-5 px.
            for (let d=0;d<gap;d++) {
                const sx=Math.floor(((px-21)*5+2)/8),sy=Math.floor(((py-13-5+d)*5+2)/8);
                if(sx<0 || sx>=t.w || sy<0 || sy>=t.h) continue;
                if(t.bytes[4*t.bytes[1024+sy*t.w+sx]+3]) {gap=d;break;}
            }
        }
        assert(pixels>str.length*8,'Empty rim message '+str);
    }
    assert(edge>=5 && gap>=5,'Edge and portrait clearance '+[edge,gap]);
    console.log('PASS',strings.length,'rim strings, edge margin',edge.toFixed(1),'px, vertical portrait margin >=',gap,'px');
    return ()=>{for(let i=0;i<w*h;i++) dot(x+i%w,y+Math.floor(i/w),ICE,masks[i]);};
}
const launchRim=checkRim();
function home(mode){
    const t=sprites.portrait;
    assert.deepEqual([t.w,t.h],[198,209]);
    assert.equal((ui.match(/launch_hint=\(luma_hint_t\)/g)||[]).length,1);
    assert(ui.includes('if (next!=HOME) launch_hint.opacity=0;'));
    assert(ui.includes('else if (launch_hint.opacity)'));
    assert(ui.includes('x*8+2') && ui.includes('sdgoods_set_power_short_handler(power_short)'));
    imageLayer=true;
    const b=t.bytes;
    for(let j=0;j<334;j++) for(let i=0;i<317;i++){
        const sx=Math.min(197,Math.floor((5*i+2)/8)),sy=Math.min(208,Math.floor((5*j+2)/8));
        const p=b[1024+sy*t.w+sx]*4;
        dot(21+i,13+j,b[p+2]<<16|b[p+1]<<8|b[p],b[p+3]);
    }
    imageLayer=false;
    if(mode==='launch'){
        launchRim();
    } else if(mode==='call'){
        const [,dx,dy]=ui.match(/CALL_DOT_X=(\d+), CALL_DOT_Y=(\d+)/).map(Number);
        pill(dx,dy,14,14,BG,7,210);
        pill(dx,dy,8,8,MINT);
    }
    if(mode!=='menu'){
        pill(180,340,80,10,BG,5,188);
        pill(180,340,72,6,ICE,3,248);
    }
}
function menu(){
    home('menu');
    const spec=readFileSync(here('../firmware/main/apps/luma_gesture.h'),'utf8');
    const [top,step,cy,ty]=['TOP','STEP','ICON','LABEL'].map(k=>Number(spec.match(new RegExp('SHEET_'+k+'=(\\d+)'))[1]));
    assert(top===180 && step===90 && ui.includes('if (sheet_y<SHEET_HIDDEN) menu_draw(ctx)'));
    assert(ui.includes('SHEET,32+166*luma_ease(i,18)/255') && ui.includes('SHEET,198'));
    // Only the lower semicircle is tinted. The eyes are visible through it.
    for(let y=top;y<360;y++){
        const t=Math.min(255,Math.floor(Math.floor((y-top)/4)*255/18));
        const a=32+Math.floor(166*Math.floor(t*t*(765-2*t)/65025)/255);
        for(let x=0;x<360;x++) if(Math.hypot(x-179.5,y-179.5)<180)dot(x,y,palette.SHEET,a);
    }
    for(let x=-12;x<=12;x++) for(let y=-8;y<=2;y++){
        const t=Math.max(0,Math.min(1,(10*Math.abs(x)-6*y)/136));
        const d=Math.hypot(Math.abs(x)-10*t,y+6*t);
        dot(180+x,top+156+y,ICE,220*Math.max(0,Math.min(1,2-d)));
    }
    for(const [i,item] of ['Captions','API setup','Volume'].entries()){
        assert(ui.includes('"'+item+'"') && extent(item)<=86,item);
        const x=180+(i-1)*step,c=[MINT,GOLD,VIOLET][i];
        pill(x,cy+3,54,54,BG,19,110);
        pill(x,cy,52,52,c,18);
        if(i===0){
            pill(x,cy-2,30,21,INK,7);
            pill(x-8,cy+8,8,11,INK,3);
            for(let j=-1;j<=1;j++)pill(x+7*j,cy-1,4,4,c);
        }else if(i===1){
            for(let j=0;j<3;j++){
                const left=x-8+16*(j%2),mid=cy-8+16*(j>>1);
                pill(left,mid,12,12,INK,3);
                pill(left,mid,4,4,c,1);
            }
            pill(x+4,cy+8,5,12,INK,1);
            pill(x+11,cy+4,5,5,INK,1);
            pill(x+12,cy+12,4,4,INK,1);
        }else for(let j=-2;j<=2;j++)pill(x+6*j,cy,4,28-10*Math.abs(j),INK);
        label(item,ty,ICE,x);
    }
}
function backArrow(){
    assert(ui.includes('if (luma_subpage(page)) back_hint(ctx);'));
    pill(23,180,17,3,MINT);
    for(let i=0;i<=7;i++) for(const sign of [-1,1]) pill(30-i,180+sign*i,3,3,MINT);
}
function setup(){
    const dir='firmware/components/lvgl/src/extra/libs/qrcode';
    const binary=join(mkdtempSync(join(tmpdir(),'luma-layout-')),'qr');
    execFileSync('cc',['-std=c11','-DLV_ASSERT_H','-DLV_ASSERT=assert','-include','assert.h',
        '-I'+dir,'-Itests','-x','c','-',dir+'/qrcodegen.c','-o',binary],{
        cwd:fileURLToPath(here('../')),
        input:`#include <stdio.h>
#include "qr_raster.h"
int main(void) {
    uint8_t pixels[220*220];
    qr_raster("Sugarat Live offline layout preview only. No pairing data.", pixels);
    return fwrite(pixels,1,sizeof pixels,stdout)!=sizeof pixels;
}`});
    const pixels=execFileSync(binary);
    assert.equal(pixels.length,220*220);
    assert(ui.includes('lv_obj_align(pad,LV_ALIGN_CENTER,0,-14)'));
    assert(ui.includes('SHA-256 %.16s'));
    captionText('SHA-256 0123456789abcdef',null,33,VIOLET);
    pill(180,166,220,220,0xffffff,20);
    for(let i=0;i<pixels.length;i++) if(!pixels[i]) dot(70+i%220,56+Math.floor(i/220),0);
    for(const [txt,y,w,c] of [['Phone and badge must',294,224,ICE],['use the same Wi-Fi.',315,194,MINT]]){
        assert(ui.includes('"'+txt+'"') && extent(txt)<=w);
        label(txt,y,c);
    }
}
function sound(){
    label('Volume / mute',55,ICE);
    for(const x of [97,263]){
        pill(x,107,56,56,PANEL,24);
        pill(x,107,18,4,ICE);
    }
    pill(263,107,4,18,ICE);
    label('40%',107,MINT);
    pill(180,159,216,8,PANEL);
    pill(115,159,86,8,MINT);
    pill(158,159,18,18,ICE);
    pill(158,159,8,8,INK);
    pill(180,206,236,51,PANEL,21);
    label('Mute speaker',206,ICE);
    pill(180,266,198,50,PANEL,20);
    label('Mute mic',266,ICE);
}
const launch=process.argv.includes('--launch');
const settings=process.argv.includes('--settings');
const examples=(captions||settings)?windows():[];
for(let k=0;k<3;k++){
    left=k*376;
    for(let y=0;y<360;y++) for(let x=0;x<360;x++)
        if(Math.hypot(x-179.5,y-179.5)<180)dot(x,y,BG);
    if(settings){
        if(!k) conversation(examples[0]);
        else if(k===1) setup();
        else sound();
        backArrow();
    } else if(launch) home(['launch','idle','call'][k]);
    else if(!k) home(captions?'call':'idle');
    else if(captions) conversation(examples[k-1]);
    else if(k===1) menu();
    else sound();
}
function chunk(name,bytes){
    const v=Buffer.alloc(12+bytes.length);
    v.writeUInt32BE(bytes.length);v.write(name,4);bytes.copy(v,8);
    v.writeUInt32BE(crc32(v.subarray(4,-4)),v.length-4);
    return v;
}
const hdr=Buffer.alloc(13);hdr.writeUInt32BE(width);hdr.writeUInt32BE(height,4);hdr[8]=8;hdr[9]=6;
writeFileSync(here(settings?'../artwork/Sugarat-Live-settings.png':launch?'../artwork/Luma-launch-1.6.png':captions?'../artwork/Luma-chat-1.6.png':'../artwork/Luma-1.6.png'),Buffer.concat([Buffer.from('89504e470d0a1a0a','hex'),chunk('IHDR',hdr),chunk('IDAT',deflateSync(rgba)),chunk('IEND',Buffer.alloc(0))]));
console.log('PASS',labels.length,'status labels, round display bounds and',settings?'caption, QR and volume layouts':launch?'launch, idle and active call':captions?'caption windows':'home, menu and sound controls');
