// Exercise production touch handlers and the two-channel I2S samples off device.
import {readFileSync,writeFileSync,mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import assert from 'node:assert/strict';
const dir=mkdtempSync(join(tmpdir(),'luma-vol-'));
const part=(file,start,end)=>{
  const s=readFileSync('firmware/main/apps/'+file+'.c','utf8');
  const i=s.indexOf(start),j=s.indexOf(end,i);
  assert(i>=0 && j>i);
  return s.slice(i,j);
};
const audio=part('luma_audio','static atomic_int drag_percent','esp_err_t luma_audio_init(')+
            part('luma_audio','esp_err_t luma_audio_write(', 'void luma_audio_play_stop(');
const ui=part('ui_helloapp','static void cancel_adjustment(', 'static void navigate(')+
         part('ui_helloapp','static void set_level(', 'static void interact(');
writeFileSync(join(dir,'volume.inc'),audio+ui);
const binary=join(dir,'volume');
execFileSync('cc',['-std=c11','-Wall','-Werror','-fsanitize=undefined,bounds','-fno-sanitize-recover=all',
  '-I'+dir,'-Ifirmware/main/apps','tests/volume.c','-o',binary],{stdio:'inherit'});
execFileSync(binary,[],{stdio:'inherit'});
