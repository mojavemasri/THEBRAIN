from scipy.signal import ShortTimeFFT,stft,spectrogram,istft, find_peaks

NPERSEG = 2048
NOVERLAP = 1536

HOP = NPERSEG - NOVERLAP #512

def convert_raw_data(d,sr):
    f, t, Z= stft(d,fs=sr,nperseg=NPERSEG,noverlap=NOVERLAP)
    return f, t, Z