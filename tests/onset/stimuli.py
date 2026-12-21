"""Fixed stimuli. Same R01 singer and timing. No recorded voice or external assets."""
from pathlib import Path
import sys

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "tests" / "articulation"))
import bench as b

BASE = "66fd049a0f8533adb0c0c0f6cf77fd75860e99fa"
FROZEN = "75218d40da41701c4124c2ed68b0e90db1aefce9e6f2e4579a391c59a4b9b4d8"


def pairs():
    for r in b.RATES:
        for i, c in enumerate(b.LENGTH):
            for kind in ("same", "cross"):
                prev = c if kind == "same" else ("t", "k", "sh", "s")[i]
                for gi, gap in enumerate((2, 6, 10, 20)):
                    voice = (i + gi) % 2
                    x, times = b.stimulus(c, "initial", voice, r)
                    y, pt = b.stimulus(prev, "initial", 1-voice, r)
                    start = b.ms(times[0], r)
                    end = b.ms(times[0] - gap, r)
                    p = y[b.ms(pt[0],r):b.ms(pt[1],r)]
                    # The seed and waveform of the second consonant are shared
                    # across the matching same/cross pair. Remove resampler
                    # pre-ringing before the splice from both versions.
                    x[:start] = 0
                    x[end-len(p):end] = p
                    prefix = x.copy()
                    prefix[start:b.ms(times[1],r)] = 0
                    for midi in ("fixed", "layer"):
                        key = f"{c}-{kind}-{voice}-{r}-{midi}-{gap}-{prev}"
                        yield key, x, b.score(times,r,midi), times, r, prefix


def suite(group):
    if group == "pairs":
        yield from pairs()
        return
    for key, x, ev, times, r in b.rows(group!="main",group=="joined"):
        yield key, x, ev, times, r, None


def negatives():
    for r in b.RATES:
        for voice in range(2):
            for name in ("quiet", "vowel", "breath", "connected"):
                if name == "connected":
                    # Synthesise at the native 48k singer rate and resample.
                    t = np.arange(48*560)/48.
                    a = b.singer(t, (155,226)[voice], "o", voice)
                    z = b.singer(t, (155,226)[voice], "a", voice)
                    f = b.fade(t,208,277)
                    x = (a*(1-f)+z*f)*b.fade(t,22,38)*(1-b.fade(t,470,505))
                    if r != 48000:
                        x = b.resample_poly(x, r//300, 160)
                    x, times = x.astype("<f4"), (240,310,310)
                else:
                    x,times = b.stimulus(name,"initial",voice,r)
                for midi in ("fixed","layer"):
                    yield f"{name}-{voice}-{r}-{midi}", x, b.score(times,r,midi), r, 'silk'
