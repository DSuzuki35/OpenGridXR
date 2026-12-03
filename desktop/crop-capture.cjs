'use strict';
const fs = require('node:fs/promises');
const path = require('node:path');
const {spawn: spawnProcess} = require('node:child_process');
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));

async function readBounded(file, limit) {
  const handle = await fs.open(file, 'r');
  try {
    if ((await handle.stat()).size > limit) throw new Error('Crop screenshot exceeds its size limit.');
    const bytes = Buffer.alloc(limit + 1);
    const {bytesRead} = await handle.read(bytes, 0, bytes.length, 0);
    if (bytesRead > limit) throw new Error('Crop screenshot exceeds its size limit.');
    return bytes.subarray(0, bytesRead);
  } finally { await handle.close(); }
}

function validateMetadata(meta, game) {
  if (meta?.version === 1 && typeof meta.error === 'string')
    throw new Error(meta.error.slice(0, 500));
  const crop = meta?.crop;
  if (meta?.version !== 1 || meta.game !== game || !['left', 'right'].includes(meta.eye) ||
      ![meta.width, meta.height].every(n => Number.isInteger(n) && n > 0 && n <= 4096) ||
      !crop || !['left', 'right', 'top', 'bottom'].every(k => Number.isFinite(crop[k]) && crop[k] >= 0 && crop[k] <= 40.0001) ||
      crop.left + crop.right > 70.0001 || crop.top + crop.bottom > 70.0001)
    throw new Error('Invalid crop screenshot metadata. Update the OpenXR connection in Setup and restart the sim.');
  // OpenXR FOV angles are floats. Remove sub-pixel rounding noise at zero
  // and at the allowed axis limit without reducing editable 0.1% precision.
  return Object.fromEntries(['left', 'right', 'top', 'bottom'].map(key => [key, Math.min(40, Number(crop[key].toFixed(4)))]));
}

function createCropCapture({directory, executable, configPath, getOutput = () => null,
  spawn = spawnProcess, timeoutMs = 8000, pollMs = 50}) {
  let active = null, nextId = Date.now();
  function close() {
    if (!active) return;
    active.cancelled = true;
    if (active.child?.exitCode === null) active.child.kill();
  }
  async function capture(game) {
    if (!['lmu', 'iracing'].includes(game)) throw new Error('Invalid screenshot game.');
    if (active) throw new Error('A crop screenshot is already in progress.');
    const request = active = {cancelled: false, child: null};
    const id = String(++nextId), base = path.join(directory, id);
    let childError, writeError, observedExit = false, responseReceived = false;
    const started = Date.now();
    try {
      await fs.mkdir(directory, {recursive: true});
      if (request.cancelled) throw new Error('Crop screenshot cancelled.');
      const output = getOutput(game);
      if (output && output.exitCode === null && output.stdin?.writable && !output.stdin.destroyed) {
        // Only a fixed numeric command reaches our own inherited pipe. Paths
        // are chosen by the main process at launch, never by the renderer.
        output.stdin.write(`snapshot ${id}\n`, error => { writeError = error; });
      } else {
        request.child = spawn(executable, ['--config', configPath, '--game', game,
          '--snapshot-dir', directory, '--snapshot', id],
        {windowsHide: true, stdio: ['ignore', 'ignore', 'ignore']});
        request.child.on('error', error => { childError = error; });
      }
      while (Date.now() - started < timeoutMs) {
        if (request.cancelled) throw new Error('Crop screenshot cancelled.');
        if (writeError) throw new Error(`Could not request an eye screenshot: ${writeError.message}`);
        if (childError) throw new Error(`Could not start eye capture: ${childError.message}`);
        let json;
        try { json = await readBounded(`${base}.json`, 8192); }
        catch (error) { if (error.code !== 'ENOENT') throw error; }
        if (json) {
          responseReceived = true;
          let meta;
          try { meta = JSON.parse(json.toString('utf8')); }
          catch { throw new Error('Invalid crop screenshot response.'); }
          const crop = validateMetadata(meta, game);
          const bytes = await readBounded(`${base}.png`, 24 * 1024 * 1024);
          if (bytes.length < 24 || !bytes.subarray(0, 8).equals(Buffer.from('89504e470d0a1a0a', 'hex')) || bytes.toString('ascii', 12, 16) !== 'IHDR')
            throw new Error('Invalid crop screenshot image.');
          if (bytes.readUInt32BE(16) !== meta.width || bytes.readUInt32BE(20) !== meta.height)
            throw new Error('Crop screenshot dimensions do not match its frame.');
          return {dataUrl: `data:image/png;base64,${bytes.toString('base64')}`, width: meta.width, height: meta.height,
            eye: meta.eye, crop, capturedAt: Date.now()};
        }
        if (request.child?.exitCode !== null && request.child?.exitCode !== undefined) {
          // Exit can race the ENOENT result of a read that began just before
          // the helper's final atomic rename. Recheck once after seeing exit.
          if (observedExit) throw new Error('Eye capture stopped without an image. Update the OpenXR connection in Setup, restart the sim in VR, then try again.');
          observedExit = true;
        }
        await delay(pollMs);
      }
      throw new Error('Eye capture timed out. Start the sim in OpenXR mode. If Clean Output was opened separately, close it and try again.');
    } finally {
      // PNG publication precedes the helper's final channel unlock. Give a
      // completed helper its bounded cleanup window instead of killing it
      // with a still-live consumer heartbeat in the game.
      const cleanupUntil = Date.now() + 250;
      while (responseReceived && !request.cancelled && request.child?.exitCode === null && Date.now() < cleanupUntil)
        await delay(10);
      if (request.child?.exitCode === null) request.child.kill();
      await Promise.all(['.png', '.json', '.png.tmp', '.json.tmp'].map(ext => fs.unlink(base + ext).catch(() => {})));
      if (active === request) active = null;
    }
  }
  return {capture, close, directory};
}
module.exports = {createCropCapture};
