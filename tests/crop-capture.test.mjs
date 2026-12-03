import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import {EventEmitter} from 'node:events';
import {createRequire} from 'node:module';
const require=createRequire(import.meta.url);
const {createCropCapture}=require('../desktop/crop-capture.cjs');

const png=()=>{const b=Buffer.alloc(32);Buffer.from('89504e470d0a1a0a','hex').copy(b);b.write('IHDR',12);b.writeUInt32BE(1200,16);b.writeUInt32BE(1000,20);return b;};
const metadata={version:1,game:'lmu',eye:'left',width:1200,height:1000,crop:{left:10,right:0,top:2.5,bottom:0}};
async function fixture(t, options={}) {
  const directory=await fs.mkdtemp(path.join(os.tmpdir(),'opengrid-crop-test-'));
  const children=[];
  const write=async(id,meta=metadata)=>{await fs.writeFile(path.join(directory,`${id}.png`),png());await fs.writeFile(path.join(directory,`${id}.json`),JSON.stringify(meta));};
  const spawn=(_exe,args,opts)=>{
    assert.equal(opts.windowsHide,true); assert.deepEqual(opts.stdio,['ignore','ignore','ignore']);
    const child=new EventEmitter();child.exitCode=null;child.kill=()=>{child.killed=true;child.exitCode=1;};children.push(child);
    queueMicrotask(()=>{write(args[args.indexOf('--snapshot')+1]).then(()=>{child.exitCode=0;child.emit('exit',0);});});
    return child;
  };
  const capture=createCropCapture({directory,executable:'C:/trusted/OpenGridXR-Output.exe',configPath:'C:/trusted/OpenGridXR.ini',spawn,pollMs:5,timeoutMs:2000,...options});
  t.after(async()=>{capture.close();await fs.rm(directory,{recursive:true,force:true});});
  return {capture,write,children,directory};
}
test('one-shot captures raw eye metadata, uses hidden trusted helper, cleans files',async t=>{
  const {capture,children,directory}=await fixture(t);
  const result=await capture.capture('lmu');
  assert.equal(result.eye,'left'); assert.deepEqual(result.crop,metadata.crop);assert.match(result.dataUrl,/^data:image\/png;base64,/);assert.equal(result.width,1200);
  assert.equal(children.length,1);assert.deepEqual(await fs.readdir(directory),[]);
});
test('existing output receives bounded command and is never killed',async t=>{
  let write;const child={exitCode:null,stdin:{writable:true,write(line,cb){assert.match(line,/^snapshot \d+\n$/);write(line.trim().split(' ')[1]).then(()=>cb());}},kill(){assert.fail('Must not kill live output');}};
  const f=await fixture(t,{getOutput:game=>game==='lmu'?child:null});write=f.write;
  await f.capture.capture('lmu');assert.equal(f.children.length,0);
});
test('rejects invalid game and simultaneous requests without spawning extras',async t=>{
  const f=await fixture(t); await assert.rejects(f.capture.capture('../lmu'),/game/i);
  const first=f.capture.capture('lmu');await assert.rejects(f.capture.capture('lmu'),/already|progress/i);await first;assert.equal(f.children.length,1);
});
test('invalid metadata cannot mislabel another game or use incorrect image dimensions',async t=>{
  let write;const child={exitCode:null,stdin:{writable:true,write(line,cb){write(line.trim().split(' ')[1],{...metadata,game:'iracing'}).then(()=>cb());}}};
  const f=await fixture(t,{getOutput:()=>child});write=f.write;
  await assert.rejects(f.capture.capture('lmu'),/invalid/i);
  write=(id)=>f.write(id,{...metadata,width:1199});await assert.rejects(f.capture.capture('lmu'),/dimensions/i);
  assert.deepEqual(await fs.readdir(f.directory),[]);
});
test('native no-frame failure is surfaced, and next capture can retry',async t=>{
  let write;const child={exitCode:null,stdin:{writable:true,write(line,cb){write(line.trim().split(' ')[1]).then(()=>cb());}}};
  const f=await fixture(t,{getOutput:()=>child});write=id=>f.write(id,{version:1,error:'No fresh OpenXR eye frames. Start the sim in VR.'});
  await assert.rejects(f.capture.capture('lmu'),/No fresh OpenXR/);write=f.write;await f.capture.capture('lmu');
});
test('timeout stops only a temporary helper and clears in-flight state',async t=>{
  let child; const f=await fixture(t,{spawn:()=>{child=new EventEmitter();child.exitCode=null;child.kill=()=>{child.killed=true;child.exitCode=1;};return child;},timeoutMs:20});
  await assert.rejects(f.capture.capture('lmu'),/timed out/i);assert.equal(child.killed,true);
});
test('projection float rounding at the crop limit is accepted without false missing margins',async t=>{
  let write;const child={exitCode:null,stdin:{writable:true,write(line,cb){write(line.trim().split(' ')[1]).then(()=>cb());}}};
  const f=await fixture(t,{getOutput:()=>child});write=id=>f.write(id,{...metadata,crop:{left:40,right:30.000002,top:0.0000005,bottom:0}});
  const result=await f.capture.capture('lmu');assert.deepEqual(result.crop,{left:40,right:30,top:0,bottom:0});
});
test('a blocked existing output pipe still times out and can be cancelled',async t=>{
  const child={exitCode:null,stdin:{writable:true,write(){return false;}},kill(){assert.fail('Must not kill live output');}};
  const f=await fixture(t,{getOutput:()=>child,timeoutMs:20});
  await assert.rejects(f.capture.capture('lmu'),/timed out/i);
  const pending=f.capture.capture('lmu');f.capture.close();await assert.rejects(pending,/cancelled/i);
});
test('completed helper gets time to release the capture channel before exit',async t=>{
  let write,child;
  const f=await fixture(t,{spawn:(_exe,args)=>{
    child=new EventEmitter();child.exitCode=null;child.kill=()=>{child.killed=true;child.exitCode=1;};
    write(args[args.indexOf('--snapshot')+1]).then(()=>setTimeout(()=>{child.exitCode=0;child.emit('exit',0);},30));
    return child;
  }});write=f.write;
  await f.capture.capture('lmu');assert.equal(child.killed,undefined,'Do not terminate while the native helper releases ownership');
});
