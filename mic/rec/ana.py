import sys, numpy as np
from scipy.io import wavfile
for f in sys.argv[1:]:
    sr, x = wavfile.read(f); x = x.astype(float)/32768
    if x.ndim==1: x=x[:,None]
    x = x[int(sr*0.5):]  # skip start
    print(f, sr, "ch", x.shape[1])
    for c in range(x.shape[1]):
        s=x[:,c]; rms=20*np.log10(np.sqrt(np.mean(s**2))+1e-12); pk=20*np.log10(np.max(abs(s))+1e-12)
        S=np.abs(np.fft.rfft(s*np.hanning(len(s))))**2; fr=np.fft.rfftfreq(len(s),1/sr)
        bands=[(20,100),(100,300),(300,1000),(1000,3000),(3000,8000)]
        tot=S.sum()+1e-20
        bp=" ".join(f"{a}-{b}:{10*np.log10(S[(fr>=a)&(fr<b)].sum()/tot+1e-12):.0f}" for a,b in bands)
        print(f"  ch{c} rms {rms:.1f} dBFS peak {pk:.1f}  band-share dB {bp}")
    if x.shape[1]==2:
        print("  corr L/R %.3f  L-R diff %.4f"%(np.corrcoef(x[:,0],x[:,1])[0,1], np.mean(abs(x[:,0]-x[:,1]))))
