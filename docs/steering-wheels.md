# Steering wheels in VR

![GSI Hyper P1 renderer preview with a fitted dashboard and illuminated wheel controls](images/screenshots/steering-wheel-render.png)

*GSI Hyper P1 rendered by OpenGrid XR’s D3D11 wheel renderer with sample dashboard values and LED colors. Model by Gomez Sim Industries, prepared for oVRlay. [Model provenance](../assets/wheels/hyper-p1-provenance.json).*

In **Spatial overlays**, add a source and choose **3D wheel**. Select a bundled GSI or Ascher Artura model, or choose **Import OBJ or binary STL**. Enable the overlay and save the profile. Start a supported iRacing or Le Mans Ultimate OpenXR session, with the Spatial overlays module enabled.

![OpenGrid wheel source and SimHub settings](images/screenshots/steering-wheel-source.png)

| Model | Wheel width | Live display |
| --- | --- | --- |
| GSI Hyper P1 | 300 mm | Yes |
| GSI Hyper SL | 300 mm | — |
| GSI GXL V2 | 300 mm | — |
| GSI GT-MAX 32 | 320 mm | Yes |
| GSI FPE2 | 300 mm | Yes |
| Ascher Artura Ultimate | 300 mm | Yes |
| GSI Artemis | 289 mm | Yes |
| GSI X29+ | 291 mm | — |

The Ascher Artura model was provided by Martin Ascher. It has satin black metal, matte grips, red/blue controls, a fitted SimHub display, 21 shift lights and 14 illuminated button symbols. Light colors follow SimHub’s Artura Ultimate device output. Its two large rotaries follow a connected **Ascher Racing Artura ULTIMATE** using the default absolute-position button mapping. Turn each dial once to establish its position; no steering-axis assignment is needed. Remapped or encoder-only button modes are not supported. [Dial setup](artura-dials.md) · [Materials and credits](ascher-artura-materials.md)

All eight built-in wheels can show an optional **Driver (experimental)** with gloved hands, themed sleeves and optional torso/legs. Artemis and X29+ have individually fitted grip poses. Anatomy and regripping are still approximate; custom imports are not supported. [Driver setup and preview](driver-test.md)

Artemis and X29+ use the supplied GSI realtime meshes (LOD1, around 400,000 triangles each) with block-compressed textures at the supplier's density on driver-facing surfaces. The native renderer retains rubber and metal roughness, surface normals and view-dependent reflections in the existing drawing pass. Filtered texture levels keep fine details stable as the wheel moves. The Artemis display uses a separate live dashboard surface. X29+ LEDs use an experimental virtual profile; its physical firmware mapping has not been verified.

Dark rough grips and plastic on Artemis/X29+ use subtler, neutral reflections based on Rak3tenmann's Artura findings. Smooth blending avoids hard boundaries across their material textures. Metals, glass and printed controls keep their existing shading; the older GSI models keep their diffuse materials. This adds shader arithmetic, but no additional textures, draw passes or scene captures.

In 1.3.0-beta.1, the three main encoders use the more detailed source mesh. Front panels, knobs and printed controls retain their original texture detail; the remaining material textures are enlarged where useful.

![Artemis in OpenGrid's native renderer](images/screenshots/gsi-artemis.png)
![X29+ in OpenGrid's native renderer](images/screenshots/gsi-x29-plus.png)

*Actual renderer captures with sample dashboard data and LED colors; these are not photographs or captures of connected wheel hardware.*

## Place the wheel

Center your physical wheel. Use **Place in front of me** or the position and rotation fields to align the shaft and rim. The width field controls physical wheel width in meters. **Follow steering wheel** rotates the model with the sim’s steering telemetry. The GSI meshes use their shaft origin as the pivot. For an imported model the pivot starts at its bounding-box center. Adjust the pivot offsets and steering axis tilt if necessary. Save the profile. To keep an alignment for a particular car, use **Save position to** that car under **Mapped vehicles**. [Dashboard placement controls](spatial-overlays.md#place-a-web-dashboard)

The renderer draws each eye from its own viewpoint, including the back of the rim, paddles, buttons and display. In a stereo session, a wheel uses one stereo projection layer. Four-view sessions keep the pair of eye-specific quad layers. **Artemis and X29+ render at up to 2048 × 2048 per eye**, independently of dashboard capture size; OpenGrid picks 1024, 1536 or 2048 from the pixel density of the game's own views, so the wheel is not rendered far finer than the headset shows it. Without a driver, other models keep the existing limit of 1024 pixels per eye. With a loaded driver, all wheels use 4096 × 4096 per eye to compensate for the larger view covered by arms/body. This improves wheel detail but cannot fully preserve wheel-only sharpness in very wide body views. The 4K pass uses one sample per pixel instead of 4× MSAA to limit intermediate memory. Larger targets and detailed textures increase GPU time and memory; benchmark on your headset.

An isolated RTX 5090 test measured about **0.4–0.5 ms more GPU time per stereo pair** than the earlier 1024-pixel models. Model textures plus shared rendering buffers used roughly **364–367 MiB more**, excluding XR swapchains. These measurements exclude the game, driver body and cockpit occlusion; they do not predict your in-game FPS. [Method and measurements](research/wheel-quality-benchmark.json)

Enable **3D model without occlusion** to draw that wheel without testing against the game’s cockpit depth. Hands and cockpit parts will no longer hide it. This also removes its depth-processing demand; another overlay with occlusion enabled can still require that work. With the option off, the wheel uses the sim’s stereo depth when available. Benchmark both settings on your system.

Enable **Show in stream** to include the rendered 3D wheel in Clean Output, with its display, LEDs and enabled experimental driver. This also works for screenless wheels and custom imports. It follows the selected captured eye, placement and stream stabilization. OpenGrid reuses the already rendered wheel pixels, including their existing occlusion and opacity. Only the selected eye is copied, limited to the requested stream rate. Turning the switch off or closing Clean Output retires the additional GPU buffers; no second wheel geometry pass or CPU image readback is needed. Stream mirroring still uses GPU bandwidth and memory, so compare frametimes on your system.

Multiple overlays using the same wheel share its geometry on the GPU. OpenGrid loads meshes and compiles shaders in the background. Disabling an overlay lets pending work finish in the background. Closing the OpenXR session joins outstanding workers before the layer releases its graphics device.

## Use your wheelbase directly

![Assigned steering axis with device selector, rotation range and live angle](images/screenshots/steering-axis.png)

Under **Follow steering wheel → Steering input**, choose **Assigned axis**.
Click **Assign steering axis** and turn your wheel; leave pedals and other controls still.
You can also choose the base and axis manually. The live angle shows the detected direction;
use **Invert steering axis** if necessary.

Set **Steering lock** to the total rotation configured in your wheelbase driver.
The default **900°** means **450° each way**. OpenGrid reads the axis without changing
the hardware lock or force feedback. Save the profile to apply it to all steering-following
wheels and dashboards in that profile. Hands follow the same wheel angle.

This source does not need game steering telemetry. If the base disconnects or stops supplying
fresh data, the virtual wheel centers until it reconnects. **Game telemetry** remains the
default source. Automatic per-car placement still needs the game's car identity.

## SimHub display and LEDs

**Scene lighting on wheel** adjusts how strongly track light affects the wheel body in VR. Try 60%, save before launching the sim, then compare the pit garage with the open track. At 0% the wheel keeps its usual lighting. The SimHub display and active LEDs keep their own colors. If the game image cannot be sampled, the wheel keeps its usual lighting. D3D11 and supported native D3D12 sessions can supply the lighting sample.

For a wheel-mounted dashboard, use **Play space** and **Follow steering wheel**. This follows steering and lets you look around naturally. Game-generated cockpit camera shake is not tracked. If the dashboard drifts on bumps, reduce in-game cockpit camera motion. **Head-locked** attaches the dashboard to your headset, including when you look away.

In SimHub Dash Studio, open your dashboard’s browser display and copy its HTTP or HTTPS URL. Paste it into **Wheel display URL (optional)** and save. Localhost URLs work. On the Hyper P1, GT-MAX 32, FPE2, Artura Ultimate and Artemis, OpenGrid fits this page to the model’s display surface. Hyper SL, GXL V2 and X29+ have no display. For Artemis, try **GSI Artemis Dash** if it is installed in SimHub.

Enable **Mirror SimHub LEDs** and install the bridge from **Setup → Install SimHub bridge**. In SimHub’s **OpenGrid XR Lights** settings, choose **Connected wheel** to mirror your hardware, or **Virtual wheel** to run LED effects without that hardware. Virtual devices have separate effect profiles; your physical wheel’s settings stay unchanged. The source panel reports when colors arrive. Each model keeps its own LED layout, and the dashboard URL works independently. [Bridge setup](simhub-wheel-lights.md) · [Virtual wheel setup](simhub-virtual.md)

## Import a wheel

Export a Wavefront OBJ or **binary** STL with the driver viewing the front along the positive Z axis, X pointing right and Y pointing up. OpenGrid normalizes the model to unit width and starts it at 300 mm. Set the physical width to match your wheel.

- **OBJ** supports vertices, texture coordinates and polygon faces, including negative indices. Triangulate concave polygons in your modeling application. The importer computes face normals. Ordinary surfaces use a neutral gray finish. It reads geometry from the selected file only.
- **STL** supports triangle geometry. Both formats can use a live screen. If a custom wheel has no authored screen surface, supplying a dashboard URL fits a display near the upper center of the front of the model.
- For a precisely fitted OBJ screen, assign the material name `screen` to its faces and unwrap their UVs in the 0–1 range. The bottom-left corner of the dashboard corresponds to OBJ UV (0, 0).
- To drive custom OBJ LEDs, assign the material names `led_1`, `led_2`, and so on to the diffuser faces. Numbers are one-based physical LED indices. Select the matching **SimHub LED device** in the source panel. For example, `led_1` follows the first physical pixel in that device’s completed SimHub output.
- Each input may be up to 32 MiB and 250,000 output triangles. A face may have up to 256 vertices. Converted geometry is stored under `%LOCALAPPDATA%\OpenGridXR\wheels`. A profile stores a content identifier. When moving to another PC, import the same OBJ or STL there to restore the model.

Switching to a model without a display pauses the SimHub dashboard. Select a wheel with a screen to use the saved URL again. Imported models stay in the selector while the panel is open.
