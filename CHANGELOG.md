# Changelog

## 1.4.0

- **OpenXR crop guide:** capture a still image of the selected eye directly in View & crop. The guide uses the eye image before Clean Output framing, stabilization and stream overlays, with the original aspect ratio preserved.
- **Independent crop edges:** left, right, top and bottom have sliders and editable values in 0.1% steps. The screenshot guide updates immediately; save and restart the sim to apply render changes.
- Already-cropped eye captures show hatched missing areas instead of stretching the remaining image. For a full-eye reference, capture with crop disabled in the running session.
- Capture runs only on request, reuses an open Clean Output when possible, and otherwise uses a short-lived hidden helper. Screenshots are temporary and are not embedded in profiles.

Close the sims and update the OpenXR connection in Setup after installing, then restart the sim. The eye-capture protocol changed in this version. [Crop setup](docs/cropping.md)

## 1.3.3

- Saved Spatial Overlay monitors reconnect after restarting OpenGrid or reconnecting the display. Resolution/DPI changes refresh capture and pointer bounds. A missing Clean Output destination opens on the primary monitor without replacing the saved choice; monitor-clone sources never fall back to another display.
- Fixed a 3D wheel stream flicker caused by dashboard buffer handoffs temporarily invalidating completed wheel images. Wheels can also stream with no dashboard URL configured.
- Clean Output keeps color and occlusion depth together when GPU transfers are briefly busy, retaining the last complete image instead of flashing an unmasked dashboard. Transfers remain nonblocking.
- Detailed wheel render targets are shared by resolution and released when their last user leaves that size, avoiding repeated allocation with multiple adaptive wheel overlays. Shoulder fading preserves the wheel and other limbs behind it.
- **Artemis and X29+ detail:** both wheels now use GSI's 400,000-triangle realtime mesh for real bevels and round silhouettes, with the supplier's texture density on every driver-facing surface (the front shells were previously stored at 27–68%). Slanted surfaces are filtered anisotropically, and distant bevels soften instead of sparkling.
- **Less memory, faster loading:** the two wheels' textures are stored block-compressed with ready-made mip levels (asset format AGMESH1 v8). Each wheel needs roughly 40–55 MiB of texture memory instead of about 111–118 MiB, and no longer filters mips while loading. Parts are drawn front to back.
- **Pixels matched to the headset:** without a driver, Artemis and X29+ render at 1024, 1536 or 2048 pixels per eye, chosen from the sharpness of the game's own views. Lower-resolution headsets no longer render and resample four times the pixels they can show. Driver views keep 4096.
- **Hands around the grips (Artemis, X29+):** the driver cook now measures each wheel's handle and fits the hand to it: the glove's palm side is brought onto the wheel surface, so the fingers pass behind the grip instead of lying across its front. Behind the wheel the fingers are still fairly straight and can cross the paddles; Artura and the shared GSI driver keep their authored grip.
- **Driver arms:** forearms keep their muscle belly below the elbow and fill the glove cuff instead of tapering to a bare wrist. With the torso hidden, the sleeves dissolve towards the shoulder instead of ending as open tubes below the eyes.

Update the runtime layer with the sims closed after installing: older layers cannot read the new Artemis/X29+ assets. The virtual driver remains highly experimental; hand contact, paddle clearance and regripping are approximate. GPU fixture checks do not replace a headset test or frametime comparison on your system.

## 1.3.2

- **Show in stream** now includes the rendered 3D wheel, live display/LEDs and enabled experimental driver in Clean Output, including wheels without displays. It follows the selected eye and stream stabilization. Rendered pixels are reused through a bounded GPU buffer ring only while the switch and Clean Output are active.
- Removed redundant flat-dashboard stream copies for 3D wheels and unused UI imports. No second wheel geometry pass or CPU image readback is introduced.

- Improved Ascher Artura materials and matched its red/blue controls to the physical wheel. Added native animation of both 12-position rotaries and their set screws, using the Artura's default USB button mapping without requiring a steering-axis assignment.
- Adapted the dark rubber/plastic reflection findings to GSI Artemis and X29+, with smooth material transitions that preserve metal, glass, lettering and live display/LED output. Legacy GSI meshes retain their existing diffuse materials.
- Hardened Artura input reconnection, single-writer handover and duplicate-device handling. Transparent or budget-paused Artura overlays do not keep the dial-only input service running; both eyes use one angle snapshot and material tangents rotate with the knobs.

Thanks to **Rak3tenmann** for [PR #3](https://github.com/DSuzuki35/OpenGridXR/pull/3), [PR #4](https://github.com/DSuzuki35/OpenGridXR/pull/4) and [PR #5](https://github.com/DSuzuki35/OpenGridXR/pull/5), including the Artura material and VR performance findings. PR #5 includes the earlier color changes from #3. Thanks also to **Martin Ascher** for the source model and **Gomez Sim Industries** for the GSI models. [Material details and measurement limits](docs/ascher-artura-materials.md)

## 1.3.1

- Added SteadyXR 1.1.0 camera presets, including the original Motion and No Motion factory framing, and **Dan Suzuki Motion On** from Dan's current 4K/72 FPS setup with independent horizontal and vertical smoothing.
- Added output-only crop, fullscreen/windowed/borderless modes and **Apply output** for updating an open Clean Output window. Windowed output uses the configured resolution as its client size.
- Improved output monitor reconnection and retained the last monitor-clone frame for brief capture interruptions. Added automatic hide/show while waiting for XR frames.
- Fixed brief VR overlay disappearance during shared-buffer contention and temporary stereo wheel image waits.

- Increased the combined wheel/driver view to 4096 pixels per eye, reducing the wheel detail loss when hands and arms expand the visible area. Uses single-sample rendering at 4K to bound intermediate memory; wheel-only views retain their existing MSAA. Very wide body views can still reduce apparent wheel detail.

Includes the Artemis, X29+, UltraLink and driver improvements from 1.3.0-beta.1. The driver remains highly experimental. Update the runtime layer with the sims closed after installing.

## 1.3.0-beta.1

- Added GSI Artemis and X29+ from the models supplied by Gomez Sim Industries, with optimized geometry and sharply packed control textures.
- Added native material shading for these wheels, preserving surface detail, rubber and metal finishes and view-dependent reflections with filtered textures.
- Increased Artemis and X29+ wheel rendering to 2048 × 2048 per eye, independently of dashboard capture size. Higher-detail main encoders, larger material textures and filtered text improve close-up clarity.
- Reused render buffers when different wheel resolutions are displayed together; the shared 2048-pixel buffers are released when the last detailed wheel is hidden.
- Added Artemis dashboard placement and 74-channel SimHub LED mirroring; X29+ has an experimental 45-channel virtual SimHub profile. Direct simOS mirroring and physical X29+ firmware mapping are not available in this build.
- Added optional Artemis UltraLink mode names and live values from explicitly assigned SimHub properties. Ring labels follow GSI Companion; firmware-specific ring colors are not captured.
- Improved experimental regripping and pose wrapping beyond a full turn, with individual Artemis and X29+ grips, shared elbow hinges and smoother wrist transitions. Corrected the wavy forearm outline across all built-in drivers while preserving fabric texture.

**Beta:** the driver remains highly experimental, with imperfect anatomy, hand contact and clipping. Higher wheel resolution uses more GPU time and memory; benchmark your own setup. Update **OpenGrid XR Lights** through **Setup → Install SimHub bridge** for the new models and UltraLink forwarding.

Thanks to **Gomez Sim Industries** for the Artemis and X29+ source models. Existing wheel, renderer and driver credits remain in [Third-party notices](THIRD-PARTY-NOTICES.md).

## 1.2.2

- Added virtual SimHub LED devices for all six built-in wheels, so effects can run without connected wheel hardware. The bridge is now named **OpenGrid XR Lights**; existing plugin and device identities are preserved.
- Added **Assign steering axis**, a live angle preview, inversion and an adjustable steering lock (900° by default). Virtual wheels and hands can follow a wheelbase directly, independently of game steering telemetry.
- Added seat height/distance, shoulder width, torso lean, leg length and knee height controls, with decimal entry, reset and per-car storage.
- Improved driver fitting across steering poses and wheel sizes. Cached calibration keeps the body stationary; unreachable or unsafe poses hide the driver while keeping the wheel visible. The driver remains highly experimental.
- Updated setup guides with screenshots. Thanks to the [AZOM project's SimHub API notes](https://github.com/giantorth/AZOM/blob/main/docs/simhub.md#ileddevicemanager-virtual-driver-injection) for the LED-manager integration reference.

## 1.2.1

- Added a **Changelog** button to update notifications and Application updates, opening the offered release's notes or the installed version's notes when no update is offered.
- Added an optional virtual driver for all six built-in wheels: GSI Hyper P1, Hyper SL, GXL V2, GT-MAX 32, FPE2 and Ascher Artura Ultimate.
- Added independently selectable glove and suit colors, textured sleeves, steering and regripping poses, and optional torso and legs. Enable **Driver (experimental)** in Spatial overlays after selecting a 3D wheel.
- Driver assets load in the background and share cached resources across the GSI models. Higher-resolution driver targets are allocated only when needed and released when no driver uses them.

**Highly experimental:** anatomy is still rather questionable! Hand contact, elbows and regripping need more work, and clipping can occur. This is an animated seated driver, not body or hand tracking. Live paddle-shift animation is not included. The feature starts off; compare your frametimes before keeping it enabled.

Thanks to **Valve**, **Elvaerwyn** and the **MakeHuman community** for the source assets. See [driver credits and licenses](assets/drivers/NOTICE.md) and the [setup guide](docs/driver-test.md).

## 1.2.0

- Added the Ascher Artura 3D steering wheel, with thanks to Martin Ascher for providing the model.
- Added a fitted SimHub display and mapped shift lights and button illumination for the Artura Ultimate.
- Added **Install SimHub bridge** in Setup, with automatic detection, folder selection, updates and a backup of the previous plugin.
- Fixed duplicated 3D wheels in stereo Pimax OpenXR sessions using the stereo projection approach contributed by [Rak3tenmann](https://github.com/DSuzuki35/OpenGridXR/pull/1). Four-view sessions retain the existing submission path.
- Added an explicit **3D model without occlusion** option, allowing each wheel to skip cockpit-depth processing while other overlays keep their own occlusion settings.

## 1.1.5

Initial release in the restarted public repository.

OpenXR tools for iRacing and Le Mans Ultimate: headset crop and sharpening, VR color presets, spatial dashboards and wheels, LMU QVFR / VRS, and stabilized Clean Output.

### Included improvements

- Removed the custom contour editor and disabled legacy visibility masks. Rectangular crop remains available.
- Added a link to Williem3’s Sim-QVFR in LMU QVFR & VRS, as an alternative that may work better on some systems.

- Removed VectorXR frame generation and its shortcuts. Existing profiles still load.
- Spatial overlay occlusion now explains the CPU frame-time cost and how to compare it in LMU.
- Renamed the rendering page to **LMU QVFR & VRS**. LMU MVR backs off when a focus resolve is missing and retries per eye. Recovery is informed by [Williem3’s Sim-QVFR](https://github.com/Williem3/Sim-QVFR).
- Clean Output camera tuning adds independent horizontal and vertical smoothing, Motion and No Motion presets, and the camera tutorial from [steadyXR 1.0.2](https://github.com/DSuzuki35/steadyXR/releases/tag/v1.0.2).

- Clean Output can wait, become transparent, close, or show a selected monitor when XR frames stop. An optional cockpit gate uses player telemetry to switch to the monitor in menus. Desktop Duplication runs only while the monitor clone is visible.

### Credits

Thanks to Markus Stahl for review fixes and to the upstream authors whose work is adapted or bundled here. See [Credits](docs/credits.md) and [Third-party notices](THIRD-PARTY-NOTICES.md) for attribution and licenses.
