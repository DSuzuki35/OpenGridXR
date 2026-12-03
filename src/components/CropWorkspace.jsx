import { useEffect, useRef, useState } from 'react';
import { Camera, RotateCcw } from 'lucide-react';
import { api, isBrowserPreview } from '../api.mjs';
import CropPreview from './ContourEditor.jsx';
import { Button, Note, Segmented } from './Controls.jsx';
import { cropPreviewGeometry } from './crop-preview-geometry.mjs';
import './CropWorkspace.css';

export default function CropWorkspace({profile}) {
  const [snapshot, setSnapshot] = useState(null);
  const [source, setSource] = useState('reference');
  const [capturing, setCapturing] = useState(false);
  const [error, setError] = useState('');
  const request = useRef(0);
  // A new component instance owns its own request generation. Leaving this
  // page or switching its profile/game key invalidates every pending response.
  useEffect(() => () => { request.current += 1; }, []);
  const unavailable = isBrowserPreview || typeof api.captureCropPreview !== 'function';
  async function capture() {
    if (capturing || unavailable) return;
    const generation = ++request.current;
    setCapturing(true);
    setError('');
    try {
      const result = await api.captureCropPreview({profileId:profile.id,game:profile.game});
      if (request.current !== generation) return;
      setSnapshot(result);
      setSource('screenshot');
    } catch (failure) {
      if (request.current === generation) setError(failure.message || 'Could not capture the eye. Start your sim in OpenXR and try again.');
    } finally {
      if (request.current === generation) setCapturing(false);
    }
  }
  const showing = source === 'screenshot' ? snapshot : null;
  return <section className="crop-workspace" aria-label="Crop guide">
    <div className="crop-preview-toolbar">
      <div>
        <h2>Crop guide</h2>
        <p>{showing ? 'Eye screenshot · still image' : 'Reference illustration · not a game capture'}</p>
      </div>
      <Button icon={Camera} disabled={capturing || unavailable} onClick={capture}>
        {capturing ? 'Capturing…' : snapshot ? 'Retake screenshot' : 'Capture eye screenshot'}
      </Button>
    </div>
    {snapshot && <div className="crop-preview-sources">
      <Segmented label="Crop guide source" value={source} onChange={setSource} options={[{value:'screenshot',label:'Screenshot'},{value:'reference',label:'Illustration'}]}/>
      <Button variant="ghost" icon={RotateCcw} disabled={capturing} onClick={() => {setSnapshot(null);setSource('reference');setError('');}}>Clear screenshot</Button>
    </div>}
    <CropPreview profile={profile} snapshot={showing}/>
    {showing && <p className="crop-capture-details">
      {snapshot.eye === 'right' ? 'Right' : 'Left'} eye · {snapshot.width} × {snapshot.height} px · Captured <time dateTime={new Date(snapshot.capturedAt).toISOString()}>{new Date(snapshot.capturedAt).toLocaleString()}</time>
    </p>}
    <p className="crop-preview-help">Adjust each edge independently in 0.1% steps. The dark area is removed. Save and restart the sim to apply crop changes.</p>
    {showing && cropPreviewGeometry(showing).partial && <Note tone="amber">This screenshot was already cropped. Hatched areas were not captured. For a full-eye reference, enable Disable crop, save, restart the sim, then capture again.</Note>}
    {error && <div role="alert"><Note tone="amber">{error}</Note></div>}
    <p className="crop-preview-help" role="status" aria-live="polite">{capturing ? 'Waiting for an OpenXR eye frame…' : unavailable ? 'Eye screenshots are available in the desktop app with a running OpenXR sim.' : 'Capture uses the running session’s eye. To change it, select an eye in Stream, save and restart the sim. Screenshots are not included in profiles.'}</p>
  </section>;
}
