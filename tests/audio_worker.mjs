// Exercise the same audio worker with deterministic queues and virtual I2S.
// No device, network, FreeRTOS scheduler, credentials, or test firmware.
import { readFileSync, mkdtempSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { execFileSync } from 'node:child_process';
import assert from 'node:assert/strict';
const src=readFileSync('firmware/main/apps/luma.c','utf8');
const dir=mkdtempSync(join(tmpdir(),'luma-worker-'));
const range=(start,end)=>{
    const i=src.indexOf(start), j=src.indexOf(end,i);
    assert(i>=0 && j>i);
    return src.slice(i,j);
};
const worker=range('enum { PRIME=', 'static portMUX_TYPE')+
    range('static luma_mood_t pending_cue;', 'static EventGroupHandle_t events;')+
    range('static QueueHandle_t incoming','static void meter(')+
    range('static bool stopping(', 'static luma_state_t stream(');
writeFileSync(join(dir,'worker.inc'),worker);
const fx=readFileSync('firmware/main/reactions.dat');
assert.equal(fx.readUInt16LE(8),fx.length);
writeFileSync(join(dir,'bank.inc'),'static const uint8_t fx_bank[]={'+fx.join(',')+'};\n#define fx_end (fx_bank+sizeof fx_bank)\n');
const driver=readFileSync('firmware/main/apps/luma_audio.c','utf8');
const block=driver.slice(driver.indexOf('static esp_err_t transfer_block('),driver.indexOf('esp_err_t luma_audio_read('));
assert(block.includes('i2s_channel_read') && block.includes('i2s_channel_write'));
writeFileSync(join(dir,'transfer.inc'),block);
const binary=join(dir,'worker');
execFileSync('cc',['-std=c11','-Wall','-Werror','-fsanitize=undefined,bounds','-fno-sanitize-recover=all',
    '-I'+dir,'-Ifirmware/main/apps','tests/audio_worker.c','-o',binary],{stdio:'inherit'});
execFileSync(binary,[],{stdio:'inherit'});
