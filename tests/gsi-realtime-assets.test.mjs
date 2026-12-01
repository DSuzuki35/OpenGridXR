import test from "node:test";
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { readFile } from "node:fs/promises";

const directory = new URL("../assets/wheels/", import.meta.url);

for (const [slug, channelCount, hasScreen] of [["artemis", 74, true], ["x29-plus", 45, false]]) {
  test(`${slug} matches its staging manifest, CAD bounds and light channels`, async () => {
    const report = JSON.parse(await readFile(new URL(`${slug}.conversion.json`, directory)));
    assert.equal(report.file, `${slug}.agm`);
    const bytes = await readFile(new URL(report.file, directory));
    assert.equal(createHash("sha256").update(bytes).digest("hex"), report.sha256);
    assert.equal(report.bytes, bytes.length);
    assert.ok(bytes.length < 100 * 1024 * 1024, "wheel asset remains below the regular GitHub blob limit");
    assert.equal(bytes.toString("ascii", 0, 8), "AGMESH1\0");
    const [version, vertices, indices, width, height, reserved] =
      Array.from({length: 6}, (_, i) => bytes.readUInt32LE(8 + i * 4));
    assert.deepEqual([version, reserved], [7, 0]);
    assert.equal(report.version, version);
    assert.equal(report.tangent_stride, 16);
    assert.equal(report.textures.length, 2);
    assert.deepEqual([vertices, indices], [report.vertices, report.indices]);
    assert.deepEqual([width, height], report.atlas);
    assert.ok(width <= 4096 && height <= 4096 && width > 0 && height > 0);
    assert.equal(bytes.length, 32 + vertices * 52 + indices * 4 + width * height * 8);
    assert.ok(report.triangles >= 155000 && report.triangles <= 165000,
      "retain the compact wheel mesh while refining the three visible rotary knobs");
    assert.equal(report.geometry_refinement.lod, 1);
    assert.equal(report.geometry_refinement.parts.length, 3);
    assert.equal(report.geometry_refinement.texture_density, 1);
    assert.ok(report.geometry_refinement.added_triangles > 5000 &&
      report.geometry_refinement.added_triangles < 11000);
    assert.ok(report.geometry_refinement.parts.every(part =>
      part.source_path.includes(hasScreen ? "/Rotary_Knobs/" : "/Knobs/")));
    assert.equal(report.geometry_refinement.added_triangles,
      report.geometry_refinement.parts.reduce((sum, part) => sum + part.triangles - part.base_triangles, 0));
    assert.equal(indices, report.triangles * 3);
    const groups = new Uint16Array(vertices);
    const bounds = Array.from({length: channelCount}, () => [Infinity, Infinity, -Infinity, -Infinity]);
    const minimum = [Infinity, Infinity, Infinity], maximum = [-Infinity, -Infinity, -Infinity];
    const screen = [];
    for (let vertex = 0; vertex < vertices; ++vertex) {
      const offset = 32 + 36 * vertex;
      for (let axis = 0; axis < 3; ++axis) {
        const value = bytes.readFloatLE(offset + 4 * axis);
        assert.ok(Number.isFinite(value) && Math.abs(value) < 1);
        minimum[axis] = Math.min(minimum[axis], value);
        maximum[axis] = Math.max(maximum[axis], value);
      }
      const normalLength = Math.hypot(bytes.readFloatLE(offset + 12), bytes.readFloatLE(offset + 16),
        bytes.readFloatLE(offset + 20));
      assert.ok(Math.abs(normalLength - 1) < 1e-5);
      const u = bytes.readFloatLE(offset + 24), v = bytes.readFloatLE(offset + 28);
      assert.ok(u >= 0 && u <= 1 && v >= 0 && v <= 1);
      const group = bytes.readFloatLE(offset + 32);
      assert.ok(Number.isInteger(group) && (group === 0 || (hasScreen && group === 200)
        || (group >= 201 && group < 201 + channelCount)));
      groups[vertex] = group;
      if (group >= 201) {
        const box = bounds[group - 201];
        const x = bytes.readFloatLE(offset), y = bytes.readFloatLE(offset + 4);
        box[0] = Math.min(box[0], x);
        box[1] = Math.min(box[1], y);
        box[2] = Math.max(box[2], x);
        box[3] = Math.max(box[3], y);
      }
      if (group === 200) screen.push([u, v]);
    }
    assert.ok(Math.abs(maximum[0] - minimum[0] - 1) < 1e-6);
    assert.deepEqual([minimum, maximum], report.normalized_bounds);
    assert.deepEqual(screen.sort(), hasScreen ? [[0,0],[0,1],[1,0],[1,1]] : []);
    assert.equal(Boolean(report.screen), hasScreen);
    const referencedGroups = new Set();
    for (let triangle = 0; triangle < indices; triangle += 3) {
      const offset = 32 + vertices * 36 + triangle * 4;
      const a = bytes.readUInt32LE(offset), b = bytes.readUInt32LE(offset + 4), c = bytes.readUInt32LE(offset + 8);
      assert.ok(a < vertices && b < vertices && c < vertices);
      assert.equal(groups[a], groups[b]);
      assert.equal(groups[a], groups[c]);
      if (groups[a] >= 201) referencedGroups.add(groups[a] - 201);
    }
    const center = (channel, axis) => (bounds[channel][axis] + bounds[channel][axis + 2]) / 2;
    if (hasScreen) {
      for (let i = 55; i < 69; ++i) assert.ok(center(i, 0) > center(i + 1, 0), "RPM right to left");
      for (let i = 51; i < 54; ++i) assert.ok(center(i, 1) < center(i + 1, 1), "right status bottom to top");
      for (let i = 70; i < 73; ++i) assert.ok(center(i, 1) > center(i + 1, 1), "left status top to bottom");
      for (const first of [24, 32, 40]) {
        assert.ok(center(first, 1) > center(first + 4, 1), "rotary starts at twelve o'clock");
        assert.ok(center(first + 2, 0) > center(first + 6, 0), "rotary increases clockwise");
      }
      for (const first of [0, 12]) {
        assert.ok(center(first + 1, 1) > center(first, 1), "outer upper button first LED is lower");
        assert.ok(center(first + 2, 1) > center(first + 3, 1), "next button first LED is upper");
      }
    } else {
      for (let i = 18; i < 32; ++i) assert.ok(center(i, 0) < center(i + 1, 0), "virtual RPM left to right");
      for (const first of [0, 5]) {
        for (let i = first; i < first + 4; ++i) assert.ok(center(i, 1) > center(i + 1, 1), "button bank top to bottom");
      }
      assert.ok(center(37, 1) > center(41, 1) && center(39, 0) > center(43, 0), "central rotary is clockwise");
    }
    const tangentStart = 32 + vertices * 36 + indices * 4;
    const polarities = new Set();
    for (let vertex = 0; vertex < vertices; ++vertex) {
      const offset = tangentStart + 16 * vertex;
      const tx = bytes.readFloatLE(offset), ty = bytes.readFloatLE(offset + 4), tz = bytes.readFloatLE(offset + 8);
      const sign = bytes.readFloatLE(offset + 12);
      assert.ok(sign === 1 || sign === -1);
      polarities.add(sign);
      assert.ok(Math.abs(Math.hypot(tx, ty, tz) - 1) < 1e-5);
      const normal = 32 + 36 * vertex + 12;
      const dot = tx * bytes.readFloatLE(normal) + ty * bytes.readFloatLE(normal + 4) + tz * bytes.readFloatLE(normal + 8);
      assert.ok(Math.abs(dot) < 1e-5, "Mikk tangent is orthogonal to the source CAD normal");
    }
    assert.equal(polarities.size, 2, "mirrored UV islands retain their handedness");
    const surface = tangentStart + vertices * 16 + width * height * 4;
    const roughness = new Set(), metalness = new Set(), variation = new Set();
    let forward = 0, sampled = 0;
    for (let triangle = 0; triangle < indices; triangle += 3 * 47) {
      let u = 0, v = 0, group = 0;
      for (let corner = 0; corner < 3; ++corner) {
        const vertex = bytes.readUInt32LE(32 + vertices * 36 + (triangle + corner) * 4);
        const start = 32 + vertex * 36;
        group = groups[vertex];
        u += bytes.readFloatLE(start + 24) / 3;
        v += bytes.readFloatLE(start + 28) / 3;
      }
      if (group !== 0) continue;
      const texel = surface + 4 * (Math.min(height - 1, Math.floor(v * height)) * width
        + Math.min(width - 1, Math.floor(u * width)));
      const x = bytes[texel] / 127.5 - 1, y = bytes[texel + 1] / 127.5 - 1;
      if (x*x + y*y < .5) ++forward;
      ++sampled;
      variation.add(bytes.readUInt16LE(texel));
      roughness.add(bytes[texel + 2]);
      metalness.add(bytes[texel + 3]);
    }
    assert.ok(forward / sampled > .8 && variation.size > 64, "tangent-space source detail survives atlas packing");
    assert.ok(roughness.size > 48 && metalness.size > 24, "source roughness and metalness survive");
    const allChannels = Array.from({length: channelCount}, (_, i) => i);
    assert.deepEqual([...referencedGroups].sort((a,b) => a-b), allChannels);
    assert.deepEqual(report.mapped_groups.flatMap(part => part.channels).sort((a,b) => a-b), allChannels);
  });
}
