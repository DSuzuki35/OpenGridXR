# Crop using your own eye image

![View & crop with independent edge controls; reference illustration shown](images/screenshots/crop-guide.png)

1. Close the sim and update the **OpenXR connection** in Setup after installing 1.4.0.
2. In **View & crop**, turn on **Disable crop**, then **Save profile** and start the sim in OpenXR. This preserves your old crop values while giving the capture a full eye image.
3. Sit in your usual driving position. Click **Capture eye screenshot**. It uses the running session’s capture eye and does not require the Clean Output window to be open. To change the eye, select it in Stream, save and restart the sim first.
4. Turn **Disable crop** off in the editor. Adjust **Left, Right, Top and Bottom** independently with the sliders or number fields. The darkened region is the area removed; values change in 0.1% steps.
5. **Save profile**, then restart the sim to apply the crop. Check the result in your headset.

## What the guide shows

The screenshot is a still image before Clean Output zoom, framing, stabilization and stream overlays. Its aspect ratio stays intact. It is a composition guide, not a simulation of headset lenses or a promise of performance gains.

If the running sim already renders a cropped view, the missing margins are hatched. Those pixels cannot be recovered from a screenshot: repeat steps 2–3 for a full reference. Other layers or in-game FOV settings can also limit what the game renders.

**Screenshot / Illustration** switches the guide source. **Retake screenshot** updates the reference; **Clear screenshot** removes it. Screenshots stay in the current editor session, never in exported profiles. No continuous image readback runs after capture.

With **Keep full render area for stream** enabled, these saved crop values frame Clean Output instead of reducing the headset render area. The existing Stream framing and stabilization controls remain separate.

## If capture fails

- Start the selected game in OpenXR and wait until it supplies eye frames.
- Update the OpenXR connection with the sims closed, then restart the sim.
- Clean Output opened by this app can supply the screenshot. If a separate instance owns the eye channel, close that output window and retry.
- The capture uses the Direct3D 11 eye path, including OpenGrid's LMU quad-view composition. A runtime/game without a supported eye capture reports an error instead of showing an unrelated desktop image.
