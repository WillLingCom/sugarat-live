// Offline harness for the embedded form. No listener, real key or network.
import { test } from 'node:test';
import { strict as assert } from 'node:assert';
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';
const html=readFileSync(new URL('../firmware/main/key_setup.html',import.meta.url),'utf8');
const script=html.match(/<script>([\s\S]*?)<\/script>/)[1];
const token="0123456789abcdef0123456789abcdef";
const dummy="sk-test-"+"0".repeat(24); // Synthetic input for the offline form only.
function form(fragment=token,ok=true) {
  const items={key:{value:dummy},remember:{checked:false},setup:{},send:{disabled:true},result:{}};
  let requests=[],replaced;
  runInNewContext(script,{
    document:{getElementById:id=>items[id]},
    history:{replaceState(_data,_title,url){ replaced=url; }},
    location:{hash:'#'+fragment},
    fetch:async (url,options)=>{ requests.push({url,...options});return {ok}; }
  });
  return {items,requests,replaced,submit:()=>items.setup.onsubmit({preventDefault(){}})};
}
test("the phone tab and English pairing page identify Sugarat Live",()=>{
  assert.ok(html.includes('<title>Sugarat Live · API setup</title>'));
  assert.match(html,/<header>.*Sugarat Live<\/header>/);
  assert.ok(html.includes('Connect to GPT Live'));
  assert.doesNotMatch(html,/lumavoice/i);
});
test("form has a single credential field and no external resources",()=>{
  assert.equal(html.match(/type="password"/g).length,1);
  const link='href="https://platform.openai.com/api-keys" target="_blank" rel="noopener noreferrer" referrerpolicy="no-referrer"';
  assert.ok(html.includes(link) && html.includes('Create new secret key') && html.includes('lang="en"'));
  assert.doesNotMatch(html,/[\u3400-\u9fff]/u);
  assert.doesNotMatch(html.replace(link,''),/(?:href|src)="|SSID|OPENAI_API_KEY|bridge|name="(?:key|password)"/i);
  assert.doesNotMatch(html,/<input[^>]*checked/);
});
test("a missing or malformed QR fragment cannot submit",async()=>{
  for(const fragment of ['',token+'a','bad']){
    const page=form(fragment);
    await page.submit();
    assert.equal(page.requests.length,0);
  }
});
test("a malformed key stays off the wire", async()=>{
  const page=form();
  page.items.key.value='not a key';
  await page.submit();
  assert.equal(page.requests.length,0);
});
for (const remember of [false,true]) {
  test("single POST to the badge, opt-in save="+remember,async()=>{
    const page=form();
    page.items.remember.checked=remember;
    assert.equal(page.replaced,'/');
    await page.submit();
    await page.submit();
    assert.equal(page.requests.length,1);
    const req=page.requests[0];
    assert.equal(req.url,'/key');
    assert.equal(req.method,'POST');
    assert.equal(req.headers['X-Luma-Token'],token);
    assert.equal(req.headers['X-Luma-Save'],remember?'1':'0');
    assert.equal(req.headers['Content-Type'],'text/plain');
    assert.equal(req.redirect,'error');
    assert.equal(req.body,dummy);
    assert.equal(page.items.setup.hidden,true);
    assert.equal(page.items.key.value,'');
    assert.ok(!page.items.result.textContent.includes(dummy));
  });
}
test("rejection clears the field without storing or echoing the key",async()=>{
  const page=form(token,false);
  await page.submit();
  assert.equal(page.items.key.value,'');
  assert.equal(page.items.setup.hidden,undefined);
  assert.ok(!page.items.result.textContent.includes(dummy));
});
