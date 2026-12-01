import assert from 'node:assert/strict';
import { createSocket } from 'node:dgram';
import { once } from 'node:events';
import test from 'node:test';
import receiver from '../desktop/wheel-lights.cjs';

function ultraPacket(sequence, name='BIAS', value='54.2') {
  const packet=Buffer.alloc(1704);
  packet.write('OGULNK01');packet.writeUInt32LE(sequence,8);packet.writeUInt32LE(7,12);
  packet.writeUInt32LE(1,16);packet.writeUInt32LE(3,20);
  for(let i=0;i<3;i++) {
    const offset=24+i*560;
    packet[offset]=1;packet[offset+1]=1;packet[offset+2]=8;
    packet[offset+3]=Buffer.byteLength(value);packet.write(value,offset+8);
    packet[offset+40]=Buffer.byteLength(name);packet.write(name,offset+41);
  }
  return packet;
}

test('UltraLink snapshots share the loopback receiver, preserve text, reject malformed data and expire independently', async t => {
  let clock=0,socket;
  const lights=receiver.createWheelLights({port:0,now:()=>clock,openSocket:()=>socket=createSocket('udp4')});
  const sender=createSocket('udp4');t.after(()=>{sender.close();lights.close();});
  lights.setEnabled(true);await once(socket,'listening');
  const send=async packet=>{const done=once(socket,'message');sender.send(packet,socket.address().port,'127.0.0.1');await done;};
  await send(ultraPacket(0xffffffff));
  assert.equal(lights.sampleUltraLink('artemis').encoders[0].value,'54.2');
  await send(ultraPacket(0,'Überholen',''));
  assert.equal(lights.sampleUltraLink(7).encoders[0].names[0],'Überholen');
  assert.equal(lights.sampleUltraLink(7).encoders[0].value,'');
  await send(ultraPacket(0xffffffff,'old'));
  for(const mutate of [p=>p.subarray(0,1703),p=>{p[24+40]=65;return p;},
    p=>{p[25]=9;return p;},p=>{p[28]=1;return p;},p=>{p[26]=0;return p;},
    p=>{p[41+24]=0xff;return p;},p=>{p[41+24]=10;return p;},
    p=>{p[24]=0;return p;},p=>{p[24+8+4]=1;return p;},
    p=>{p[24+41+4]=1;return p;},p=>{p[26]=1;p[24+40+65]=1;p[24+41+65]=65;return p;},
    p=>{p.writeUInt32LE(8,12);return p;},p=>{p.writeUInt32LE(3,16);return p;}])
    await send(mutate(ultraPacket(1)));
  assert.equal(lights.sampleUltraLink(7).encoders[0].names[0],'Überholen');
  assert.equal(lights.sample(7),null,'UltraLink does not manufacture RGB samples');
  assert.equal(lights.sampleUltraLink(8),null);
  clock=2001;assert.ok(lights.sampleUltraLink(7),'one missed heartbeat does not flicker labels');
  clock=2501;assert.equal(lights.sampleUltraLink(7),null);
  const disabled=ultraPacket(0);disabled.writeUInt32LE(0,16);disabled.fill(0,24);
  await send(disabled);
  assert.equal(lights.sampleUltraLink(7).available,false,'explicit unavailable state clears retained labels');
  lights.setEnabled(false);assert.equal(lights.sampleUltraLink(7),null);
});

test('SimHub loopback receiver isolates models, validates frames, handles sequence wrap and expires colors', async t => {
  let clock = 0, socket;
  const lights = receiver.createWheelLights({ port: 0, now: () => clock, openSocket() {
    socket = createSocket('udp4');
    return socket;
  } });
  const sender = createSocket('udp4');
  t.after(() => { sender.close(); lights.close(); });
  assert.equal(socket, undefined);
  lights.setEnabled(true);
  await once(socket, 'listening');
  const send = async (model, sequence, color, count = 88, legacy = false) => {
    const header = legacy ? 16 : 20;
    const packet = Buffer.alloc(header + count * 3, color);
    packet.write(legacy ? 'AGLED001' : 'OVRLED02');
    packet.writeUInt32LE(sequence, 8);
    packet.writeUInt32LE(count, 12);
    if (!legacy) packet.writeUInt32LE(model, 16);
    const received = once(socket, 'message');
    sender.send(packet, socket.address().port, '127.0.0.1');
    await received;
  };
  await send(1, 0xffffffff, 4);
  await send(1, 0, 8);
  await send(1, 0xffffffff, 6);
  await send(1, 1, 7, 88, true);
  await send(1, 1, 7, 87);
  await send(4, 2, 9, 76);
  await send(6, 1, 11, 63);
  await send(6, 2, 12, 35);
  await send(7, 1, 13, 63);
  assert.equal(lights.sample(7), null);
  await send(7, 2, 14, 74);
  await send(8, 3, 15, 45);
  await send(8, 4, 16, 62); // The older X29/GXL is not an X29+.
  assert.deepEqual(lights.sample('hyper-p1'), Buffer.alloc(264, 8));
  assert.deepEqual(lights.sample(4), Buffer.alloc(228, 9));
  assert.deepEqual(lights.sample('ascher-artura'), Buffer.alloc(189, 11));
  assert.deepEqual(lights.sample('artemis'), Buffer.alloc(222, 14));
  assert.deepEqual(lights.sample('x29-plus'), Buffer.alloc(135, 15));
  assert.equal(lights.sample(2), null);
  clock = 1001;
  assert.equal(lights.sample(1), null);
  assert.equal(lights.sample(6), null);
  assert.equal(lights.sample(7), null);
  assert.equal(lights.sample(8), null);
  await send(1, 0, 2, 88, true);
  assert.deepEqual(lights.sample(1), Buffer.alloc(264, 2));
  lights.setEnabled(false);
  assert.equal(lights.sample(1), null);
});
