// Exercise the release transport in isolation. Replace TLS and time, never contact a server.
import {readFileSync,writeFileSync,mkdtempSync} from "node:fs";
import {join} from "node:path";
import {tmpdir} from "node:os";
import {execFileSync} from "node:child_process";
import assert from "node:assert/strict";
const src=readFileSync("firmware/main/apps/luma_ws.c","utf8");
function chunk(a,b) {
    const i=src.indexOf(a), j=src.indexOf(b,i);
    assert(i!==-1 && j>i);
    return src.slice(i,j);
}
const dir=mkdtempSync(join(tmpdir(),"luma-transport-"));
const worker=chunk("enum { MAX_TEXT=", "static char *trim(")+
    chunk("static bool send_frame(","void luma_ws_close(");
writeFileSync(join(dir,"ws.inc"),worker);
const binary=join(dir,"test");
execFileSync("cc",["-std=c11","-Wall","-Werror","-fsanitize=undefined,bounds","-fno-sanitize-recover=all",
    "-I"+dir,"-Ifirmware/main/apps","tests/ws.c","-o",binary],{stdio:"inherit"});
execFileSync(binary,[],{stdio:"inherit"});
