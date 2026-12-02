import {useEffect, useState} from "react";
import {usesFullRenderArea} from "../model.mjs";
import {cameraPreset, cameraPresets} from "../camera-presets.mjs";
import {Monitor, ScanLine, Eye, ShieldCheck, Expand} from "lucide-react";
import {Button, Panel, Range, Stepper, Toggle, Segmented, Note} from "./Controls.jsx";
import {TrackArt} from "./ContourEditor.jsx";
import SceneColorFilter from "./SceneColorFilter.jsx";
import {colorPresetIsIdentity, resolvedColorPreset} from "../color-correction.mjs";
import {api, isBrowserPreview} from "../api.mjs";
import {StreamHelmetPreview, StreamHelmetControls} from './StreamHelmet.jsx';
export default function StreamPage({profile,dirty,busy,launch,applyOutput,changeGroup,change,displays,displayError,setExtraSymmetric,changeExtraArea,importSteadyXr,importReport,dismissImportReport,helmetAvailable,colorCorrectionAvailable,discardFraming}) {
  const missingOutputDisplay = profile.stream.displayId && profile.stream.displayId !== 'primary' && !displays.some(display => display.id === profile.stream.displayId);
  const fallbackOutputDisplay = missingOutputDisplay && displays.some(display => display.primary);
  const followSession = !dirty && !isBrowserPreview && (helmetAvailable && profile.stream.helmet?.enabled || colorCorrectionAvailable && profile.colorCorrection?.enabled);
  const [session, setSession] = useState(null);
  useEffect(() => {
    let disposed = false, reading = false;
    setSession(null);
    if (!followSession) return;
    const refresh = async () => {
      if (reading || document.hidden) return;
      reading = true;
      try {
        const state = await api.streamVisorStatus(profile.game);
        if (!disposed) setSession(state && {id:profile.id, ...state});
      } catch { if (!disposed) setSession(null); }
      finally { reading = false; }
    };
    void refresh();
    const timer = setInterval(refresh, 1000);
    document.addEventListener('visibilitychange', refresh);
    return () => { disposed = true; clearInterval(timer); document.removeEventListener('visibilitychange', refresh); };
  }, [profile.game, profile.id, followSession]);
  const live = followSession && session?.id === profile.id ? session : null;
  const preset = live?.color ?? resolvedColorPreset(profile.colorCorrection);
  const gradeScene = colorCorrectionAvailable && (live?.color?.enabled ?? profile.colorCorrection?.enabled) && !colorPresetIsIdentity(preset);
  const visorPosition = (profile.helmet.visorHotkey && live?.position) || profile.helmet.visorPosition || 'closed';
  const raisedVisor = helmetAvailable && profile.stream.helmet?.enabled && visorPosition === "open";
  const raisedOpacity = raisedVisor ? (profile.stream.helmet.opacity ?? 100) / 100 : 0;
  return (
              <div className="stream-layout">
                <div className="stream-main">
                  {importReport && <Panel title="steadyXR preset imported">
                    <p className="panel-description">Created “{profile.name}” as a new profile with full render area for stream. Save to keep it.</p>
                    <details open><summary>Imported settings</summary><ul>{importReport.imported.map((item,index) => <li key={index}>{item}</li>)}</ul></details>
                    {importReport.warnings.length > 0 && <div className="stream-import-warnings"><strong>Review these differences</strong><ul>{importReport.warnings.map((item,index) => <li key={index}>{item}</li>)}</ul></div>}
                    <Button onClick={dismissImportReport}>Dismiss import summary</Button>
                  </Panel>}
                  <Panel
                    title="Clean output"
                    icon={Monitor}
                    action={
                      <span className="badge subtle">COMPOSITION PREVIEW</span>
                    }
                    className="stream-preview"
                  >
                    <div className="stream-scene" style={{aspectRatio:`${profile.stream.width} / ${profile.stream.height}`}}>
                      <svg
                        viewBox="0 0 800 450"
                        aria-label="Stream composition illustration"
                        preserveAspectRatio="xMidYMid slice"
                      >
                        {gradeScene && <defs><SceneColorFilter id="stream-color" preset={preset} strength={1 - raisedOpacity / 2} /></defs>}
                        <g filter={gradeScene ? "url(#stream-color)" : undefined}><TrackArt id="stream-art" /></g>
                        <rect
                          x="50"
                          y="28"
                          width="700"
                          height="394"
                          rx="3"
                          stroke="#c5b5f5"
                          strokeOpacity=".6"
                          strokeWidth="1"
                          fill="none"
                          strokeDasharray="6 5"
                        />
                        <path
                          d="M400 165v120M340 225h120"
                          stroke="#c4b5e9"
                          strokeOpacity=".3"
                          strokeWidth="1"
                        />
                      </svg>
                      {helmetAvailable && <StreamHelmetPreview profile={profile} visorPosition={visorPosition} />}
                      <div className="output-overlay">
                        <span>
                          <span className="live-dot" /> NO LIVE FEED
                        </span>
                        <span>
                          {profile.stream.width} × {profile.stream.height} /{" "}
                          {profile.stream.fps} FPS
                        </span>
                      </div>
                    </div>
                    <div className="output-actions">
                      <div>
                        <strong>Clean output window</strong>
                        <p>
                          {dirty
                            ? "Save this profile before opening clean output."
                            : "Capture the clean window in OBS or send it fullscreen to your capture card."}
                        </p>
                      </div>
                      <Button
                        variant="primary"
                        icon={Expand}
                        onClick={launch}
                        disabled={!!busy || dirty}
                        title={
                          dirty
                            ? "Save this profile before opening output"
                            : "Open clean output"
                        }
                      >
                        {busy === "launch" ? "Opening…" : "Open output"}
                      </Button>
                      <Button onClick={applyOutput} disabled={!!busy || dirty} title="Apply saved settings to the open Clean Output window">Apply output</Button>
                    </div>
                  </Panel>
                  <StreamHelmetControls profile={profile} changeGroup={changeGroup} available={helmetAvailable} />
                  <div className="stream-bottom-grid">
                    <Panel title="Frame & output" icon={ScanLine}>
                      <div className="select-field">
                        <label htmlFor="output-size">Output resolution</label>
                        <select
                          id="output-size"
                          value={`${profile.stream.width}x${profile.stream.height}`}
                          onChange={(event) => {
                            const [width, height] = event.target.value
                              .split("x")
                              .map(Number);
                            changeGroup("stream", { width, height });
                          }}
                        >
                          {![
                            "1280x720",
                            "1920x1080",
                            "2560x1440",
                            "3840x2160",
                          ].includes(
                            `${profile.stream.width}x${profile.stream.height}`,
                          ) && (
                            <option
                              value={`${profile.stream.width}x${profile.stream.height}`}
                            >
                              Custom · {profile.stream.width} ×{" "}
                              {profile.stream.height}
                            </option>
                          )}
                          <option value="1280x720">HD · 1280 × 720</option>
                          <option value="1920x1080">
                            Full HD · 1920 × 1080
                          </option>
                          <option value="2560x1440">QHD · 2560 × 1440</option>
                          <option value="3840x2160">4K · 3840 × 2160</option>
                        </select>
                      </div>
                      <div className="select-field">
                        <label htmlFor="output-fps">Frame rate target</label>
                        <select
                          id="output-fps"
                          value={profile.stream.fps}
                          onChange={(event) =>
                            changeGroup("stream", {
                              fps: Number(event.target.value),
                            })
                          }
                        >
                          {![30,60,72,90,120].includes(profile.stream.fps) && <option value={profile.stream.fps}>{profile.stream.fps} fps</option>}
                          {[30, 60, 72, 90, 120].map((fps) => (
                            <option key={fps} value={fps}>
                              {fps} fps
                            </option>
                          ))}
                        </select>
                      </div>
                      <Toggle
                        label="Mirrored borders"
                        bindingAction="stream.mirror"
                        checked={profile.stream.mirror}
                        onChange={(mirror) => changeGroup("stream", { mirror })}
                      />
                      <Range label="Mirror limit" max={50} step={.1} value={profile.stream.mirrorLimit ?? 50} disabled={!profile.stream.mirror}
                        onChange={mirrorLimit => changeGroup('stream', {mirrorLimit})}
                        hint={profile.stream.mirrorLimit === undefined ? 'Legacy unlimited mirroring is preserved until you adjust this control.' : 'Maximum reflected area beyond each image edge. Lower values also limit camera correction.'} />
                      <Range label="Mirror softness" step={.1} value={profile.stream.mirrorSoftness ?? 0} disabled={!profile.stream.mirror}
                        onChange={mirrorSoftness => changeGroup('stream', {mirrorSoftness, mirrorLimit:profile.stream.mirrorLimit ?? 50})}
                        hint="Soften reflected scenery outside the real image." />
                      <Range label="Mirror stretch" step={.1} value={profile.stream.mirrorStretch ?? 0} disabled={!profile.stream.mirror}
                        onChange={mirrorStretch => changeGroup('stream', {mirrorStretch, mirrorLimit:profile.stream.mirrorLimit ?? 50})}
                        hint="Blend mirrored scenery toward stretched edge colors." />
                      <div className="panel-divider" />
                      <div className="select-field">
                        <label htmlFor="output-display">Output display</label>
                        <select
                          id="output-display"
                          value={profile.stream.displayId || "primary"}
                          onChange={(event) =>
                            changeGroup("stream", {
                              displayId: event.target.value,
                            })
                          }
                        >
                          <option value="primary">
                            {isBrowserPreview
                              ? "Primary display · browser preview"
                              : "Primary display · automatic"}
                          </option>
                          {displays
                            .filter((display) => display.id !== "primary")
                            .map((display) => (
                              <option key={display.id} value={display.id}>
                                {display.label}
                                {display.primary ? " · primary" : ""} ·{" "}
                                {display.width} × {display.height}
                              </option>
                            ))}
                          {missingOutputDisplay && (
                              <option value={profile.stream.displayId}>
                                {fallbackOutputDisplay ? 'Previously selected display · using primary' : 'Previously selected display · unavailable'}
                              </option>
                            )}
                        </select>
                        {fallbackOutputDisplay && <small>The saved output display is disconnected. Clean Output will open on the primary display. Your saved selection is kept for when it returns.</small>}
                      </div>
                      <div className="select-field">
                        <label htmlFor="output-window-mode">Window mode</label>
                        <select id="output-window-mode" value={profile.stream.windowMode ?? (profile.stream.fullscreen === false ? 'windowed' : 'fullscreen')}
                          onChange={event => changeGroup('stream', {windowMode:event.target.value, fullscreen:event.target.value === 'fullscreen'})}>
                          <option value="fullscreen">Fullscreen</option><option value="windowed">Windowed</option><option value="borderless">Borderless</option>
                        </select>
                        <small>Windowed and borderless use the output resolution. Save and apply output to resize the open window.</small>
                      </div>
                      {displayError && <Note tone="amber">{displayError}</Note>}
                      <div className="panel-divider" />
                      {[
                        ["idleOutput","When OpenXR frames stop","wait"],
                        ...(profile.stream.cockpitOnly ? [["outsideCarOutput","When outside the car","clone"]] : [])
                      ].map(([key,label,fallback]) => <div className="select-field" key={key}>
                        <label htmlFor={key}>{label}</label>
                        <select id={key} value={profile.stream[key] ?? fallback} onChange={e=>changeGroup("stream",{[key]:e.target.value})}>
                          <option value="wait">Show waiting screen</option><option value="hide">Hide until frames return</option><option value="transparent">Make window transparent</option>
                          <option value="close">Close output window</option><option value="clone">Clone a monitor</option>
                        </select>
                      </div>)}
                      <Toggle label="Only mirror OpenXR while in the car" checked={profile.stream.cockpitOnly === true}
                        description="Use the game's player telemetry to switch output when you return to the menus."
                        onChange={cockpitOnly => changeGroup("stream",{cockpitOnly})}/>
                      {(profile.stream.idleOutput === "clone" || (profile.stream.cockpitOnly && (profile.stream.outsideCarOutput ?? "clone") === "clone")) &&
                        <div className="select-field"><label htmlFor="clone-display">Monitor to clone</label>
                          <select id="clone-display" value={profile.stream.cloneDisplayId ?? "primary"} onChange={e=>changeGroup("stream",{cloneDisplayId:e.target.value})}>
                            <option value="primary">Primary display · automatic</option>
                            {displays.filter(d=>d.id!=="primary").map(d=><option key={d.id} value={d.id}>{d.label} · {d.width} × {d.height}</option>)}
                            {profile.stream.cloneDisplayId && profile.stream.cloneDisplayId !== "primary" && !displays.some(d=>d.id===profile.stream.cloneDisplayId) && <option value={profile.stream.cloneDisplayId}>Previously selected monitor · unavailable</option>}
                          </select><small>Place the output on a different monitor to keep it outside the capture.</small></div>}
                      <Note>
                        For a 2-PC setup, connect your capture card by HDMI and
                        set that output to an extended display in Windows.{" "}
                        <kbd>F11</kbd> toggles fullscreen; <kbd>Esc</kbd>{" "}
                        returns to windowed.
                      </Note>
                    </Panel>
                    <Panel title="Stabilization reserve" icon={ShieldCheck}>
                      <p className="panel-description">
                        Zoom in to leave image area around the output for stabilization. Reserve and framing preview live in the open clean output. Save to keep your changes; discard to restore saved framing.
                      </p>
                      <Range label="Global reserve" max={30}
                        value={Math.round(Object.values(profile.stream.reserve).reduce((sum, value) => sum + value, 0) / 4)}
                        hint="Reserves this percentage on each side. 13% keeps the central 74% (about 1.35× zoom). Fine-tune individual sides below."
                        onChange={(value) => changeGroup("stream", { reserve: { left: value, right: value, top: value, bottom: value } })} />
                      <details className="reserve-details">
                        <summary>Fine-tune individual sides{new Set(Object.values(profile.stream.reserve)).size > 1 ? " · Individual values" : " · All sides equal"}</summary>
                        {new Set(Object.values(profile.stream.reserve)).size > 1 && <p className="panel-description">The global control shows the average. Moving it sets all sides equally again.</p>}
                        <div className="crop-fields">
                        {["left", "right", "top", "bottom"].map((edge) => (
                          <Stepper
                            key={edge}
                            label={`Reserve ${edge}`}
                            value={profile.stream.reserve[edge]}
                            max={30}
                            onChange={(value) =>
                              change((next) => {
                                next.stream.reserve[edge] = value;
                              })
                            }
                          />
                        ))}
                      </div>
                      </details>
                      <Button onClick={discardFraming} disabled={!!busy || !dirty}>Discard framing changes</Button>
                      <details>
                        <summary>Stream crop</summary>
                        <p className="panel-description">Trim the stabilized picture after reserve and camera correction. Save and apply output to update the shot.</p>
                        {['left','right','top','bottom'].map(edge => <Range key={edge} label={`Stream crop ${edge}`} max={45} step={0.1}
                          value={profile.stream.crop?.[edge] ?? 0}
                          onChange={value => changeGroup('stream', {crop:{left:0,right:0,top:0,bottom:0,...profile.stream.crop,[edge]:value}})} />)}
                      </details>
                    </Panel>
                  </div>
                </div>
                <div className="settings-stack">
                  <Panel title="Camera behavior" icon={Eye}>
                    <label className="select-field" htmlFor="stream-camera-preset">
                      Camera preset
                      <select id="stream-camera-preset" value="" onChange={event => {
                        const tuning = cameraPreset(event.target.value);
                        changeGroup("stream", tuning);
                      }}>
                        <option value="" disabled>Apply tuning…</option>
                        {cameraPresets.map(({id,label}) => <option key={id} value={id}>{label}</option>)}
                      </select>
                    </label>
                    <div className="stream-actions">
                      <Button onClick={importSteadyXr} disabled={!!busy} title="Import a steadyXR INI as a new profile">Import steadyXR preset</Button>
                      <Button onClick={() => api.openSteadyTutorial()}>Watch camera tutorial</Button>
                    </div>
                    <p className="panel-description">Save and apply output to update camera tuning. Framing and reserve preview live.</p>
                    <div className="preset-label top">SOURCE EYE</div>
                    <Segmented
                      label="Stream source eye"
                      value={profile.stream.eye}
                      onChange={(eye) => changeGroup("stream", { eye })}
                      options={[
                        { value: 0, label: "Left eye" },
                        { value: 1, label: "Right eye" },
                      ]}
                    />
                    <div className="panel-divider" />
                    <Toggle label="Camera stabilization" checked={profile.stream.stabilize !== false}
                      onChange={stabilize => changeGroup("stream", {stabilize})}
                      description="Turn off motion smoothing and horizon and pitch correction together. Your tuning is saved." />
                    <Range
                      label={profile.stream.separateSmoothing ? "Roll smoothing" : "Motion smoothing"}
                      value={profile.stream.smoothing}
                      onChange={(smoothing) =>
                        changeGroup("stream", !profile.stream.separateSmoothing && profile.stream.horizontalSmoothing === profile.stream.smoothing && profile.stream.verticalSmoothing === profile.stream.smoothing ? {smoothing, horizontalSmoothing:smoothing, verticalSmoothing:smoothing} : {smoothing})
                      }
                    />
                    <Toggle label="Advanced smoothing" checked={profile.stream.separateSmoothing === true}
                      onChange={separateSmoothing => changeGroup("stream", {separateSmoothing})}
                      description="Tune horizontal and vertical head movement independently." />
                    {profile.stream.separateSmoothing && <>
                      <Range label="Horizontal smoothing" step={0.1} value={profile.stream.horizontalSmoothing} onChange={horizontalSmoothing => changeGroup("stream", {horizontalSmoothing})} />
                      <Range label="Vertical smoothing" step={0.1} value={profile.stream.verticalSmoothing} onChange={verticalSmoothing => changeGroup("stream", {verticalSmoothing})} />
                    </>}
                    <Range
                      label="Horizon lock"
                      value={profile.stream.horizonLock}
                      onChange={(horizonLock) =>
                        changeGroup("stream", { horizonLock })
                      }
                    />
                    <Toggle label="Adaptive roll leveling" checked={profile.stream.adaptiveHorizon === true}
                      onChange={adaptiveHorizon => changeGroup('stream', {adaptiveHorizon})}
                      description="Level small tilts more strongly while allowing deliberate head lean. Uses the Horizon lock strength above." />
                    <Range label="Pitch stabilization" step={.1} value={profile.stream.pitchLock ?? 0}
                      onChange={pitchLock => changeGroup('stream', {pitchLock})}
                      hint="Reduce small up/down movements around the starting view; larger looks remain possible. Press R in the output window to reset the reference." />
                    <p className="panel-description">In Clean Output, press <kbd>B</kbd> to compare the original camera for 20 seconds or return early. Press <kbd>P</kbd> to pause or resume capture.</p>
                    <Range
                      label="Horizontal framing"
                      hint="Previews live in the open clean output. Save to keep your changes."
                      value={profile.stream.offsetX}
                      min={-100}
                      max={100}
                      onChange={(offsetX) => changeGroup("stream", { offsetX })}
                    />
                    <Range
                      label="Vertical framing"
                      hint="Previews live in the open clean output. Save to keep your changes."
                      value={profile.stream.offsetY}
                      min={-100}
                      max={100}
                      onChange={(offsetY) => changeGroup("stream", { offsetY })}
                    />
                    <div className="panel-divider" />
                    <Toggle label="Keep full render area for stream" checked={usesFullRenderArea(profile)}
                      onChange={preserveFullFrame => changeGroup("stream", {preserveFullFrame})}
                      description="Keep the headset render area intact and apply configured extra area. Crop frames only the stream output; the contour is inactive. Save and restart the XR session to apply." />
                    <Toggle
                      label="Symmetric extra area"
                      bindingAction="stream.extraSymmetric"
                      description={
                        profile.stream.extraSymmetric
                          ? "Left and right move together"
                          : "Link both sides using the larger value"
                      }
                      checked={profile.stream.extraSymmetric === true}
                      onChange={setExtraSymmetric}
                    />
                    <Range
                      label="Extra area · left"
                      value={profile.stream.extraLeft}
                      max={30}
                      onChange={(value) => changeExtraArea("extraLeft", value)}
                    />
                    <Range
                      label="Extra area · right"
                      value={profile.stream.extraRight}
                      max={30}
                      onChange={(value) => changeExtraArea("extraRight", value)}
                    />
                  </Panel>
                  <Note
                    tone={usesFullRenderArea(profile) ? "violet" : "amber"}
                  >
                    {usesFullRenderArea(profile)
                      ? "The full render area and configured extra area supply the stream. Crop frames only the output; the contour is inactive. Save and restart the XR session to apply."
                      : "Crop and contour reduce the game view where supported. Extra stream area is inactive. Save and restart the XR session to apply."}
                  </Note>
                </div>
              </div>

);}
