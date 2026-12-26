import numpy as np
from scipy.signal import find_peaks
from oscillators import osc
import soundfile as sf
from scipy.optimize import linear_sum_assignment

MAX_VOICES = 100
SLOTS = 2 * MAX_VOICES     # spares for crossfading
NEAR = 2 / 12              # 2 semitones, in octaves

NPERSEG = 2048
NOVERLAP = 1536

HOP = NPERSEG - NOVERLAP #512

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

def soft_clip(x, drive=1.0):
    return np.tanh(drive * x) / np.tanh(drive) 


class Brain:
    def __init__(self, sr, **params):
        self.sr = sr
        # controls: safe to change between process() calls
        self.voices, self.slice_ms, self.multiplier = VOICES_DEFAULT, SLICE_DEFAULT, MULTIPLIER_DEFAULT
        self.blur, self.glide = BLUR_DEFAULT, GLIDE_DEFAULT
        self.cf, self.bandwidth, self.notch = CF_DEFAULT, BANDWIDTH_DEFAULT, NOTCH_DEFAULT
        self.wave, self.octave, self.tune = WAVE_DEFAULT, OCTAVE_DEFAULT, TUNE_DEFAULT
        self.freeze, self.feedback, self.drive, self.mix = FREEZE_DEFAULT, FEEDBACK_DEFAULT, SOFTCLIP_DEFAULT, MIX_DEFAULT
        self.env_on, self.attack, self.release, self.threshold = False, 0.01, 0.5, 0.05
        self.decay, self.sustain = 0.2, 0.7     # seconds, level 0..1
        for name, value in params.items():
            if not hasattr(self, name):
                raise TypeError(f"unknown parameter: {name}")
            setattr(self, name, value)
        self.win = np.hanning(NPERSEG + 1)[:-1]
        self.f = np.fft.rfftfreq(NPERSEG, 1 / sr)
        self.reset()

    def reset(self):
        self.buf = np.zeros(NPERSEG)
        self.fb = np.zeros(HOP)
        self.amp, self.freq, self.phase, self.target_amp, self.target_freq = (
            np.zeros(SLOTS) for _ in range(5))
        self.since_slice = None
        self.pending = np.zeros(0)          # input waiting for a full hop
        self.ready = np.zeros(HOP)          # output waiting to be sent (latency)
        self.env, self.stage, self.armed = 0.0, 'release', True
    def trigger(self):
        """Start the envelope: from a button, MIDI, etc."""
        self.stage = 'attack'
    def note_off(self):
        self.stage = 'release'

    def _envelope(self, x):
        level = np.abs(x).max()
        if self.armed and level > self.threshold:
            self.trigger()                      # guitar trigger
            self.armed = False
        elif level < 0.5 * self.threshold and not self.armed:
            self.armed = True
            self.note_off()

        env = np.zeros(HOP)
        for i in range(HOP):
            if self.stage == 'attack':
                self.env = min(1.0, self.env + 1 / max(1, self.attack * self.sr))
                if self.env >= 1.0:
                    self.stage = 'decay'
            elif self.stage == 'decay':             # falls to sustain, then holds
                self.env = max(self.sustain, self.env - 1 / max(1, self.decay * self.sr))
            else:
                self.env = max(0.0, self.env - 1 / max(1, self.release * self.sr))
            env[i] = self.env
        return env
    def process(self, x):
        self.pending = np.concatenate([self.pending, x])
        while len(self.pending) >= HOP:
            chunk, self.pending = self.pending[:HOP], self.pending[HOP:]
            self.ready = np.concatenate([self.ready, self._hop(chunk)])
        out, self.ready = self.ready[:len(x)], self.ready[len(x):]
        return out

    def _analyze(self):
        mag = np.abs(np.fft.rfft(self.buf * self.win)) / self.win.sum()
        peaks, _ = find_peaks(band_limit(mag, self.f, self.cf, self.bandwidth, self.notch))
        top = np.sort(peaks[np.argsort(mag[peaks])[-self.voices:]])
        new_f, new_a = self.f[top], 2 * mag[top]

        # greedy match: loudest peak chooses first
        silent = self.amp < 1e-4
        free = np.ones(SLOTS, dtype=bool)
        self.target_amp[:] = 0                  # unmatched voices fade out
        for i in np.argsort(new_a)[::-1]:
            best, best_dist = -1, NEAR
            for v in range(SLOTS):              # nearest sounding voice
                if free[v] and not silent[v]:
                    d = abs(np.log2(self.freq[v] / new_f[i]))
                    if d <= best_dist:
                        best, best_dist = v, d
            if best < 0:                        # quietest free voice (usually silent)
                best = np.argmin(np.where(free, self.amp, np.inf))
            free[best] = False
            self.target_amp[best] = new_a[i]
            self.target_freq[best] = new_f[i]
            if silent[best]:
                self.freq[best] = new_f[i]      # start on pitch, no sweep

    def _hop(self, x):
        self.buf = np.roll(self.buf, -HOP)
        self.buf[-HOP:] = soft_clip(x + self.feedback * self.fb, self.drive)

        n = max(1, round(self.slice_ms * self.multiplier / 1000 * self.sr / HOP))
        if not self.freeze and (self.since_slice is None or self.since_slice >= n):
            self._analyze()
            self.since_slice = 0
        if self.since_slice is not None:
            self.since_slice += 1
        # knobs run 0..1; cubing gives fine control at the low end
        g = np.exp(-HOP / self.sr / (2 * self.glide ** 3)) if self.glide > 0 else 0.0
        b = np.exp(-HOP / self.sr / (8 * self.blur ** 3)) if self.blur > 0 else 0.0
        if self.blur >= 1:
            b = 1.0

        old_amp = self.amp.copy()
        if not self.freeze:
            self.amp = b * self.amp + (1 - b) * self.target_amp
            self.freq = g * self.freq + (1 - g) * self.target_freq

        wet = np.zeros(HOP)
        ratio = 2 ** (self.octave + self.tune / 12)
        for v in range(SLOTS):
            if old_amp[v] < 1e-6 and self.amp[v] < 1e-6:
                continue
            dt = self.freq[v] * ratio / self.sr
            p = self.phase[v] + 2 * np.pi * dt * np.arange(HOP)
            wet += np.linspace(old_amp[v], self.amp[v], HOP) * osc(p, self.wave, dt)
            self.phase[v] = (self.phase[v] + 2 * np.pi * dt * HOP) % (2 * np.pi)
        env = self._envelope(x)                 # always runs, so switching on is seamless
        if self.env_on:
            wet *= env
        self.fb = wet
        return np.clip((1 - self.mix) * x + self.mix * wet, -1, 1)

def process_audio(y, sr, block_size=512, **params):
    if y.ndim > 1:
        y = y.mean(axis=1)
    engine = Brain(sr, **params)
    padded = np.concatenate([y, np.zeros(HOP)])   # flush the latency
    out = [engine.process(padded[i:i + block_size])
           for i in range(0, len(padded), block_size)]
    return np.concatenate(out)[HOP:]

def process_file(file, out_file=None, block_size=512, **params):
    y, sr = sf.read(file)
    processed_audio = process_audio(y, sr, block_size, **params)
    if out_file:
        sf.write(out_file, processed_audio, sr)
    return processed_audio