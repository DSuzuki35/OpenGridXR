export const wheelModels = Object.freeze([
  {id:"hyper-p1", name:"GSI Hyper P1", width:.30, screenHeight:620, ledDevice:1},
  {id:"hyper-sl", name:"GSI Hyper SL", width:.30, screenHeight:0, ledDevice:2},
  {id:"gxl", name:"GSI GXL V2", width:.30, screenHeight:0, ledDevice:3},
  {id:"gt-max", name:"GSI GT-MAX 32", width:.32, screenHeight:576, ledDevice:4},
  {id:"fpe2", name:"GSI FPE2", width:.30, screenHeight:604, ledDevice:5},
  {id:"ascher-artura", name:"Ascher Artura Ultimate", width:.30, screenHeight:608, ledDevice:6},
  {id:"artemis", name:"GSI Artemis", width:.28944, screenHeight:603, ledDevice:7, driverAsset:"artemis"},
  {id:"x29-plus", name:"GSI X29+", width:.29137, screenHeight:0, ledDevice:8, driverAsset:"x29-plus", virtualLightsOnly:true},
]);
export function hasWheelScreen(modelId) {
  return !wheelModels.some(model => model.id === modelId && model.screenHeight === 0);
}
export function hasWheelLights(modelId) {
  return !wheelModels.some(model => model.id === modelId && model.leds === false);
}
export function hasWheelDriver(modelId) {
  return wheelModels.some(model => model.id === modelId && model.driver !== false);
}
export function wheelDriverAsset(modelId) {
  return !hasWheelDriver(modelId) ? "" : wheelModels.find(model => model.id === modelId)?.driverAsset || (modelId === "ascher-artura" ? "ascher-artura" : "fpe2");
}
export const driverThemes = Object.freeze(["Purple", "Black", "Red", "Blue", "White"]);
export const driverDefaults = Object.freeze({ driverEnabled: false, driverGloveTheme: 0, driverSuitTheme: 0, driverTorso: false, driverLegs: false });
export const driverFitDefaults = Object.freeze({ driverSeatHeight: 0, driverSeatDistance: 0, driverShoulderWidth: 1, driverTorsoLean: 0, driverLegLength: 1, driverKneeHeight: 0 });
export const driverFitRanges = Object.freeze({ driverSeatHeight: [-.3, .3], driverSeatDistance: [-.3, .4], driverShoulderWidth: [.75, 1.25], driverTorsoLean: [-20, 30], driverLegLength: [.7, 1.15], driverKneeHeight: [-.15, .15] });
export const centeredDriverAxis = Object.freeze({ pivotX: 0, pivotY: 0, pivotZ: 0, steeringTilt: 0 });
export function supportsDriverAxis({ pivotX = 0, pivotY = 0, pivotZ = 0, steeringTilt = 0 }) {
  return pivotX * pivotX + pivotY * pivotY + pivotZ * pivotZ <= 0.00250001 && Math.abs(steeringTilt) <= 10;
}
export function wheelLightDevice(modelId, customDevice = 0) {
  const model = wheelModels.find(model => model.id === modelId);
  return model ? model.ledDevice || 0 : customDevice;
}
export const recenterKeys = [
  ...Array.from({length:12}, (_,i) => 'F' + (i+1)),
  ...'ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789',
  'Space','Home','End','Insert','Delete','PageUp','PageDown','Up','Down','Left','Right','Backspace','Tab','Enter','Pause',
];
const recenterChord = new RegExp("^(?:Ctrl\\+)?(?:Alt\\+)?(?:Shift\\+)?(" + recenterKeys.join("|") + ")$");
export const spatialDefaults = () => ({ enabled: false, recenterShortcut: "", pixelBudgetMP: 60, items: [] });
export const spatialPositionLimits = Object.freeze({ x: [-5, 5], y: [-5, 5], z: [-10, -0.1] });
export const steeringDefaults = Object.freeze({ steeringFollow: false, pivotX: 0, pivotY: 0, pivotZ: 0, steeringTilt: 0 });
export const steeringInputDefaults = Object.freeze({ source: "telemetry", deviceId: "", axis: "x", lockDegrees: 900, invert: false });
export const steeringAxes = Object.freeze(["x", "y", "z", "rx", "ry", "rz", "slider0", "slider1"]);
export const poseRanges = Object.freeze({ ...spatialPositionLimits, yaw: [-180,180], pitch: [-180,180], roll: [-180,180], widthMeters: [0.1,3] });
export const steeringRanges = Object.freeze({ pivotX: [-5,5], pivotY: [-5,5], pivotZ: [-5,5], steeringTilt: [-90,90] });
const placementKeys = ["anchor", ...Object.keys(poseRanges), ...Object.keys(steeringDefaults), ...Object.keys(driverFitDefaults)];
export function overlayPlacement(item, carId) {
  return (item.kind === "url" && carId && item.carPlacements?.find(pose => pose.carId === carId)) || item;
}
export function overlayDriverFit(item, carId) {
  const pose = overlayPlacement(item, carId);
  return Object.fromEntries(Object.entries(driverFitDefaults).map(([key, fallback]) => [key, pose[key] ?? item[key] ?? fallback]));
}
export function updateCarPlacement(item, carId, patch) {
  if (item.kind !== "url" || !carId) throw new Error("Choose a dashboard and enter a car to save its placement.");
  const placements = item.carPlacements || [];
  const current = { ...steeringDefaults, ...overlayDriverFit(item, carId), ...overlayPlacement(item, carId), ...patch };
  const pose = { carId, ...Object.fromEntries(placementKeys.map(key => [key, current[key]])) };
  if (placements.some(entry => entry.carId === carId))
    return { ...item, carPlacements: placements.map(entry => entry.carId === carId ? pose : entry) };
  if (placements.length >= 256) throw new Error("This dashboard already has 256 saved car placements.");
  return { ...item, carPlacements: [...placements, pose] };
}
const carIdPattern = /^(?:iracing-[1-9]\d*|lmu-[0-9a-f]+)$/;
// Names are for display only. They stay beside the poses, so older versions still accept the profile.
export function saveCarPlacement(settings, itemId, car, patch = {}) {
  const items = settings.items.map(item => item.id === itemId ? updateCarPlacement(item, car.id, patch) : item);
  return { items, carNames: nameCar(settings.carNames, car) };
}
export function nameCar(carNames, car) {
  const name = String(car?.name || "").replace(/[\x00-\x1f]/g, "").trim().slice(0, 80).trim();
  return { ...carNames, ...(name && carIdPattern.test(car.id) && { [car.id]: name }) };
}
// Placements saved before names were kept have only an ID. LMU IDs hold the model name in lower case, as hex.
export function carLabel(carId, carNames) {
  if (carNames?.[carId]) return carNames[carId];
  const lmu = /^lmu-((?:[2-7][0-9a-f])+)$/.exec(carId);
  if (lmu) return lmu[1].replace(/../g, hex => String.fromCharCode(parseInt(hex, 16)));
  return carId.replace(/^iracing-(\d+)$/, "iRacing car $1");
}
export function removeCarPlacement(settings, itemId, carId) {
  const items = settings.items.map(item => item.id === itemId
    ? { ...item, carPlacements: (item.carPlacements || []).filter(pose => pose.carId !== carId) } : item);
  const used = new Set(items.flatMap(item => (item.carPlacements || []).map(pose => pose.carId)));
  return { items, carNames: Object.fromEntries(Object.entries(settings.carNames || {}).filter(([id]) => used.has(id))) };
}
export function createSpatialOverlay() {
  return { id: globalThis.crypto.randomUUID(), name: "New overlay", enabled: false, showInStream: false, cockpitOcclusion: false, kind: "url", url: "", windowId: "", displayId: "", shortcut: "", interaction: "mouse", precisionScale: 1.75, precisionShortcut: "", width: 1024, height: 576, fps: 10,
    ...steeringDefaults, anchor: "local", x: 0, y: -0.35, z: -1, yaw: 0, pitch: 0, roll: 0, widthMeters: 0.6, opacity: 100 };
}
export function createQuickMenuOverlay() {
  return { ...createSpatialOverlay(), name: "OpenGrid menu", kind: "menu", interaction: "head", anchor: "local", showInStream: false,
    width: 1024, height: 768, fps: 15, x: 0, y: 0, z: -1, widthMeters: 0.9, shortcut: "Ctrl+Alt+F5", selectShortcut: "Ctrl+Alt+F4" };
}
// Menu keys share the toolkit shortcut namespace, including saved inactive sources.
export function spatialShortcutEntries(profile) {
  return [
    ["overlay", "toggleShortcut", profile.overlay?.toggleShortcut ?? "Ctrl+Alt+F10"],
    ["overlay", "cycleShortcut", profile.overlay?.cycleShortcut ?? "Ctrl+Alt+F11"],
    ["colorCorrection", "cycleShortcut", profile.colorCorrection?.cycleShortcut ?? "Ctrl+Alt+F6"],
    ["spatialOverlays", "recenterShortcut", profile.spatialOverlays?.recenterShortcut || ""],
    ...(profile.spatialOverlays?.items || []).flatMap(item => [
      [item.id, "shortcut", item.shortcut || ""], [item.id, "precisionShortcut", item.precisionShortcut || ""],
      ...(item.kind === "url" ? [[item.id, "resetShortcut", item.resetShortcut || ""]] : []),
      ...(item.kind === "menu" ? [[item.id, "selectShortcut", item.selectShortcut || ""]] : []),
    ]),
  ];
}
export function occupiedShortcuts(profile, ownerId, field) {
  const menuIds = new Set(profile.spatialOverlays?.items?.filter(item => item.kind === "menu").map(item => item.id));
  return spatialShortcutEntries(profile)
    .filter(([id, name]) => id !== ownerId || name !== field)
    .filter(([id, name]) => {
      // Preserve the existing HUD and color shortcut combinations.
      if (!["overlay", "colorCorrection"].includes(ownerId)) return true;
      return name === "resetShortcut" || name === "recenterShortcut" || menuIds.has(id) ||
        (ownerId === "overlay" && id === "overlay");
    })
    .map(([, , chord]) => chord)
    .filter(Boolean);
}
export function validateSpatialShortcuts(profile) {
  const entries = spatialShortcutEntries(profile);
  for (const [id, field, value] of entries) {
    const menu = profile.spatialOverlays?.items?.some(item => item.id === id && item.kind === "menu");
    if (value && (menu || field === "recenterShortcut" || field === "resetShortcut") &&
        entries.some(([owner, key, chord]) => chord === value && (owner !== id || key !== field)))
      throw new Error("Spatial overlay shortcut conflicts with another toolkit shortcut.");
  }
}
function fail() { throw new Error("Invalid spatial overlay settings."); }
const range = (v, low, high, integer = false) => typeof v === "number" && Number.isFinite(v) && v >= low && v <= high && (!integer || Number.isInteger(v));
function validatePlacement(p) {
  if (!p || !["head", "local"].includes(p.anchor)) fail();
  if (p.steeringFollow !== undefined && typeof p.steeringFollow !== "boolean") fail();
  for (const [key, bounds] of Object.entries(poseRanges)) if (!range(p[key], ...bounds)) fail();
  for (const [key, bounds] of Object.entries(steeringRanges)) if (p[key] !== undefined && !range(p[key], ...bounds)) fail();
  for (const [key, bounds] of Object.entries(driverFitRanges)) if (p[key] !== undefined && !range(p[key], ...bounds)) fail();
}
export function validateSpatialOverlays(s) {
  if (!s || typeof s.enabled !== "boolean" || !range(s.pixelBudgetMP, 15, 180, true) || !Array.isArray(s.items) || s.items.length > 15) fail();
  if (s.steeringInput !== undefined) {
    const input = s.steeringInput;
    if (!input || !["telemetry", "device"].includes(input.source) || typeof input.deviceId !== "string" ||
        (input.deviceId !== "" && !/^dinput:\{[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\}$/.test(input.deviceId)) ||
        !steeringAxes.includes(input.axis) || !range(input.lockDegrees, 90, 2520, true) || typeof input.invert !== "boolean") fail();
  }
  const validShortcut = value => value === undefined || (typeof value === "string" && (value === "" || /^(?:Ctrl\+)?(?:Alt\+)?(?:Shift\+)?F(?:[1-9]|1[0-2])$/.test(value)));
  if (s.recenterShortcut !== undefined && s.recenterShortcut !== "" &&
      (typeof s.recenterShortcut !== "string" || !recenterChord.test(s.recenterShortcut))) fail();
  if (s.carNames !== undefined && (!s.carNames || typeof s.carNames !== "object" || Array.isArray(s.carNames) ||
      Object.keys(s.carNames).length > 15 * 256 || Object.entries(s.carNames).some(([id, name]) => id.length > 64 || !carIdPattern.test(id) ||
        typeof name !== "string" || !name.trim() || name.length > 80 || /[\x00-\x1f]/.test(name)))) fail();
  const ids = new Set();
  let menuCount = 0;
  for (const o of s.items) {
    if (!o || typeof o.id !== "string" || !/^[0-9a-f-]{36}$/i.test(o.id) || ids.has(o.id) ||
        typeof o.name !== "string" || !o.name.trim() || o.name.length > 80 || /[\x00-\x1f]/.test(o.name) || typeof o.enabled !== "boolean" ||
        !["url", "window", "desktop", "menu"].includes(o.kind) || !["head", "local"].includes(o.anchor) ||
        typeof o.url !== "string" || o.url.length > 2048 || typeof o.windowId !== "string" || o.windowId.length > 100 ||
        (o.windowId !== "" && !/^window:\d+:\d+$/.test(o.windowId))) fail();
    if (!validShortcut(o.resetShortcut) || (o.resetShortcut && o.kind !== "url")) fail();
    if (o.wheelModel !== undefined && (typeof o.wheelModel !== "string" || (o.wheelModel &&
        (o.kind !== "url" || (!wheelModels.some(model=>model.id===o.wheelModel) && !/^[a-f0-9]{64}$/.test(o.wheelModel)))))) fail();
    if (o.wheelLights !== undefined && typeof o.wheelLights !== "boolean") fail();
    if (o.wheelUltraLink !== undefined && typeof o.wheelUltraLink !== "boolean") fail();
    if (o.wheelAmbientLight !== undefined && !range(o.wheelAmbientLight, 0, 100)) fail();
    if (o.wheelDevice !== undefined && !range(o.wheelDevice,0,wheelModels.length,true)) fail();
    if (o.wheelName !== undefined && (typeof o.wheelName !== "string" || o.wheelName.length>80 || /[\x00-\x1f]/.test(o.wheelName))) fail();
    for (const [key, fallback] of Object.entries(driverDefaults)) {
      const value = o[key];
      if (value !== undefined && (typeof fallback === "boolean" ? typeof value !== "boolean" : !range(value, 0, driverThemes.length - 1, true))) fail();
    }
    if (o.driverEnabled && !hasWheelDriver(o.wheelModel)) fail();
    if (o.showInStream !== undefined && typeof o.showInStream !== "boolean") fail();
    if (o.cockpitOcclusion !== undefined && typeof o.cockpitOcclusion !== "boolean") fail();
    validatePlacement(o);
    if (o.carPlacements !== undefined) {
      if (!Array.isArray(o.carPlacements) || o.carPlacements.length > 256 || (o.kind !== "url" && o.carPlacements.length)) fail();
      const carIds = new Set();
      for (const pose of o.carPlacements) {
        validatePlacement(pose);
        if (typeof pose.carId !== "string" || pose.carId.length > 64 || !carIdPattern.test(pose.carId) || carIds.has(pose.carId) || Object.keys(pose).some(key => key !== "carId" && !placementKeys.includes(key))) fail();
        carIds.add(pose.carId);
      }
    }
    if (o.displayId !== undefined && (typeof o.displayId !== "string" || (o.displayId !== "" && !/^-?\d{1,20}$/.test(o.displayId)))) fail();
    if (o.shortcut !== undefined && (typeof o.shortcut !== "string" || (o.shortcut !== "" && !/^(?:Ctrl\+)?(?:Alt\+)?(?:Shift\+)?F(?:[1-9]|1[0-2])$/.test(o.shortcut)))) fail();
    // Accept the former experiment only to migrate existing profiles on load.
    if (o.interaction !== undefined && !["mouse", "head", "gaze"].includes(o.interaction)) fail();
    if (o.winkClicks !== undefined && typeof o.winkClicks !== "boolean") fail();
    if (o.precisionScale !== undefined && !range(o.precisionScale, 1, 3)) fail();
    if (o.precisionShortcut !== undefined && (typeof o.precisionShortcut !== "string" || (o.precisionShortcut !== "" && !/^(?:Ctrl\+)?(?:Alt\+)?(?:Shift\+)?F(?:[1-9]|1[0-2])$/.test(o.precisionShortcut)))) fail();
    if (o.precisionShortcut && o.precisionShortcut === o.shortcut) fail();
    if (o.selectShortcut !== undefined && (typeof o.selectShortcut !== "string" || (o.selectShortcut !== "" && !/^(?:Ctrl\+)?(?:Alt\+)?(?:Shift\+)?F(?:[1-9]|1[0-2])$/.test(o.selectShortcut)))) fail();
    if (o.kind === "menu" && (++menuCount > 1 || o.anchor !== "local" || o.interaction !== "head" || o.showInStream !== false || o.fps > 15 || o.url || o.windowId || o.displayId || o.precisionShortcut)) fail();
    if (o.kind === "menu" && o.shortcut && o.shortcut === o.selectShortcut) throw new Error("Menu shortcut conflicts with selection shortcut.");
    ids.add(o.id);
    if (o.url) {
      let url; try { url = new URL(o.url); } catch { fail(); }
      if (!["http:", "https:"].includes(url.protocol) || url.username || url.password || /[\x00-\x20]/.test(o.url)) fail();
    }
    for (const [key, low, high, integer] of [["width",256,1920,true],["height",128,1080,true],["fps",1,30,true],["opacity",0,100]])
      if (!range(o[key], low, high, integer)) fail();
  }
}
export function validateCentering(c) {
  if (!c || typeof c.gameShortcut !== "string" || (c.gameShortcut !== "" && !/^(?:Ctrl\+)?(?:Alt\+)?(?:Shift\+)?F(?:[1-9]|1[0-2])$/.test(c.gameShortcut)) || !range(c.delaySeconds, 1, 5, true)) throw new Error("Invalid VR centering settings.");
}
export function effectiveOverlayRates(settings) {
  const budget = settings.pixelBudgetMP * 1e6;
  const requested = settings.items.map((o) => settings.enabled && o.enabled && o.opacity > 0 ? o.fps : 0);
  const total = settings.items.reduce((n, o, i) => n + o.width * o.height * requested[i], 0);
  const factor = total ? Math.min(1, budget / total) : 0;
  let remaining = budget;
  // Order is priority when the budget cannot fund even 1 Hz for every source.
  return settings.items.map((o, i) => {
    if (!requested[i]) return 0;
    const pixels = o.width * o.height;
    const fps = Math.max(0, Math.min(Math.max(1, Math.floor(requested[i] * factor)), Math.floor(remaining / pixels)));
    remaining -= fps * pixels;
    return fps;
  });
}
