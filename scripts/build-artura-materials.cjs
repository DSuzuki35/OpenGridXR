// Called after build-artura-wheel.py creates the reviewed colored v5 mesh.
// Reuses the existing v7 renderer; geometry and all display/LED tags survive.
'use strict';
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict'),crypto=require('node:crypto');
const directory=path.resolve(__dirname,'../assets/wheels');
const read=name=>JSON.parse(fs.readFileSync(path.join(directory,name),'utf8').replace(/^\uFEFF/,''));
const config=read('ascher-artura.materials.json'),colors=read('ascher-artura.colors.json');
const hash=b=>crypto.createHash('sha256').update(b).digest('hex');
const input=fs.readFileSync(path.join(directory,'ascher-artura.agm'));
assert.equal(hash(input),'fda0288273a70d55f8f220eed8105092c4dbc66eb33c0422c8fd4c11a1311729','Rebuild the reviewed v5 source first');
const count=input.readUInt32LE(12),indices=input.readUInt32LE(16),oldAtlas=32+count*36+indices*4;
const vertices=Buffer.from(input.subarray(32,32+count*36)),indexData=input.subarray(32+count*36,oldAtlas);
const tangents=Buffer.alloc(count*16),albedo=Buffer.alloc(256*256*4),material=Buffer.alloc(albedo.length),palette=[];
const tiles=new Map();let display=0;
for(let i=0;i<count;i++){
 const offset=i*36,group=vertices.readFloatLE(offset+32),triangle=Math.floor(i/3);
 const n=[0,1,2].map(a=>vertices.readFloatLE(offset+12+a*4));
 let t=Math.abs(n[2])<.9?[-n[1],n[0],0]:[0,-n[2],n[1]],length=Math.hypot(...t);
 assert.ok(length>0);t=t.map(x=>x/length);
 for(let a=0;a<3;a++)tangents.writeFloatLE(t[a],i*16+a*4);tangents.writeFloatLE(1,i*16+12);
 if(group===200){display++;continue;}
 const u=vertices.readFloatLE(offset+24),v=vertices.readFloatLE(offset+28);
 const x=Math.min(63,Math.max(0,Math.floor(u*64))),y=Math.min(63,Math.max(0,Math.floor(v*64))),oldSlot=Math.floor(y/16)*4+Math.floor(x/16);
 const originalRgb=[...input.subarray(oldAtlas+(y*64+x)*4,oldAtlas+(y*64+x)*4+3)];let rgb=[...originalRgb],kind='blackPlastic';
 const body=config.bodyAssignments.find(b=>triangle>=b.first_triangle&&triangle<b.first_triangle+b.triangles);
 if(group>200)kind='lettering';
 else if(colors.controls.some(c=>triangle>=c.first_triangle&&triangle<c.first_triangle+c.triangles))kind='anodizedColor';
 else if(body?.kind==='rubber'){kind='rubber';rgb=config.blackColors.rubber;}
 else if(oldSlot===4){kind='steel';rgb=[150,155,160];}
 else if(body){
  if(body.body==='Körper17'&&oldSlot===6){kind='blackGlass';rgb=config.blackColors.blackGlass;}
  else{kind='satinBlackAluminium';rgb=config.blackColors.satinBlackAluminium;}
 }
 if(group===0&&(oldSlot===2||oldSlot===0)){kind='lettering';rgb=originalRgb;}
 if(kind==='blackPlastic'&&Math.max(...rgb)<110&&Math.max(...rgb)-Math.min(...rgb)<15)rgb=config.blackColors.blackPlastic;
 const surface=config.classes[kind],key=JSON.stringify([rgb,kind]);
 if(!tiles.has(key)){
  const slot=tiles.size;assert.ok(slot<256);tiles.set(key,slot);
  const sx=(slot%16)*16,sy=Math.floor(slot/16)*16;
  for(let yy=sy;yy<sy+16;yy++)for(let xx=sx;xx<sx+16;xx++){
   const o=(yy*256+xx)*4;albedo.set([...rgb,255],o);
   material.set([128,128,Math.round(surface.roughness*255),Math.round(surface.metalness*255)],o);
  }
  palette.push({slot,rgb,kind,...surface});
 }
 const slot=tiles.get(key);vertices.writeFloatLE(((slot%16)*16+8)/256,offset+24);vertices.writeFloatLE((Math.floor(slot/16)*16+8)/256,offset+28);
}
assert.equal(display,42);
for(let i=0;i<count;i++){
 const old=32+i*36,p=i*36;assert.ok(input.subarray(old,old+24).equals(vertices.subarray(p,p+24)),'Positions/normals must survive');
 assert.equal(input.readFloatLE(old+32),vertices.readFloatLE(p+32),'LED tag changed');
 if(vertices.readFloatLE(p+32)===200)assert.ok(input.subarray(old+24,old+32).equals(vertices.subarray(p+24,p+32)),'Display UV changed');
}
const header=Buffer.from(input.subarray(0,32));header.writeUInt32LE(7,8);header.writeUInt32LE(256,20);header.writeUInt32LE(256,24);
const output=Buffer.concat([header,vertices,indexData,tangents,albedo,material]);
const manifest=read('ascher-artura.conversion.json');
Object.assign(manifest,{version:7,tangent_stride:16,sha256:hash(output),bytes:output.length,atlas:[256,256]});
Object.assign(manifest.materials,{type:'Tangent-space normal / roughness / metallic atlas',count:palette.length,palette:'Owner-confirmed aluminium, anodized controls, plastic and rubber',material_config:'ascher-artura.materials.json',material_palette:palette});
fs.writeFileSync(path.join(directory,'ascher-artura.agm'),output);
fs.writeFileSync(path.join(directory,'ascher-artura.conversion.json'),JSON.stringify(manifest,null,2)+'\n');
console.log(JSON.stringify({sha256:manifest.sha256,bytes:output.length,palette:palette.length,geometryAndDisplayPreserved:true}));
