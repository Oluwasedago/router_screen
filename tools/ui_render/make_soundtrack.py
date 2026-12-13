"""Original background music for the project video, synthesised with numpy.

Nothing is sampled or licensed: pads, bass, a plucked arpeggio and a soft kick,
with one chord per video scene and a soft tick on every cut. Then muxed into
the silent video from make_video.py.

  python tools/ui_render/make_soundtrack.py <silent.mp4> <out.mp4>

Needs numpy and imageio-ffmpeg. The scene times match make_video.py.
"""
import os
import subprocess
import sys
import tempfile
import wave

import imageio_ffmpeg
import numpy as np

SR = 48000
DUR = 36.0
# Scene starts in make_video.py (seconds) and one chord each.
SCENES = [0.0, 3.2, 8.2, 14.2, 18.0, 21.8, 25.2, 28.6, 32.0]
CHORDS = [
    [60, 64, 67, 71],      # intro      Cmaj7
    [57, 60, 64, 67],      # home       Am7
    [50, 57, 60, 65],      # moods      Dm7 (a little tension)
    [53, 57, 60, 64],      # diagnose   Fmaj7
    [55, 59, 62, 64],      # devices    G6
    [60, 64, 67, 71],      # guest      Cmaj7
    [57, 60, 64, 67],      # log        Am7
    [53, 57, 60, 64],      # saver      Fmaj7
    [60, 64, 67, 71, 74],  # outro      Cmaj9
]
MOOD_CUTS = [8.2 + 6.0 * i / 5 for i in range(1, 5)]  # mood switches inside scene 3
BEAT = 60 / 100  # 100 BPM


def hz(m):
    return 440.0 * 2 ** ((m - 69) / 12)


def lowpass(x, cutoff):
    a = np.exp(-2 * np.pi * cutoff / SR)
    y = np.empty_like(x)
    acc = 0.0
    for i, v in enumerate(x):  # one-pole; fine for 36 s of audio
        acc = (1 - a) * v + a * acc
        y[i] = acc
    return y


def main():
    silent, out = sys.argv[1], sys.argv[2]
    n = int(SR * DUR)
    t = np.arange(n) / SR
    L, R = np.zeros(n), np.zeros(n)
    ends = SCENES[1:] + [DUR]

    for start, end, chord in zip(SCENES, ends, CHORDS):
        a, b = int(start * SR), min(n, int((end + 0.35) * SR))  # overlap into the next scene
        seg = t[a:b] - start
        env = np.minimum(1, seg / 0.6) * np.minimum(1, (b / SR - start - seg) / 0.5)
        pad = np.zeros_like(seg)
        for m in chord:
            for det in (-0.0015, 0.0015):
                f = hz(m) * (1 + det)
                pad += np.sin(2 * np.pi * f * seg) + 0.3 * np.sin(4 * np.pi * f * seg)
        pad *= env * 0.045 * (1 + 0.15 * np.sin(2 * np.pi * 0.3 * seg))
        bass = np.sin(2 * np.pi * hz(chord[0] - 24) * seg) * env * 0.16
        L[a:b] += pad + bass
        R[a:b] += pad + bass

        # Plucked arpeggio in eighth notes, panned left/right.
        notes = chord + [chord[1] + 12, chord[2] + 12]
        k = 0
        s = start + 0.05
        while s < end - 0.1:
            i0 = int(s * SR)
            ln = min(int(0.9 * SR), n - i0)
            tt = np.arange(ln) / SR
            f = hz(notes[k % len(notes)] + 12)
            pl = (np.sin(2 * np.pi * f * tt) + 0.25 * np.sin(4 * np.pi * f * tt)) * np.exp(-tt * 6) * 0.07
            if start == 0.0:
                pl *= min(1, s / 3.0)  # arpeggio fades in over the intro
            pan = 0.35 if k % 2 else -0.35
            L[i0:i0 + ln] += pl * (1 - pan)
            R[i0:i0 + ln] += pl * (1 + pan)
            k += 1
            s += BEAT / 2

    # Soft kick on the beat between the intro and the outro.
    s = 3.2
    while s < 32.0:
        i0 = int(s * SR)
        ln = int(0.3 * SR)
        tt = np.arange(ln) / SR
        f = 45 + 75 * np.exp(-tt * 30)
        kick = np.sin(2 * np.pi * np.cumsum(f) / SR) * np.exp(-tt * 14) * 0.28
        L[i0:i0 + ln] += kick
        R[i0:i0 + ln] += kick
        s += BEAT

    # A soft tick on every cut (scene changes and mood switches).
    for c in SCENES[1:] + MOOD_CUTS:
        i0 = int(c * SR)
        ln = int(0.08 * SR)
        tt = np.arange(ln) / SR
        tick = np.sin(2 * np.pi * 1760 * tt) * np.exp(-tt * 70) * 0.10
        L[i0:i0 + ln] += tick
        R[i0:i0 + ln] += tick

    # Space: two short echoes, cross-fed; then gentle tone, fades, level.
    for d, g in ((0.23, 0.22), (0.37, 0.14)):
        o = int(d * SR)
        L[o:] += g * R[:-o]
        R[o:] += g * L[:-o]
    L, R = lowpass(L, 7000), lowpass(R, 7000)
    fade = np.minimum(1, t / 0.8) * np.minimum(1, (DUR - t) / 2.5)
    st = np.stack([L * fade, R * fade], axis=1)
    st *= 0.7 / np.max(np.abs(st))  # about -3 dB peak

    wav = os.path.join(tempfile.gettempdir(), "router_screen_soundtrack.wav")
    with wave.open(wav, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes((st * 32767).astype("<i2").tobytes())
    subprocess.run([imageio_ffmpeg.get_ffmpeg_exe(), "-y", "-loglevel", "error", "-i", silent, "-i", wav,
                    "-c:v", "copy", "-c:a", "aac", "-b:a", "192k", "-shortest", "-movflags", "+faststart", out],
                   check=True)
    os.remove(wav)
    print(out)


if __name__ == "__main__":
    main()
