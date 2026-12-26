import numpy as np

def poly_blep(t, dt):
    """t: phase from 0 to 1 (array). dt: cycles per sample (freq / sr)."""
    out = np.zeros_like(t)

    a = t < dt                  # just after the jump
    x = t[a] / dt
    out[a] = x + x - x * x - 1.0

    b = t > 1.0 - dt            # just before the jump
    x = (t[b] - 1.0) / dt
    out[b] = x * x + x + x + 1.0
    return out

def naive_saw(t, width=1.0):
    """width = fraction of the cycle spent rising. 1 = saw, 0.5 = triangle."""
    if width >= 1:
        return 2 * t - 1
    if width <= 0:
        return 1 - 2 * t
    return np.where(t < width,
                    2 * t / width - 1,
                    1 - 2 * (t - width) / (1 - width))

def naive_square(t, duty=0.5):
    """duty = fraction of the cycle spent high."""
    return np.where(t < duty, 1.0, -1.0)

def osc(p, wave, dt, width=1.0, duty=0.25):
    t = (p / (2 * np.pi)) % 1.0          # radians -> 0..1

    if wave == 'sine':
        return np.sin(p)
    if wave == 'triangle':
        return naive_saw(t, 0.5)
    if wave == 'saw':
        y = naive_saw(t, width)
        if width >= 1:
            y -= poly_blep(t, dt)        # downward jump
        elif width <= 0:
            y += poly_blep(t, dt)        # upward jump
        return y
    if wave in ('square', 'pulse'):
        d = 0.5 if wave == 'square' else duty
        y = naive_square(t, d)
        y += poly_blep(t, dt)                  # rising edge
        y -= poly_blep((t - d) % 1.0, dt)      # falling edge
        return y
    raise ValueError(f"unknown waveform: {wave}")