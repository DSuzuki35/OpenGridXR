const dgram = require('node:dgram');
const { performance } = require('node:perf_hooks');

// oVRlay's SimHub observer sends the final physical colors, independently per device.
const models = new Map(['hyper-p1', 'hyper-sl', 'gxl', 'gt-max', 'fpe2', 'ascher-artura', 'artemis', 'x29-plus'].map((name, i) => [name, i + 1]));
const counts = [0, 88, 86, 62, 76, 66, 63, 74, 45];
const staleMs = 1000;
// The producer heartbeats once a second; tolerate one missed UDP packet.
const ultraLinkStaleMs = 2500;
const utf8 = new TextDecoder('utf-8', { fatal: true });

function decodeUltraLink(packet) {
  if(packet.length!==1704 || packet.toString('latin1',0,8)!=='OGULNK01' ||
     packet.readUInt32LE(12)!==7 || packet.readUInt32LE(16)>1 || packet.readUInt32LE(20)!==3) return null;
  const available=packet.readUInt32LE(16)===1,encoders=[];
  const text=(offset,length,limit)=>{
    if(length>limit)throw Error('Oversized wheel text');
    for(let i=length;i<limit;i++)if(packet[offset+i]!==0)throw Error('Invalid wheel text padding');
    const value=utf8.decode(packet.subarray(offset,offset+length));
    if(/[\u0000-\u001f\u007f-\u009f]/.test(value))throw Error('Invalid wheel text');
    return value;
  };
  try {
    for(let i=0;i<3;i++) {
      const offset=24+i*560,enabled=packet[offset],mode=packet[offset+1],count=packet[offset+2];
      if(enabled>1 || count>8 || mode>count || (enabled && (!available || !mode)) ||
         (!enabled && (mode || count || packet[offset+3])) ||
         packet.readUInt32LE(offset+4)!==0)return null;
      const value=text(offset+8,packet[offset+3],32),names=[];
      for(let j=0;j<8;j++) {
        const start=offset+40+j*65;
        if((!enabled || j>=count) && packet[start])return null;
        names.push(text(start+1,packet[start],64));
      }
      encoders.push({enabled:enabled===1,mode,count,names,value});
    }
  } catch { return null; }
  return {model:7,sequence:packet.readUInt32LE(8),available,encoders};
}

function decodeFrame(packet) {
  if (packet.length < 16) return null;
  const signature = packet.toString('latin1', 0, 8);
  const legacy = signature === 'AGLED001';
  if (!legacy && (signature !== 'OVRLED02' || packet.length < 20)) return null;
  const model = legacy ? 1 : packet.readUInt32LE(16);
  const count = counts[model];
  const header = legacy ? 16 : 20;
  if (!count || count !== packet.readUInt32LE(12) || packet.length !== header + count * 3) return null;
  return { model, sequence: packet.readUInt32LE(8), legacy, rgb: packet.subarray(header) };
}

function createWheelLights({ port = 29543, openSocket = () => dgram.createSocket('udp4'), now = () => performance.now() } = {}) {
  const latest = new Map(), latestUltraLink = new Map();
  let socket, retry, enabled = false, error = '';

  function disconnect() {
    clearTimeout(retry);
    latest.clear();
    latestUltraLink.clear();
    if (socket) {
      const old = socket;
      socket = undefined;
      old.close();
    }
  }
  function connect() {
    const candidate = openSocket();
    socket = candidate;
    candidate.on('message', (packet, source) => {
      if (socket !== candidate || source.address !== '127.0.0.1') return;
      const ultraLink=decodeUltraLink(packet);
      if(ultraLink) {
        const time=now(),prev=latestUltraLink.get(ultraLink.model);
        if(prev && time-prev.time<=ultraLinkStaleMs) {
          const distance=(ultraLink.sequence-prev.sequence)>>>0;
          if(distance===0 || distance>=0x80000000)return;
        }
        latestUltraLink.set(ultraLink.model,{...ultraLink,time});
        return;
      }
      const frame = decodeFrame(packet);
      if (!frame) return;
      const time = now();
      const prev = latest.get(frame.model);
      if (prev && time - prev.time <= staleMs) {
        if (frame.legacy && !prev.legacy) return;
        const distance = (frame.sequence - prev.sequence) >>> 0;
        if (frame.legacy === prev.legacy && (distance === 0 || distance >= 0x80000000)) return;
      }
      latest.set(frame.model, { ...frame, time });
    });
    candidate.once('listening', () => { if (socket === candidate) error = ''; });
    candidate.on('error', failure => {
      if (candidate !== socket) return;
      error = failure.code === 'EADDRINUSE'
        ? 'Local LED port 29543 is busy. Close the other oVRlay or OpenGrid lights receiver.'
        : 'Cannot listen for SimHub on this PC. Retrying the local LED connection.';
      disconnect();
      if (enabled) retry = setTimeout(connect, 3000).unref();
    });
    candidate.bind(port, '127.0.0.1');
    candidate.unref();
  }
  function close() {
    enabled = false;
    error = '';
    disconnect();
  }
  return {
    get error() { return error; },
    setEnabled(value) {
      if (!value) return close();
      if (enabled) return;
      enabled = true;
      connect();
    },
    sample(kind) {
      const frame = latest.get(models.get(kind) ?? kind);
      return frame && now() - frame.time <= staleMs ? frame.rgb : null;
    },
    sampleUltraLink(kind) {
      const frame=latestUltraLink.get(models.get(kind) ?? kind);
      return frame && now()-frame.time<=ultraLinkStaleMs ? frame : null;
    },
    close,
  };
}

module.exports = { createWheelLights };
