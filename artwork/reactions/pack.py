"""Cut four nonverbal effects from mvVoiceActing's CC0 recording.
https://freesound.org/people/mvVoiceActing/sounds/238641/
Source: voice-238641.mp3 (Freesound HQ preview). Repack with Python 3 and ffmpeg.
"""
import array
import math
from pathlib import Path
import struct
import subprocess
import sys
import wave

root = Path(__file__).resolve().parent
rate = 24000

def ffmpeg(data, *args):
    return subprocess.run(['ffmpeg', '-v', 'error', *args, 'pipe:1'],
                          input=data, stdout=subprocess.PIPE, check=True).stdout

def pcm(blob):
    samples = array.array('h', blob)
    if sys.byteorder != 'little':
        samples.byteswap()
    return samples

src = pcm(ffmpeg(b'', '-i', str(root/'voice-238641.mp3'), '-ac', '1', '-ar', str(rate),
                 '-af', 'highpass=f=170,lowpass=f=8400', '-f', 's16le'))
effects = [
    # trigger, start and end seconds, speed, wobble
    ('tap',   1.622, 1.983, 1.01, 0),
    ('pat',   2.825, 3.343, 1.00, 0),
    ('dizzy', 0.504, 0.967, 0.82, 0.18),
    ('huff',  0.538, 0.885, 0.96, 0),
]
clips = []
demo = bytearray()
for name, start, end, speed, wobble in effects:
    pos = start*rate
    part = []
    while pos < end*rate:
        i = int(pos)
        part.append(src[i] + (pos-i)*(src[i+1]-src[i]))
        fall = min(0.28, len(part)/rate*1.1) if name=='huff' else 0
        pos += speed - fall + wobble*math.sin(2*math.pi*5.6*len(part)/rate)
    rms = math.sqrt(sum(s*s for s in part)/len(part))
    gain = min(4700/rms, 21700/max(map(abs,part)))
    # Avoid clicks at a cut. Keep silence out of the firmware asset.
    raw = b''.join(struct.pack('<h',round(s*gain*min(1,i/120,(len(part)-1-i)/600)))
                   for i,s in enumerate(part))
    encoded = ffmpeg(raw, '-f','s16le','-ar',str(rate),'-ac','1','-i','pipe:0',
                     '-c:a','pcm_mulaw','-f','mulaw')
    decoded = ffmpeg(encoded,'-f','mulaw','-ar',str(rate),'-ac','1','-i','pipe:0','-f','s16le')
    assert len(decoded)==len(raw) and len(encoded)==len(part)
    samples = pcm(decoded)
    assert 1000 < max(map(abs,samples)) < 24000 and samples[0]==samples[-1]==0
    print(name, round(len(samples)/24), 'ms, peak',max(map(abs,samples)))
    clips.append(encoded)
    demo.extend(decoded+bytes(16800))

indices = [10]
for clip in clips:
    indices.append(indices[-1]+len(clip))
assert indices[-1] < 54000
blob = struct.pack('<5H',*indices)+b''.join(clips)
(root/'../../firmware/main/reactions.dat').write_bytes(blob)
print(len(blob),'bytes')
with wave.open(str(root/'Luma-reactions.wav'),'wb') as f:
    f.setparams((1,2,rate,0,'NONE','not compressed'))
    f.writeframes(demo)
