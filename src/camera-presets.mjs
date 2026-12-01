// SteadyXR 1.1.0 built-ins (preview/main.cpp, composition.cpp and
// assets/dan-suzuki.ini.in). Global crop is total reserve along each axis;
// CropLeft/Right/Top/Bottom are separate, post-reserve stream trims.
export const cameraPresets = Object.freeze([
  {id: 'responsive', label: 'Responsive'},
  {id: 'comfort', label: 'Stream Comfort'},
  {id: 'strong', label: 'Strong Leveling'},
  {id: 'steadyxr-dan-motion', label: 'SteadyXR Dan Suzuki (Motion)'},
  {id: 'steadyxr-dan-no-motion', label: 'SteadyXR Dan Suzuki (No Motion)'},
  {id: 'dan-suzuki-motion-on', label: 'Dan Suzuki Motion On'},
  {id: 'dan-suzuki', label: 'Dan Suzuki (Legacy Motion)'},
  {id: 'dan-no-motion', label: 'Dan Suzuki (Legacy No Motion)'},
].map(Object.freeze));

const presets = {
  natural: { smoothing: 25, horizonLock: 25, crop: 8, mirrorLimit: 10, mirrorSoftness: 60 },
  comfort: { smoothing: 60, horizonLock: 50, crop: 12, mirrorLimit: 12, mirrorSoftness: 70 },
  strong: { smoothing: 70, horizonLock: 85, crop: 15, mirrorLimit: 12, mirrorSoftness: 75 },
};

const uniformSmoothing = smoothing => ({smoothing, separateSmoothing: false,
  horizontalSmoothing: smoothing, verticalSmoothing: smoothing});
const reserve = edge => ({left: edge, right: edge, top: edge, bottom: edge});

const legacyDan = () => ({
  stabilize: true, ...uniformSmoothing(82.5), horizonLock: 21.1, adaptiveHorizon: true, pitchLock: 3.3,
  eye: 1, offsetX: -77, offsetY: -28.3, reserve: reserve(18), crop: reserve(0), framingMode: 'legacy',
  mirror: true, mirrorLimit: 29.3, mirrorSoftness: 100, mirrorStretch: 31.6,
  preserveFullFrame: true, extraSymmetric: true, extraLeft: 0, extraRight: 0,
});

export function cameraPreset(id) {
  // Keep the original OpenGrid IDs and their framing available unchanged.
  if (id === 'dan-suzuki') return legacyDan();
  if (id === 'dan-no-motion') return {...legacyDan(), ...uniformSmoothing(40), mirrorLimit: 10};
  if (id === 'steadyxr-dan-motion' || id === 'steadyxr-dan-no-motion') return {
    ...legacyDan(), ...uniformSmoothing(id === 'steadyxr-dan-motion' ? 82.5 : 40),
    mirrorLimit: id === 'steadyxr-dan-motion' ? 29.3 : 10,
    reserve: reserve(9.7), crop: {left: 0, right: 32.8, top: 0, bottom: 0},
    offsetX: -11.7, offsetY: -35, width: 3840, height: 2160, fps: 60,
    fullscreen: true, windowMode: 'fullscreen', framingMode: 'steadyxr',
  };
  // Snapshot of Dan's active SteadyXR.ini, deliberately a new preset rather
  // than a replacement for either upstream or legacy OpenGrid Dan settings.
  if (id === 'dan-suzuki-motion-on') return {
    ...legacyDan(), smoothing: 74.2, separateSmoothing: true,
    horizontalSmoothing: 48.6, verticalSmoothing: 85.5,
    horizonLock: 16, adaptiveHorizon: false, reserve: reserve(16.6), crop: reserve(0),
    offsetX: -62.6, offsetY: -35, width: 3840, height: 2160, fps: 72,
    fullscreen: true, windowMode: 'fullscreen', framingMode: 'steadyxr',
  };
  if (id === 'responsive') id = 'natural';
  if (!Object.hasOwn(presets, id)) throw new Error(`Unknown camera preset: ${id}`);
  const {crop, ...camera} = presets[id];
  return {...camera, ...uniformSmoothing(camera.smoothing), stabilize: true, adaptiveHorizon: true, mirror: true,
    reserve: reserve(crop / 2)};
}
