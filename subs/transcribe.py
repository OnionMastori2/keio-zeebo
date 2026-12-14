import sys, json, glob, os
import numpy as np
from faster_whisper import WhisperModel
src = sys.argv[1]; out = sys.argv[2]; model = sys.argv[3] if len(sys.argv) > 3 else 'small.en'
m = WhisperModel(model, device='cpu', compute_type='int8', cpu_threads=2)
res = json.load(open(out)) if os.path.exists(out) else {}
for f in sorted(glob.glob(os.path.join(src, 'cd*.raw'))):
    k = os.path.basename(f)[:4]
    if k in res: continue
    audio = np.fromfile(f, dtype=np.int16).astype(np.float32) / 32768.0
    segs, info = m.transcribe(audio, language='en', vad_filter=True, beam_size=5,
                              condition_on_previous_text=False, word_timestamps=True,
                              initial_prompt='Keio Flying Squadron. Rami, Spot, Grandma, Dr. Pon, the Ark, raccoon.')
    res[k] = [{'s': round(s.start, 2), 'e': round(s.end, 2), 't': s.text.strip(), 'p': round(s.no_speech_prob, 2)} for s in segs]
    json.dump(res, open(out, 'w'), indent=1, ensure_ascii=False)
    print(k, len(res[k]), flush=True)
