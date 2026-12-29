import test from "node:test";
import assert from "node:assert/strict";
import { EventEmitter } from "node:events";
import { PassThrough } from "node:stream";
import { createRequire } from "node:module";
const { createTelemetry, validateRecord } = createRequire(import.meta.url)("../desktop/telemetry.cjs");
const packet = () => ({ schemaVersion: 1, game: "iracing", source: "iracing-sdk", status: "live", connected: true, stale: false, sequence: 1, timestampMs: 1000, ageMs: 0, data: { speedMps: 60, gear: 3, rpm: 8000, throttle: 0.5, brake: 0, clutch: 0, fuelLiters: 30, lap: 2, lapsCompleted: 1, lapTimeSeconds: 20, lastLapSeconds: 90, bestLapSeconds: 90, flags: { yellow: false, blue: false, green: true, white: false, checkered: false, red: false, black: false }, inPits: false }, reason: null });
function fixture() {
  let clock = 1000; const children = [];
  const controller = createTelemetry({ executable: "fixture.exe", checkFile: async () => {}, now: () => clock,
    spawnProcess: (_, args, opts) => {
      assert.equal(opts.windowsHide, true);
      const child = new EventEmitter(); child.stdout = new PassThrough(); child.stderr = new PassThrough(); child.stdin = new PassThrough(); child.args = args; child.killed = false; child.kill = () => { child.killed = true; }; children.push(child); return child;
    } });
  return { controller, children, advance: (ms) => { clock += ms; } };
}
test('LMU source failures retain diagnostic reasons and explain the next step', async () => {
  const f=fixture(), on={enabled:true,updateHz:20};
  try {
    await f.controller.status('lmu',on);
    for(const [reason, guidance] of [
      ['no-player-vehicle',/player car.*session/i],
      ['mapping-access-denied',/Windows denied.*permissions/i],
      ['mapping-not-found',/shared memory.*plugins/i],
    ]) {
      const record=packet();Object.assign(record,{game:'lmu',source:'lmu-native',status:'disconnected',connected:false,reason});
      for(const key of Object.keys(record.data))record.data[key]=key==='flags'?Object.fromEntries(Object.keys(record.data.flags).map(flag=>[flag,null])):null;
      f.children[0].stdout.write(JSON.stringify(record)+'\n');
      const status=await f.controller.status('lmu',on);
      assert.equal(status.record.reason,reason);
      assert.match(status.message,guidance);
      assert.equal(status.record.data.speedMps,null);
    }
  } finally { f.controller.close(); }
});
test('acceleration telemetry preserves SI values and rejects nonfinite/out-of-range channels',()=>{
  const record=packet();record.data.lateralAccelMps2=4.5;record.data.longitudinalAccelMps2=-6;record.data.verticalAccelMps2=null;
  assert.equal(validateRecord(record,'iracing').data.longitudinalAccelMps2,-6);
  for(const value of [Infinity,NaN,201,'6']){record.data.lateralAccelMps2=value;assert.throws(()=>validateRecord(record,'iracing'),/acceleration/);}
});

test('telemetry exposes bounded per-game car identities and physical wheel radians',()=>{
  const r=packet();
  Object.assign(r.data,{carId:'iracing-42',carName:'Test GT',steeringRadians:-2.5});
  const data=validateRecord(r,'iracing').data;
  assert.equal(data.carId,'iracing-42');assert.equal(data.carName,'Test GT');assert.equal(data.steeringRadians,-2.5);
  for(const [key,value] of [['carId','../other'],['carId','lmu-00'],['carName','Test\nGT'],['steeringRadians',27]]) {
    const bad=structuredClone(r);bad.data[key]=value;assert.throws(()=>validateRecord(bad,'iracing'));
  }
});

test('benchmark environment fields preserve units, categories and unknown visibility',()=>{
  const record=packet();Object.assign(record.data,{airTempC:22,trackTempC:35,rainIntensity:.2,cloudCover:'partly-cloudy',trackWetness:null,trackWetnessState:'mostly-dry',sessionTimeSeconds:120,timeOfDaySeconds:72000,solarAltitudeRadians:-.1,carsNearby:3,carsNearbyRadiusMeters:100,carsNearbyMethod:'track-distance',carsVisible:null,trackName:'Test circuit',sessionId:'iracing-42-1'});
  const parsed=validateRecord(record,'iracing').data;
  for(const key of ['airTempC','trackTempC','rainIntensity','cloudCover','trackWetness','trackWetnessState','sessionTimeSeconds','timeOfDaySeconds','solarAltitudeRadians','carsNearby','carsNearbyRadiusMeters','carsNearbyMethod','carsVisible','trackName','sessionId'])assert.deepEqual(parsed[key],record.data[key],key);
  for(const [key,value] of [['rainIntensity',2],['carsNearby',1.5],['carsNearby',-1],['airTempC',NaN],['timeOfDaySeconds',90000],['cloudCover',.5],['trackWetness',7],['carsNearbyMethod','visible'],['trackName','bad\nname']]) {
    const bad=structuredClone(record);bad.data[key]=value;assert.throws(()=>validateRecord(bad,'iracing'),/telemetry|context/i,key);
  }
  assert.equal(validateRecord(packet(),'iracing').data.carsVisible,undefined,'older helpers remain compatible');
});
test("telemetry is demand-driven, rate bounded, stale after silence and stopped without consumers", async () => {
  const f = fixture(); const on = { enabled: true, updateHz: 20 };
  try {
    assert.equal((await f.controller.status("iracing")).running, false);
    assert.equal(f.children.length, 0);
    await f.controller.status("iracing", on);
    assert.deepEqual(f.children[0].args, ["--game", "iracing", "--rate", "20"]);
    f.children[0].stdout.write(JSON.stringify(packet()) + "\n");
    assert.equal((await f.controller.status("iracing", on)).record.data.speedMps, 60);
    f.advance(1600);
    assert.equal((await f.controller.status("iracing", on)).record.status, "stale");
    f.advance(2100); f.controller.reap();
    assert.equal(f.children[0].killed, true);
    await assert.rejects(f.controller.status("iracing", { enabled: true, updateHz: 31 }));
    await assert.rejects(f.controller.status("other", on));
  } finally { f.controller.close(); }
});
test("malformed and oversized telemetry stops the helper, with bounded restart backoff", async () => {
  const f = fixture(), on = { enabled: true, updateHz: 20 };
  try {
    await f.controller.status("iracing", on);
    f.children[0].stdout.write("x".repeat(16385));
    assert.equal(f.children[0].killed, true);
    await f.controller.status("iracing", on); assert.equal(f.children.length, 1);
    f.advance(5100); await f.controller.status("iracing", on);
    const wrong = packet(); wrong.data.rpm = "9000";
    f.children[1].stdout.write(JSON.stringify(wrong) + "\n");
    assert.equal(f.children[1].killed, true);
    const impossible = packet(); impossible.stale = true;
    assert.throws(() => validateRecord(impossible, "iracing"));
  } finally { f.controller.close(); }
});
test("telemetry controls rate replacement and rejects fixture data in normal operation", async () => {
  const f = fixture();
  try {
    await f.controller.status("iracing", { enabled: true, updateHz: 20 });
    await f.controller.status("iracing", { enabled: true, updateHz: 10 });
    assert.equal(f.children[0].killed, true); assert.equal(f.children.length, 2);
    const record = packet(); record.testData = true;
    f.children[1].stdout.write(JSON.stringify(record) + "\n");
    assert.equal(f.children[1].killed, true);
    assert.equal((await f.controller.status("iracing")).record, null);
  } finally { f.controller.close(); }
});
test("a dashboard can identify the car at 1 Hz and share the active telemetry reader", async () => {
  const f = fixture();
  try {
    assert.equal(await f.controller.currentCar("iracing"), null);
    assert.deepEqual(f.children[0].args, ["--game","iracing","--rate","1"]);
    const packetWithCar = packet();
    Object.assign(packetWithCar.data, {carId:"iracing-123",carName:"Test car"});
    f.children[0].stdout.write(JSON.stringify(packetWithCar) + "\n");
    assert.deepEqual(await f.controller.currentCar("iracing"), {id:"iracing-123",name:"Test car"});
    const outside = structuredClone(packetWithCar); outside.sequence++; outside.data.inCar = false;
    f.children[0].stdout.write(JSON.stringify(outside) + "\n");
    assert.deepEqual(await f.controller.currentCar("iracing"), {id:"iracing-123",name:"Test car",inCar:false}, "a loaded car can be empty");
    f.advance(1600);
    assert.equal(await f.controller.currentCar("iracing"), null, "silence expires the car identity");
    await f.controller.status("iracing", {enabled:true,updateHz:20});
    assert.equal(f.children[0].killed, true);
    await f.controller.currentCar("iracing");
    assert.equal(f.children.length, 2, "an active telemetry view retains its requested rate");
    await f.controller.status("iracing", {enabled:false,updateHz:20});
    assert.deepEqual(f.children.at(-1).args, ["--game","iracing","--rate","1"]);
    f.advance(3000); f.controller.reap();
    assert.equal(f.children.at(-1).killed, true);
  } finally { f.controller.close(); }
});

test("driving is known for a car the sim does not name, such as LMU before 1.42", async () => {
  const f = fixture();
  try {
    await f.controller.currentCar("lmu");
    const send = (sequence, data) => {
      const record = packet(); record.game = "lmu"; record.source = "lmu-native"; record.sequence = sequence; Object.assign(record.data, data);
      f.children[0].stdout.write(JSON.stringify(record) + "\n");
    };
    send(2, { inCar: true });
    assert.deepEqual(await f.controller.currentCar("lmu"), { inCar: true });
    send(3, { inCar: false });
    assert.equal(await f.controller.currentCar("lmu"), null);
    send(4, { inCar: true, carId: "lmu-74657374206774", carName: "Test GT" });
    assert.deepEqual(await f.controller.currentCar("lmu"), { id: "lmu-74657374206774", name: "Test GT" });
  } finally { f.controller.close(); }
});
