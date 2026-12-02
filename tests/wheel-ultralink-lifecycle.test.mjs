import test from 'node:test';
import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { setTimeout as delay } from 'node:timers/promises';
import { mkdtemp, rm } from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import { createRequire } from 'node:module';
import { createDocument, validateDocument } from '../src/model.mjs';
import { createSpatialOverlay } from '../src/spatial-overlays.mjs';
const {createSpatialOverlays}=createRequire(import.meta.url)('../desktop/spatial-overlays.cjs');

test('UltraLink without RGB lights forwards changes, clears stale state and stops when the wheel is hidden', async () => {
  const dir=await mkdtemp(path.join(os.tmpdir(),'ultralink-life-')),old=process.env.LOCALAPPDATA;
  process.env.LOCALAPPDATA=dir;
  const timers=new Map(),commands=[];let next=0,connected=false,rejectLabel=false;
  let state={available:true,encoders:Array.from({length:3},()=>({enabled:true,mode:1,count:8,names:['Überholen',...Array(7).fill('')],value:'54.2'}))};
  class Window {
    static getAllWindows(){return [];}
    constructor(){this.webContents=new EventEmitter();for(const name of ['setAudioMuted','setFrameRate','setWindowOpenHandler','stop'])this.webContents[name]=()=>{};}
    setBounds(){}loadURL(){return Promise.resolve();}loadFile(){return Promise.resolve();}isDestroyed(){return this.destroyed===true;}destroy(){this.destroyed=true;}
  }
  const controller=await createSpatialOverlays({
    electron:{BrowserWindow:Window,session:{fromPartition:()=>({setPermissionRequestHandler(){},setPermissionCheckHandler(){},removeAllListeners(){},on(){},setDisplayMediaRequestHandler(){}})}},
    executable:'fixture',getSessions:async()=>[{game:'iracing',active:true,engineLoaded:true}],model:{validateDocument},
    setTimer(fn,ms){timers.set(++next,{fn,ms});return next;},clearTimer(id){timers.delete(id);},
    wheelLightsFactory:()=>({setEnabled(v){connected=v;},close(){connected=false;},sample:()=>null,sampleUltraLink:()=>state,error:''}),
    hostFactory:()=>({start(){},running:()=>true,close(){},send(c){if(c.op==='wheelUltraLink' && rejectLabel){rejectLabel=false;return false;}commands.push(c);return true;},state:()=>({available:true,capacity:1,frameErrors:{},slots:[]})}),
  });
  const doc=createDocument(),settings=doc.profiles[0].spatialOverlays;
  const wheel={...createSpatialOverlay(),wheelModel:'artemis',enabled:true,showInStream:true,wheelUltraLink:true,wheelLights:false};
  settings.enabled=true;settings.items=[wheel];
  const wait=async predicate=>{for(let i=0;i<200 && !predicate();i++)await delay(10);assert.ok(predicate());};
  const updates=()=>commands.filter(c=>c.op==='wheelUltraLink');
  try {
    controller.update(doc);await wait(()=>connected);
    assert.equal(commands.findLast(c=>c.op==='configure').showInStream,true,
      'the rendered wheel can stream without a dashboard URL');
    const pump=[...timers.values()].find(t=>t.ms===33).fn;
    pump();assert.equal(updates().length,1);
    assert.equal(Buffer.from(updates()[0].name00,'hex').toString('utf8'),'Überholen');
    assert.equal(Buffer.from(updates()[0].value0,'hex').toString('utf8'),'54.2');
    assert.equal(commands.some(c=>c.op==='wheelLights'),false,'labels work without fabricated RGB');
    pump();assert.equal(updates().length,1,'unchanged text is not retransmitted every frame');
    state={available:true,encoders:Array.from({length:3},()=>({enabled:true,mode:8,count:8,names:Array(8).fill('Ü'.repeat(32)),value:'9'.repeat(32)}))};
    rejectLabel=true;pump();assert.equal(updates().length,1,'a failed host send is not recorded as delivered');
    pump();assert.equal(updates().length,2,'the latest snapshot is retried');
    assert.ok(Buffer.byteLength(JSON.stringify(updates()[1])+'\n')<=4096,'all maximum-length names and values fit the native command limit');
    assert.equal(Buffer.from(updates()[1].name27,'hex').toString('utf8'),'Ü'.repeat(32));
    state=null;pump();assert.equal(updates().at(-1).available,false);
    assert.equal(updates().at(-1).name00,'');
    settings.enabled=false;controller.update(doc);await wait(()=>!connected);
    assert.equal([...timers.values()].some(t=>t.ms===33),false);
  } finally {controller.close();if(old===undefined)delete process.env.LOCALAPPDATA;else process.env.LOCALAPPDATA=old;await rm(dir,{recursive:true,force:true});}
});
