# Mirror your SimHub wheel lights

Use this optional bridge to copy SimHub’s RPM, flags and button colors to your 3D wheel. It can mirror connected hardware or run a separate virtual device without a physical wheel. A dashboard URL alone needs only SimHub’s web server.

1. Close SimHub. In OpenGrid, open **Setup → SimHub bridge**.
2. Check the detected folder, or use **Choose SimHub folder**. Click **Install SimHub bridge** (or **Update SimHub bridge**). The app copies only its bundled plugin and preserves the previous copy as a backup. Artura support requires observer version 1.2 or newer, included with this release.
3. Start SimHub and enable **OpenGrid XR Lights** in its plugin list. On its settings page, enable **Mirror my wheel lights in OpenGrid XR**.
4. Choose **Connected wheel** for your hardware, or **Virtual wheel** and **Add virtual device** for a separate device without hardware. Configure its LED effects in SimHub Devices. Select the matching 3D model in OpenGrid and enable its SimHub lights. Use a SimHub LED test effect to check the result. [Virtual device instructions](simhub-virtual.md)

Artemis, experimental virtual X29+, Hyper P1, Hyper SL, GXL V2, GT-MAX 32, FPE2 and Ascher Artura Ultimate have separate LED layouts. The observer reads the final RGB values after SimHub applies effects, mapping and brightness. Each wheel receives only its own colors. OpenGrid discards stale colors after one second.

## GSI Artemis and X29+

Install bridge **1.5** for these wheels and UltraLink labels. For Artemis, enable the **GSI Artemis** device in SimHub Devices and choose **Connected wheel** in OpenGrid XR Lights, or add the Artemis virtual device to preview effects without hardware. The bridge mirrors all 74 mapped host LED colors, including the twelve buttons, three encoder rings, three auxiliary lights and the shift and flag lights. UltraLink can override the physical rings inside the wheel's firmware after SimHub sends those colors; those custom firmware colors are not part of this RGB feed.

For the Artemis screen, open **GSI Artemis Dash** in SimHub Dash Studio, open its browser display and copy that URL into **Wheel display URL (optional)** on the Artemis overlay. Save the profile. If you use a different dashboard on the physical VoCore display, choose that dashboard's browser URL.

For X29+, select **Virtual wheel** beside **X29+ (experimental)**, click **Add virtual device**, then enable it in SimHub Devices. Choose X29+ and **Mirror SimHub LEDs** in OpenGrid. The 45 virtual channels follow the supplied CAD geometry. The physical X29+ protocol and order await firmware confirmation.

### Artemis UltraLink names and values

![Artemis encoder labels with BIAS 54.2, TC 3 and ABS 2](images/screenshots/artemis-ultralink.png)

Native renderer example using sample properties. Your configured names and available game values replace these examples.

1. Select **Artemis** in **GSI Companion** and configure UltraLink there. Its public properties supply the active mode and all eight names for each of the three encoders. [Artemis setup guide](https://gomezsimindustries.com/pages/artemis-setup-guide)
2. In SimHub's **OpenGrid XR Lights** settings, expand **Artemis UltraLink labels and optional values** and enable **Sync Artemis encoder labels from GSI Companion**. This works independently of **Mirror my wheel lights in OpenGrid XR**.
3. In OpenGrid, select the Artemis overlay and enable **Mirror UltraLink labels**. The mode names follow Companion; the active mode is highlighted. The ring indication represents the selected mode, not a copy of custom firmware lighting effects.
4. To show a live game value, expand **Encoder 1 · left**, **Encoder 2 · center** or **Encoder 3 · right** in the bridge settings. Paste an actual SimHub property path beside the corresponding named mode, then leave the field to save. For example, assign your game's brake-bias property to your BIAS mode. Copy the property from SimHub rather than guessing a property name. Leave a field empty for names only.

Mode names stay in the small ring windows. Only the optional value is printed in color on the knob itself; missing properties or a game that is not running leave the knob center blank. Numbers use up to two decimals. Property paths may have surrounding square brackets; formulas are not evaluated. Assignments are saved in the bridge settings, with up to eight values per encoder. Changing a mode's name does not move its value assignment to a different mode number.

The bridge reads properties at most 20 times per second, caches inactive mode names for one second, and sends changes plus a one-second heartbeat. It neither writes wheel settings nor opens another HID connection. If Companion disappears, labels clear; without any new bridge packets, OpenGrid expires them after 2.5 seconds. The native renderer separately expires its local host updates after 1.5 seconds. Mode properties describe the device selected in Companion, so keep **Artemis** selected while using this feature.

### Direct simOS output

The Windows simOS installation inspected exposes an application-instance handoff pipe. Its LED engine and preview stream are internal, and the display/render worker has a separate frame producer. We found no public subscription for completed LED frames or dashboard pixels in that build. The available live source for LEDs is SimHub. Direct simOS LED support would require a simOS-side publisher to forward completed frames to the existing OpenGrid loopback receiver.

## Ascher Artura Ultimate

The Artura model mirrors its 21 shift/flag lights and 14 illuminated button symbols. Its screen uses the dashboard URL selected in OpenGrid; the LED observer does not capture the physical display. SimHub identifies this wheel as **Ascher Racing Artura ULTIMATE**. Its physical mapper contains 63 channels, including unused slots, so the observer forwards the complete array without changing the existing GSI channel order.

The Artura mapping was checked against the installed SimHub device definition, physical mapper and button editor, then matched to the supplied CAD bodies. See `assets/wheels/ascher-artura.mapping.json` for the independently derived channel assignments. The integration has automated packet and renderer coverage; a connected Artura hardware comparison remains to be performed.

**If the lights stay off**, check the observer’s device status and close any other receiver using local UDP port 29543, including a running oVRlay lights receiver. The observer sends only to the same PC. To uninstall it, close SimHub and remove the observer DLL.

**Manual installation:** expand **Supported wheels and manual installation** in Setup and select **Open bridge files**. Copy `oVRlay.SimHubLeds.dll` into the SimHub folder beside `SimHub.Plugins.dll`. This also works for restricted installation folders that require Windows administrator permission. OpenGrid does not change SimHub profiles, dashboard URLs or device settings.

### Build the observer from source

Run `./scripts/build-simhub-lights.ps1` in Windows PowerShell. Use `-SimHubPath 'D:\SimHub'` for a custom installation, or `-TestOnly` for the packet tests without SimHub. The resulting DLL is in `.local/simhub-build`. SimHub’s proprietary assemblies are referenced from the local installation. After a SimHub SDK incompatibility, rebuild against the installed version.
