import { test } from "node:test";
import assert from "node:assert/strict";
import {
  sessionState,
  validateManifest,
  outputArgs,
  assertSavedOutputProfile,
} from "../desktop/runtime.cjs";
import { createProfile, parseProfile, validateProfile } from "../src/model.mjs";
import { toRuntimeIni } from '../desktop/runtime-config.cjs';
test("stale or dead session status cannot claim a connected headset", () => {
  const s = {
    pid: 42,
    updatedUnixMs: 50000,
    active: true,
    game: "iracing",
    frames: 20,
  };
  assert.equal(sessionState(s, 60001, () => true).active, false);
  assert.equal(sessionState(s, 50001, () => false).active, false);
  assert.equal(
    sessionState({ ...s, active: false }, 50001, () => true).active,
    false,
  );
  assert.equal(sessionState(s, 50001, () => true).active, true);
  assert.equal(
    sessionState({ ...s, updatedUnixMs: 999999 }, 50001, () => true).active,
    false,
  );
});
test("launch rejects saved profile whose unsaved selection would use another runtime profile", () => {
  const a = createProfile("iracing"),
    b = createProfile("iracing");
  a.stream.preserveFullFrame = true;
  b.stream.preserveFullFrame = true;
  const doc = {
    version: 1,
    selectedProfileId: a.id,
    profiles: [a, b],
    activeProfiles: { iracing: a.id },
  };
  assert.throws(
    () => assertSavedOutputProfile(doc, b),
    /save.*select|selected.*saved/i,
  );
  assert.doesNotThrow(() => assertSavedOutputProfile(doc, a));
});
test("capture-card output uses selected physical monitor and fullscreen without scaling canvas", () => {
  const p = createProfile("iracing");
  p.stream.displayId = "2";
  p.stream.fullscreen = true;
  const displays = [
    {
      id: "1",
      primary: true,
      bounds: { x: 0, y: 0, width: 2560, height: 1440 },
    },
    {
      id: "2",
      primary: false,
      bounds: { x: -3840, y: 0, width: 3840, height: 2160 },
    },
  ];
  assert.deepEqual(outputArgs(p, displays), [
    "--display",
    "-3840,0,3840,2160",
    "--fullscreen",
  ]);
  Object.assign(p.stream,{idleOutput:"transparent",cockpitOnly:true,outsideCarOutput:"clone",cloneDisplayId:"primary"});
  assert.deepEqual(outputArgs(p,displays).slice(3),["--idle-output","transparent","--outside-car","clone","--clone-display","0,0,2560,1440"]);
  p.stream.cloneDisplayId = "999";
  assert.throws(()=>outputArgs(p,displays),/clone display is unavailable/);
});
test('saved output and clone choices use current monitor positions after restart', () => {
  const profile = createProfile('iracing');
  Object.assign(profile.stream, {displayId:'202', cloneDisplayId:'101', idleOutput:'clone', windowMode:'borderless'});
  const saved = JSON.stringify(profile);
  const before = [
    {id:'101', primary:true, bounds:{x:0,y:0,width:2560,height:1440}},
    {id:'202', primary:false, bounds:{x:2560,y:0,width:1920,height:1080}},
  ];
  assert.deepEqual(outputArgs(parseProfile(saved), before), [
    '--display','2560,0,1920,1080','--window-mode','borderless','--idle-output','clone','--clone-display','0,0,2560,1440',
  ]);
  // Restart with the same displays reordered, moved and a different primary.
  const after = [
    {id:'202', primary:true, bounds:{x:0,y:0,width:1920,height:1080}},
    {id:'101', primary:false, bounds:{x:-3840,y:-300,width:3840,height:2160}},
  ];
  assert.deepEqual(outputArgs(parseProfile(saved), after), [
    '--display','0,0,1920,1080','--window-mode','borderless','--idle-output','clone','--clone-display','-3840,-300,3840,2160',
  ]);
});

test('a missing saved output destination opens on primary without changing the saved choice', () => {
  const profile = createProfile('iracing');
  profile.stream.displayId = '202';
  const saved = JSON.stringify(profile);
  const output = {id:'202', primary:false, bounds:{x:2560,y:0,width:1920,height:1080}};
  const source = {id:'101', primary:true, bounds:{x:0,y:0,width:2560,height:1440}};
  const restored = parseProfile(saved);
  assert.deepEqual(outputArgs(restored, [{...output,id:'303'},source]), [
    '--display','0,0,2560,1440','--fullscreen',
  ]);
  assert.equal(restored.stream.displayId, '202');
  assert.deepEqual(outputArgs(restored, [output,source]), [
    '--display','2560,0,1920,1080','--fullscreen',
  ]);
  assert.throws(() => outputArgs(restored, []), /output display.*available/);
  assert.throws(() => outputArgs(restored, [{...output,id:'303'}]), /output display.*available/);
});

test('a missing clone source never falls back even when the output destination is also missing', () => {
  const profile = createProfile('iracing');
  Object.assign(profile.stream, {displayId:'202', cloneDisplayId:'101', idleOutput:'clone'});
  const saved = JSON.stringify(profile);
  const output = {id:'202', primary:false, bounds:{x:2560,y:0,width:1920,height:1080}};
  const source = {id:'101', primary:true, bounds:{x:0,y:0,width:2560,height:1440}};
  assert.throws(() => outputArgs(parseProfile(saved), [output,{...source,id:'404'}]), /clone display.*unavailable/);
  assert.throws(() => outputArgs(parseProfile(saved), [{...output,id:'303'},{...source,id:'404'}]), /clone display.*unavailable/);
  // An explicit automatic clone selection still follows the primary.
  Object.assign(profile.stream, {displayId:'primary',cloneDisplayId:'primary'});
  assert.deepEqual(outputArgs(parseProfile(JSON.stringify(profile)), [{...output,primary:true}]), [
    '--display','2560,0,1920,1080','--fullscreen','--idle-output','clone','--clone-display','2560,0,1920,1080',
  ]);
});

test("installer accepts only the owned layer manifest and relative DLL filename", () => {
  const m = {
    api_layer: {
      name: "XR_APILAYER_OPENGRIDXR",
      library_path: ".\\OpenGridXR.dll",
    },
  };
  assert.doesNotThrow(() => validateManifest(m));
  assert.throws(() =>
    validateManifest({ api_layer: { ...m.api_layer, name: "FOREIGN_LAYER" } }),
  );
  assert.throws(() =>
    validateManifest({
      api_layer: { ...m.api_layer, library_path: "C:\\Windows\\foreign.dll" },
    }),
  );
});

test('output modes use the selected monitor and legacy profiles preserve fullscreen', () => {
  const p = createProfile('iracing');
  const displays = [{id:'42', primary:true, bounds:{x:-2560,y:0,width:2560,height:1440}}];
  for (const mode of ['fullscreen','windowed','borderless']) {
    p.stream.windowMode = mode;
    assert.deepEqual(outputArgs(p,displays).slice(0,4), ['--display','-2560,0,2560,1440','--window-mode',mode]);
  }
  p.stream.idleOutput = 'hide';
  assert.ok(outputArgs(p,displays).includes('hide'));
  delete p.stream.windowMode;
  p.stream.fullscreen = false;
  assert.ok(!outputArgs(p,displays).includes('--fullscreen'));
});

test('stream crop, 72 FPS and output behavior reach native settings without changing headset crop', () => {
  const p = createProfile('iracing');
  const headsetCrop = {...p.view.crop};
  Object.assign(p.stream, {fps:72, windowMode:'borderless', idleOutput:'hide', cockpitOnly:true,
    outsideCarOutput:'clone', crop:{left:0,right:32.8,top:0,bottom:0}});
  validateProfile(p);
  const ini = toRuntimeIni({profiles:[p],selectedProfileId:p.id});
  for (const line of ['OutputFps=72','OutputWindowMode=borderless','OutputCropRight=32.8',
    'OutputIdleMode=hide','OutputCockpitOnly=1','OutputOutsideMode=clone']) assert.ok(ini.includes(line),line);
  assert.deepEqual(p.view.crop,headsetCrop);
  p.stream.crop.right = 46;
  assert.throws(() => validateProfile(p), /crop/i);
  p.stream.crop.right = 0;
  p.stream.windowMode = 'invalid';
  assert.throws(() => validateProfile(p), /window mode/i);
});
