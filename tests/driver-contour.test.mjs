import test from "node:test";
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";

const sub = (a, b) => a.map((v, i) => v - b[i]);
const dot = (a, b) => a.reduce((sum, v, i) => sum + v * b[i], 0);
const norm = a => Math.sqrt(dot(a, a));

for (const model of ["artemis", "x29-plus", "ascher-artura", "fpe2"]) {
  test(`${model} neutral forearm remains straight until the wrist transition`, async () => {
    const bytes = await readFile(new URL(`../assets/drivers/${model}.agd`, import.meta.url));
    assert.equal(bytes.toString("ascii", 0, 8), "AGDRVR1\0");
    const [version, vertices, indices, joints, poses] =
      Array.from({ length: 5 }, (_, i) => bytes.readUInt32LE(8 + i * 4));
    assert.ok(version >= 5 && version <= 6);
    assert.equal(poses, 241);
    const palettes = 36 + vertices * 68 + indices * 4;
    const metadata = palettes + poses * joints * 48 + poses * 96;
    const width = bytes.readFloatLE(metadata);
    const landmarks = metadata + 32 + joints * 4 + 120 * 168;
    const point = offset => Array.from({ length: 3 }, (_, axis) => bytes.readFloatLE(offset + axis * 4));
    const rings = [new Map(), new Map()];
    for (let i = 0; i < vertices; i++) {
      const offset = 36 + i * 68;
      if (bytes.readFloatLE(offset + 32) !== 1) continue;
      const rest = point(offset);
      const side = rest[0] > 0 ? 0 : 1;
      const uv = Math.round(bytes.readFloatLE(offset + 28) * 100000);
      if (uv < 56000) continue; // upper-arm rings can project onto the forearm line
      const position = [0, 0, 0];
      for (let weight = 0; weight < 4; weight++) {
        const joint = bytes.readUInt32LE(offset + 36 + weight * 4);
        const factor = bytes.readFloatLE(offset + 52 + weight * 4) * width;
        const matrix = palettes + (120 * joints + joint) * 48;
        for (let axis = 0; axis < 3; axis++) {
          const row = matrix + axis * 16;
          position[axis] += factor * (dot(point(row), rest) + bytes.readFloatLE(row + 12));
        }
      }
      const ring = rings[side].get(uv) ?? [];
      ring.push(position);
      rings[side].set(uv, ring);
    }
    for (let side = 0; side < 2; side++) {
      const elbow = point(landmarks + side * 84 + 12).map(v => v * width);
      const wrist = point(landmarks + side * 84 + 24).map(v => v * width);
      const shaft = sub(wrist, elbow), length = norm(shaft), axis = shaft.map(v => v / length);
      let checked = 0;
      for (const ring of rings[side].values()) {
        const center = [0, 1, 2].map(a => ring.reduce((sum, p) => sum + p[a], 0) / ring.length);
        const offset = sub(center, elbow), along = dot(offset, axis);
        // Leave the actual elbow crease and the final cuff flexible. The
        // former 110mm cuff blend bent the middle of the forearm by 20mm.
        if (along < .05 || along > length - .04) continue;
        const deviation = norm(offset.map((v, a) => v - along * axis[a]));
        assert.ok(deviation < .006, `${model} side ${side}: false forearm bend ${(deviation * 1000).toFixed(2)}mm`);
        checked++;
      }
      assert.ok(checked >= 20, "measured the full forearm shaft rather than only the endpoints");
    }
  });
}
