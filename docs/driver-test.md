# Virtual driver (experimental)

**Highly experimental:** anatomy, grip and regripping are still approximate.
Expect clipping and imperfect elbows. Compare frametimes with the driver off/on.

In **Spatial overlays**, choose any built-in **3D wheel**: **Ascher Artura Ultimate**,
**GSI Hyper P1**, **Hyper SL**, **GXL V2**, **GT-MAX 32**, **FPE2**, **Artemis** or **X29+**.
Enable **Driver (experimental)** and save the profile. Select
separate colors for the gloves and suit: Purple, Black, Red, Blue or White.
Torso and legs can be shown independently; both start off.

![Native renderer preview of the six built-in wheels with the purple driver theme](images/screenshots/virtual-driver-wheels.png)

Place the wheel as usual. Enable steering follow for the hands to follow the
game's steering angle. Hide the game's own wheel/hands in its settings to avoid
seeing two drivers. Driver controls are saved with the overlay/profile.

Steering-axis offsets up to 5 cm and tilt up to 10 degrees are supported in
this version. The editor explains unsupported placements and offers **Use centered
axis** without silently overwriting your calibration.

On Artemis and X29+, the hands begin regripping at about 125 degrees in either
direction, before the forearms cross tightly. The older fits start at about
160 degrees. One hand stays on the wheel while the other transfers to the opposite handle.
Geometry is rendered with the wheel in one depth pass, so fingers can pass
behind its handles. The driver can be disabled without restarting the game.

Driver controls are available for all eight built-in models. Artemis, X29+ and
Artura each have their own grip placement. The other GSI models share the FPE2
driver asset. Custom imported wheels do not yet have calibrated grips.
Body dimensions stay independent of wheel width;
the hands follow the wheel's grip placement.

## Fit the seat and body

Open **Seat & body fit** below the glove/suit controls. Each field supports
direct decimal entry, sliders and fine increment buttons.

![Seat and body controls with decimal fields and sliders](images/screenshots/driver-seat-fit.png)

- **Seat height:** lower the body if the shoulders sit near your ears.
- **Seat distance:** positive values move the body back from the wheel.
- **Shoulder width:** adjust the shoulders without widening the wheel.
- **Torso lean:** positive values recline the upper body.
- **Leg length:** shorten the legs if the feet extend through the floor.
- **Knee height:** adjust the seated bend while preserving leg segment lengths.

Save the profile to apply. With **Remember placement for this car** enabled,
these values belong to that car's wheel placement. **Reset seat & body fit**
resets only the body adjustments; wheel placement, colors and visibility stay.
The renderer limits upper-body adjustments to keep the hands within reach.
The editor reports when a requested fit exceeds the supported pose.
If a wheel size or pose cannot keep the arms and wrists within their supported
limits, the driver is hidden while the wheel remains visible. Reduce the wheel
width or reset the body fit. Calibration is cached; changing the fit can cause
a brief frame-time spike while the steering range is checked.

Gloves and sleeves have color and normal textures, stitched panels and sleeve
folds. Fabric detail is baked, not physically simulated. A loaded driver uses a
1536-pixel render target; ordinary wheels keep their existing resolution.
Assets load in the background. Driver targets are released after the last
driver slot is disabled. In-game frametime impact has not yet been measured.

This feature uses authored steering poses and a fixed seat. Artemis and X29+
include coordinated shoulder and upper-body movement with fixed arm lengths.
Their sleeves use a shared elbow hinge and a local inner-crease correction,
preserving the outer elbow volume. Wrist relief is blended through release and
arrival instead of being switched abruptly when a hand changes contact.
Collision checks run during asset creation, without a physics simulation in the game.
The poses can still overlap around a handover or at the shoulder; this is not a
guarantee of collision-free motion for every seat adjustment. It does not
track your physical hands, body or feet. Live paddle animation is not included
in this first integration. Body proportions, close-up clipping and cloth
deformation still need headset evaluation. Optional torso/legs increase the
visible area and rendering work; compare frametimes with the driver off/on.

The forearm keeps a straight shaft beneath the suit. Wrist blending is confined
to the short cuff transition; fabric folds remain in the texture rather than
adding large waves to the arm's outline. This correction applies to every
built-in driver's sleeve asset.

On Artemis and X29+ the grip is fitted to the wheel's own handle while the
asset is cooked: the hand is shifted onto the handle and each finger joint flexes
until the palm side of the glove rests on the wheel, so the fingers pass behind
the grip. It is a surface fit, not a physical grasp: finger roots still sink a
few millimetres into the handle, and behind the wheel the fingers can cross the
paddles. Artura and the shared GSI driver keep the authored half-open grip.

The forearm sleeve keeps a muscle belly below the elbow and fills the glove
cuff. With **Torso** off, the sleeves fade out towards the shoulder joint and
their insides are never drawn; with the torso shown they stay solid.

Asset credits: [Valve, Elvaerwyn and MakeHuman](../assets/drivers/NOTICE.md).

The reproducible offline geometry audit is in
[`scripts/audit-driver-anatomy.py`](../scripts/audit-driver-anatomy.py), with the
measured before/after data in [the anatomy report](research/driver-anatomy-sweep.json).
