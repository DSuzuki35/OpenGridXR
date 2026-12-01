# Ascher Artura materials

![Ascher material fixture with synthetic display and SimHub LED input](images/screenshots/ascher-artura-materials.png)

*Native renderer fixture, with the captured projection aspect restored for this
flat preview. The display is synthetic test content, not the owner's dashboard.*

This asset uses the existing AGMESH1 v7 material path introduced for the detailed
GSI wheels. It does not add geometry, draw passes, environment captures or GPU
readbacks. It **does** add tangent/material storage and uses more expensive
shading than the old diffuse asset; performance is not claimed to be free.

## Appearance and reproduction

The physical wheel owner confirmed the appearance in VR after iterative tuning:
red/blue anodized aluminium controls, satin black aluminium face/screen frame,
black plastic button surrounds and matte rubber grips. The exact faceplate
coating is unknown; these are visually fitted parameters, not measured optical
constants. The supplied model and Ascher Racing/Martin Ascher attribution remain
unchanged.

`assets/wheels/ascher-artura.materials.json` records the body ranges and material
classes. Rebuild with:

```
python scripts/build-artura-wheel.py
```

The Python exporter reconstructs the reviewed colored v5 asset from the supplied
source ZIP, then calls the Node material exporter. Positions, geometric normals,
indices, LED tags and all 42 fitted display vertices/UVs are preserved. Tangents
are orthonormal; the normal map is neutral (no invented texture or scratches).
The result has 18 material tiles in 256×256 albedo/material atlases and grows from
22,580,496 to 32,114,032 bytes. Its samples match the VR-tested local asset at all
564,060 non-display vertices, despite deduplicating identical black-plastic tiles.

The generic dielectric reflection made near-black grips/plastic look too light
and blue in VR. An explicit Artura flag applies weaker neutral reflections only
to dark, rough, nonmetallic Artura surfaces. Aluminium, colored anodized controls,
printing and glass retain the existing response. The flag occupies
16 in `lightOptions.y`, preserving the existing modulo-four ring phase and the
4/8 material-format tags; no constant-buffer layout change is needed.

## Applied to GSI Artemis and X29+

The integration adapts Rak3tenmann's reflection findings to the existing GSI v7
material maps. Only near-black, rough, nonmetallic surfaces receive the subdued
neutral response. Smooth albedo, roughness and metalness transitions avoid hard
contours in filtered textures. The normal maps, AO, metal, glass, lettering and
live display/LED paths remain intact. The original five GSI meshes have only
diffuse data and do not receive guessed material classes.

This is visual fitting, not measured optical calibration. It adds scalar shader
arithmetic without additional geometry, textures, draw passes or readbacks. The
Artura results below do not establish its cost on GSI models or another headset.
Flag 32 selects the GSI response; material-format bits are decoded independently.

## Two-lap performance check

Hardware: Core i9-13900K, RTX 4090, Pimax Dream Air SE at 72 Hz using SBOYS 1.3.0
and SteamVR/OpenXR 2.18.4. MLEDOUR XR-Telemetry 1.1.1 captured both runs with no
reported logger row losses. The same relative interval, **90 ≤ t < 360 seconds**,
excludes the large menu/session transitions at the recording boundaries.

| Metric | Nov 30, before (OpenGrid 1.2.2) | Dec 1, material build (OpenGrid 1.3.1) |
|---|---:|---:|
| Recorded frames in interval | 19,440 | 19,436 |
| FPS from mean frame interval | 72.0007 | 71.9858 |
| App CPU interval, median | 7.34375 ms | 7.73610 ms |
| GPU interval, median | 8.446976 ms | 8.552832 ms |
| Frame interval P99 | 15.4837 ms | 15.5375 ms |
| Intervals >20 ms | 0 | 3 |
| Intervals >40 ms | 0 | 0 |
| Maximum interval | 17.6488 ms | 28.7232 ms |
| GPU temperature max, whole recording | 66°C | 66°C |

The observed GPU median change is **+0.105856 ms (+1.25%)**, app CPU median
**+0.39235 ms (+5.34%)**. The practical 72 Hz experience was retained and the owner
reported smooth driving. This is **not an isolated material A/B benchmark**:
OpenGrid itself changed version, runs were on different days, traffic/race
position was not synchronized, and effective render dimensions were not logged.
It cannot attribute the deltas to materials or prove zero overhead. CPU intervals
also include possible waits/scheduling; logger row loss is not headset frame loss.

## Review and interaction with the rotary PR

This material change can run without the input/rotary animation in PR #4 and
extends the earlier color-only PR #3. The owner's installed build was tested
with both animation and materials. When combining with PR #4, its reviewed
Artura span guard must accept the identical v7 geometry, and its vertex rotation
must rotate the tangent XY alongside the normal XY. Those compatibility changes
are included in OpenGrid's combined implementation, with one input snapshot for
both eyes and a separate regression test for native rotary rendering. The
original material PR kept input changes separate for independent review.

Validation: asset contract/color/material/tangent tests, deterministic rebuild,
native D3D11/D3D12 rendering, private-runtime loading, and packaged eight-wheel
display/SimHub loopback. The physical owner also verified colors, LEDs, display
and rotary operation in the combined build. The maintainer does not need the
physical wheel to inspect the material configuration or render the fixture.
