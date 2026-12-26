import numpy as np
from analysis import HOP, convert_raw_data
from scipy.signal import find_peaks # replace with my own?
from oscillators import osc

VOICES_DEFAULT=16

SLICE_DEFAULT=200
MULTIPLIER_DEFAULT=8

TUNE_DEFAULT=0
OCTAVE_DEFAULT=0
BLUR_DEFAULT=0.2 # 0 = instant, 1 = frozen loudness
GLIDE_DEFAULT=0.3 # seconds, 0 = instant pitch

CF_DEFAULT = 1000 # center frequency
BANDWIDTH_DEFAULT = 4 # range is 2 - 20
NOTCH_DEFAULT=False

WAVE_DEFAULT='triangle'

SUB_DEFAULT=True


FREEZE_DEFAULT=0

FEEDBACK_DEFAULT=0
SOFTCLIP_DEFAULT=1.0

MIX_DEFAULT=0.5
    

def band_limit(mag, f, center=480, width_oct=2, notch=False):
    lo = center * 2 ** (-width_oct / 2)
    hi = center * 2 ** (width_oct / 2)
    inside = (f >= lo) & (f <= hi)
    keep = ~inside if notch else inside
    keep &= (f >= 20) & (f <= 11500)
    return np.where(keep, mag, 0)



def resynth(f, t, Z, sr, slice, muliplier, glide, bandwidth, notch, voices, blur, wave, cf, tune, octave, freeze, fb_ratio, softclip, N=None, g=None):
    amp, freq, phase = np.zeros(voices), np.zeros(voices), np.zeros(voices)
    target_amp, target_freq = np.zeros(voices), np.zeros(voices)
    feedback = np.zeros(HOP)
    out = []
    sub_out= []
    if N is None:
        N = max(1, round((slice * muliplier / 1000) * sr/HOP))
    if g is None:
        g = np.exp(-HOP / sr / glide) if glide > 0 else 0.0
    for i in range(Z.shape[1]):
        if i % N == 0:
            mag = np.abs(Z[:,i])
            peaks, _ = find_peaks(band_limit(mag, f, center=cf, width_oct=bandwidth, notch=notch))
            top = np.sort(peaks[np.argsort(mag[peaks])[-voices:]])
            k = len(top) # in case there are fewer peaks than voices
            target_amp[:] = 0 # zero out the array
            target_amp[:k] = 2 * mag[top] # grabbing the amplitudes
            target_freq[:k] = f[top]
        old_amp = amp.copy()
        
        ### reeffecting ###
        ## tuning ##
        freq = freq * (2**(octave + (tune/12)))
        ## effects ##
        amp = (blur * amp) + (1-blur) * target_amp # blurs by combining old amplitude with new one
        freq = g * freq + (1-g) * target_freq # glides by combining old frequency with new one
        
        
        block = np.zeros(HOP)
        for v in range(voices):
            dt = freq[v]/sr # how much one cycle of the oscillator covers in a sample
            p = phase[v] + ((2 * np.pi * dt) * np.arange(HOP)) # istft manually 
            block += np.linspace(old_amp[v], amp[v], HOP) * osc(p, wave, dt) # adds the voice to the output block 
            phase[v] = (phase[v] + 2 * np.pi * dt * HOP) % (2 * np.pi) # adjusts phase point
        block += feedback
        out.append(softclip(block))
        feedback = block * fb_ratio 
    
    return out

def mix(dry, wet, mix):
    n = min(len(dry), len(wet))
    mixed = (1 - mix) * dry[:n] + (mix * wet[:n])
    return peak_limit(mixed) 

def peak_limit(signal):
    peak = np.max(np.abs(signal))
    if peak > 1:
        return signal/ peak
    else:
        return signal

def soft_clip(x, drive=1.0):
    return np.tanh(drive * x) / np.tanh(drive) 

def brain(
    audio, 
    sr, 
    mix=MIX_DEFAULT,
    slice=SLICE_DEFAULT, 
    muliplier=MULTIPLIER_DEFAULT, 
    glide=GLIDE_DEFAULT, 
    bandwidth=20, 
    notch=True, 
    voices=VOICES_DEFAULT, 
    blur=BLUR_DEFAULT, 
    wave=WAVE_DEFAULT, 
    sub=SUB_DEFAULT, 
    cf=CF_DEFAULT, 
    tune=TUNE_DEFAULT,
    octave=OCTAVE_DEFAULT,
    freeze=FREEZE_DEFAULT,
    feedback=FEEDBACK_DEFAULT,
    softclip=SOFTCLIP_DEFAULT,
    N=None, 
    g=None):
    
    f,t,Z = convert_raw_data(audio, sr) # stftp
    output = resynth(f, t, Z, sr, slice, muliplier, glide, bandwidth, notch, voices, blur, wave, cf, tune, octave, freeze,feedback, softclip, N, g)
    return mix(audio, output, mix)