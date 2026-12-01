"use strict";
const { _electron } = require("playwright-core");
const { spawn } = require("node:child_process");
const fs = require("node:fs/promises");
const path = require("node:path");
const os = require("node:os");
const http = require("node:http");

(async()=>{
  const dir=await fs.mkdtemp(path.join(os.tmpdir(),"opengrid-wheel-gpu-"));
  const root=path.resolve(__dirname,"..");
  const bin=path.join(root,"native/build/Release");
  const env={...process.env,LOCALAPPDATA:dir,OPENGRIDXR_TEST_MODE:"1",OPENGRIDXR_DATA_DIR:path.join(dir,"profile")};
  delete env.ELECTRON_RUN_AS_NODE;
  const server=http.createServer((_,res)=>res.end("<html><body style='margin:0;background:#07121a;color:white;font:30px Arial;display:grid;grid-template-columns:1fr 1fr;height:100vh'><div style='background:#177a38'>TOP LEFT</div><div style='background:#174a9a;text-align:right'>TOP RIGHT</div><div style='background:#9a2717;display:flex;align-items:end'>BOTTOM LEFT</div><div style='background:#817217;display:flex;align-items:end;justify-content:end'>BOTTOM RIGHT</div></body></html>"));
  let app,receiver;
  try {
    await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));
    await fs.writeFile(path.join(dir,"test.obj"),"v -1 -1 0\nv 1 -1 0\nv 0 1 0\nf 1 2 3\n");
    const captureDirectory=process.env.OPENGRIDXR_WHEEL_CAPTURE_DIR;
    receiver=spawn(path.join(bin,"opengrid-overlay-renderer-tests.exe"),["--listen","--seconds","90",...(captureDirectory?["--capture-wheel-dir",path.resolve(captureDirectory)]:[])],{env,windowsHide:true,stdio:["ignore","pipe","inherit"]});
    await new Promise((resolve,reject)=>{receiver.once("error",reject);receiver.once("exit",()=>reject(Error("GPU receiver exited")));receiver.stdout.once("data",resolve);});
    receiver.stdout.resume();
    app=await _electron.launch({executablePath:process.env.OPENGRIDXR_TEST_EXE || require("electron"),args:process.env.OPENGRIDXR_TEST_EXE?[]:[root],env});
    await app.firstWindow();
    const results=await app.evaluate(async(electron,{root,dir,bin,url,captureDirectory})=>{
      if(electron.app.isPackaged) {
        root=electron.app.getAppPath();
        bin=process.resourcesPath+"/native";
      }
      const load=process.getBuiltinModule("module").createRequire(root+"/desktop/main.cjs");
      const model=load(root+"/src/model.mjs");
      const {createSpatialOverlay,wheelModels}=load(root+"/src/spatial-overlays.mjs");
      const {importInWorker}=load(root+"/desktop/wheel-import.cjs");
      const {createOverlayHost}=load(root+"/desktop/overlay-host.cjs");
      const custom=await importInWorker(dir+"/test.obj");
      const controller=await load(root+"/desktop/spatial-overlays.cjs").createSpatialOverlays({
        model,electron,executable:bin+"/OpenGridXR-OverlayHost.exe",
        hostFactory:opts=>createOverlayHost({...opts,testMode:true}),
        getSessions:async()=>[{game:"iracing",active:true,engineLoaded:true}],
      });
      const document=model.createDocument(),p=document.profiles[0],reports=[];
      let udp;
      try {
        const socket=load("node:dgram").createSocket("udp4");
        let sequence=0;
        const frames=[[1,88],[6,63],[7,74],[8,45]].map(([device,count])=>{
          const frame=Buffer.alloc(20+count*3,77);
          frame.write("OVRLED02");frame.writeUInt32LE(count,12);frame.writeUInt32LE(device,16);
          if(device===6) for(const [index,rgb] of [[0,[0,255,0]],[21,[0,0,255]],[42,[255,0,0]],[60,[255,255,0]]]) frame.set(rgb,20+index*3);
          return frame;
        });
        const labels=Buffer.alloc(1704);
        labels.write('OGULNK01');labels.writeUInt32LE(7,12);labels.writeUInt32LE(1,16);labels.writeUInt32LE(3,20);
        for(let i=0;i<3;i++) {
          const offset=24+i*560,name=['BIAS','TC','ABS'][i],value=['54.2','3','2'][i];
          labels[offset]=1;labels[offset+1]=1;labels[offset+2]=8;labels[offset+3]=value.length;
          labels.write(value,offset+8);labels[offset+40]=name.length;labels.write(name,offset+41);
        }
        frames.push(labels);
        udp=setInterval(()=>{++sequence;for(const frame of frames){frame.writeUInt32LE(sequence,8);socket.send(frame,29543,"127.0.0.1");}},50);
        try {
          for(const wheel of [...wheelModels,{...custom,screenHeight:576}]) {
            const item={...createSpatialOverlay(),enabled:true,wheelModel:wheel.id,wheelName:wheel.name,
              wheelUltraLink:wheel.id==='artemis',
              wheelLights:["hyper-p1","ascher-artura","artemis","x29-plus"].includes(wheel.id),url,width:512,height:288,widthMeters:.3};
            if(captureDirectory && wheel.id==="ascher-artura") {item.width=1024;item.height=608;item.y=0;item.z=-.45;}
            p.spatialOverlays={enabled:true,pixelBudgetMP:60,items:[item]};
            controller.update(document);
            const until=Date.now()+10000;let status;
            do {
              await new Promise(resolve=>setTimeout(resolve,50));
              status=controller.status("iracing").items[0];
              if(status?.source?.displaying && (!item.wheelLights || status.ledConnected) && (!item.wheelUltraLink || status.ultraLinkConnected))break;
            } while(Date.now()<until);
            if(!status?.source?.displaying || (item.wheelLights && !status.ledConnected))throw Error(wheel.name+": "+JSON.stringify(controller.status("iracing")));
            if(item.wheelUltraLink && (!status.ultraLinkConnected || status.ultraLinkModes.join(',')!=='BIAS,TC,ABS'))
              throw Error('Artemis UltraLink properties did not reach the overlay controller.');
            if(captureDirectory && wheel.id==="ascher-artura") await new Promise(resolve=>setTimeout(resolve,2000));
            if(!wheel.screenHeight && electron.BrowserWindow.getAllWindows().some(win=>win.webContents.getURL()===new URL(url).href))
              throw Error("Screenless wheel loaded the saved dashboard URL.");
            if(wheel.id==="hyper-p1") {
              const browserId=()=>electron.BrowserWindow.getAllWindows().find(win=>win.webContents.getURL()===new URL(url).href)?.id;
              const original=browserId();
              if(!original)throw Error("Wheel browser not found.");
              item.fps=5;item.wheelLights=false;
              controller.update(document);
              const until=Date.now()+3000;
              while(Date.now()<until && electron.BrowserWindow.fromId(original)?.webContents.getFrameRate()!==5)
                await new Promise(resolve=>setTimeout(resolve,30));
              if(!original || browserId()!==original || electron.BrowserWindow.fromId(original)?.webContents.getFrameRate()!==5)
                throw Error("Changing FPS or LED settings restarted the wheel source.");
              // The same physical model can serve a second cockpit overlay.
              p.spatialOverlays.items.push({...item,id:crypto.randomUUID(),x:.4});
              controller.update(document);
              const readyBy=Date.now()+5000;
              while(Date.now()<readyBy && !controller.status("iracing").items.every(s=>s.source?.displaying))
                await new Promise(resolve=>setTimeout(resolve,50));
              if(!controller.status("iracing").items.every(s=>s.source?.displaying))throw Error("Second wheel did not display.");
            }
            reports.push(wheel.name);
          }
        } finally { clearInterval(udp);socket.close(); }
      } finally {controller.close();}
      return reports;
    },{root,dir,bin,url:"http://127.0.0.1:"+server.address().port,captureDirectory});
    if(captureDirectory) for(const eye of ["left","right"])
      await fs.access(path.join(captureDirectory,`ascher-artura-${eye}.ppm`));
    console.log("Electron, native host, stereo renderer and SimHub loopback passed for",results.join(", "));
  } finally {
    if(app)await app.close();
    if(receiver){receiver.kill();if(receiver.exitCode===null)await new Promise(resolve=>receiver.once("close",resolve));}
    await new Promise(resolve=>server.close(resolve));
    await fs.rm(dir,{recursive:true,force:true,maxRetries:8,retryDelay:100});
  }
})().catch(e=>{console.error(e);process.exitCode=1;});
