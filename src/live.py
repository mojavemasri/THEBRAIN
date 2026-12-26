"""Live control panel.  python live.py            (guitar / mic input)
                       python live.py file.wav   (loops a file as the input)"""
import sys
import tkinter as tk
from tkinter import ttk
import numpy as np
import sounddevice as sd
import soundfile as sf
from analysis import HOP
from engine import Brain

audio, pos, stream, brain, dropouts = None, 0, None, None, 0
if len(sys.argv) > 1:
    audio, sr = sf.read(sys.argv[1], dtype='float32', always_2d=True)
    audio = audio.mean(axis=1)
else:
    sr = int(sd.query_devices(kind='input')['default_samplerate'])
brain = Brain(sr)

def run(x, outdata, status):
    global dropouts
    if status:
        dropouts += 1
    outdata[:] = (brain.process(x) * volume)[:, None]

def live_callback(indata, outdata, frames, time, status):
    run(indata[:, 0], outdata, status)

def file_callback(outdata, frames, time, status):
    global pos
    x = audio[np.arange(pos, pos + frames) % len(audio)]
    pos = (pos + frames) % len(audio)
    run(x, outdata, status)

def toggle():
    global stream
    if stream:
        stream.close()
        stream = None
        button.config(text="Start")
        return
    try:
        brain.reset()
        outs = min(2, sd.query_devices(kind='output')['max_output_channels'])
        common = dict(samplerate=sr, blocksize=HOP, dtype='float32')
        if audio is None:
            stream = sd.Stream(channels=(1, outs), callback=live_callback, **common)
        else:
            stream = sd.OutputStream(channels=outs, callback=file_callback, **common)
        stream.start()
        button.config(text="Stop")
        message.set("Running")
    except Exception as err:
        stream = None
        message.set(f"Could not start audio: {err}")

root = tk.Tk()
root.title("THEBRAIN")
panel = ttk.Frame(root, padding=12)
panel.grid()
volume = 0.8

def slider(col, row, label, name, low, high, start, whole=False, log=False):
    ttk.Label(col, text=label).grid(row=row, column=0, sticky='w')
    shown = ttk.Label(col, width=8, anchor='e')
    shown.grid(row=row, column=2)

    def update(raw):
        global volume
        v = float(raw)
        if log:
            v = low * (high / low) ** v
        v = int(round(v)) if whole else round(v, 3)
        if name == 'volume':
            volume = v
        else:
            setattr(brain, name, v)
        shown.config(text=str(v))

    first = np.log(start / low) / np.log(high / low) if log else start
    bar = ttk.Scale(col, from_=0 if log else low, to=1 if log else high,
                    length=200, command=update)
    bar.set(first)
    bar.grid(row=row, column=1, padx=8, pady=3)
    update(first)

def group(title, column):
    box = ttk.LabelFrame(panel, text=title, padding=8)
    box.grid(row=0, column=column, sticky='n', padx=6)
    return box

a = group("Spectrum", 0)
slider(a, 0, "Slice (ms)", 'slice_ms', 10, 1000, 100, whole=True, log=True)
slider(a, 1, "Multiplier", 'multiplier', 1, 8, 1, whole=True)
slider(a, 2, "Center (Hz)", 'cf', 20, 11500, 1000, whole=True, log=True)
slider(a, 3, "Bandwidth (oct)", 'bandwidth', 0.2, 20, 20)
slider(a, 4, "Voices", 'voices', 1, 100, 16, whole=True)
slider(a, 5, "Blur", 'blur', 0, 1, 0.5)
slider(a, 6, "Feedback", 'feedback', 0, 1, 0)

b = group("Oscillators", 1)
slider(b, 0, "Octave", 'octave', -2, 2, 0, whole=True)
slider(b, 1, "Tune (semitones)", 'tune', -7, 7, 0)
slider(b, 2, "Glide", 'glide', 0, 1, 0.2)
slider(b, 3, "Drive", 'drive', 0.1, 4, 1)
slider(b, 4, "Dry / wet", 'mix', 0, 1, 0.7)
slider(b, 5, "Volume", 'volume', 0, 1, 0.8)

ttk.Label(b, text="Waveform").grid(row=6, column=0, sticky='w')
wave = ttk.Combobox(b, state='readonly',
                    values=['sine', 'triangle', 'saw', 'square', 'pulse'])
wave.set(brain.wave)
wave.grid(row=6, column=1, pady=3)
wave.bind('<<ComboboxSelected>>', lambda e: setattr(brain, 'wave', wave.get()))

for row, (label, name) in enumerate([("Freeze", 'freeze'), ("Notch", 'notch')], 7):
    var = tk.BooleanVar()
    ttk.Checkbutton(b, text=label, variable=var,
                    command=lambda n=name, v=var: setattr(brain, n, v.get())
                    ).grid(row=row, column=1, sticky='w')
c = group("Envelope", 2)
env_var = tk.BooleanVar()
ttk.Checkbutton(c, text="Envelope on", variable=env_var,
                command=lambda: setattr(brain, 'env_on', env_var.get())
                ).grid(row=0, column=1, sticky='w')
slider(c, 1, "Attack (s)", 'attack', 0.001, 2, 0.01, log=True)
slider(c, 2, "Release (s)", 'release', 0.02, 5, 0.5, log=True)
slider(c, 3, "Threshold", 'threshold', 0.002, 0.5, 0.05, log=True)
slider(c, 5, "Decay (s)", 'decay', 0.01, 5, 0.2, log=True)
slider(c, 6, "Sustain", 'sustain', 0, 1, 0.7)
ttk.Button(c, text="Release", command=brain.note_off).grid(row=7, column=1, sticky='w')
ttk.Button(c, text="Trigger", command=brain.trigger).grid(row=4, column=1, pady=3, sticky='w')
message = tk.StringVar(value="Use headphones, then press Start")
button = ttk.Button(panel, text="Start", command=toggle)
button.grid(row=1, column=0, pady=(12, 0), sticky='w')
ttk.Label(panel, textvariable=message).grid(row=1, column=1, pady=(12, 0), sticky='w')

def watch():
    if stream and dropouts:
        message.set(f"Running, {dropouts} audio dropouts")
    root.after(500, watch)

def close():
    if stream:
        stream.close()
    root.destroy()

root.protocol("WM_DELETE_WINDOW", close)
watch()
root.mainloop()
