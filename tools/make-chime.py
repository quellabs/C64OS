"""Writes an original bell chime as a WAV file: 16-bit PCM, mono, 22050 Hz.

Four bell strikes rising C5 - E5 - G5 - C6, each a few inharmonic partials
(as a bell has) with an exponential decay. It is disk/CHIME.WAV, for
PLAYFILE:

    python tools/make-chime.py disk/CHIME.WAV
"""
import math
import struct
import sys
import wave

RATE = 22050
LENGTH = 2.2                                    # seconds
STRIKES = [(0.00, 523.25), (0.18, 659.25), (0.36, 783.99), (0.54, 1046.50)]

# Bell partials: frequency ratio, loudness, how fast it dies away (per second).
PARTIALS = [(1.0, 1.00, 3.0), (2.0, 0.45, 4.5), (2.76, 0.30, 6.0), (5.40, 0.15, 9.0)]


def bell(t, freq):
    """One bell's sound t seconds after it is struck."""
    attack = min(1.0, t / 0.004)                # 4 ms, so it does not click
    return attack * sum(a * math.exp(-d * t) * math.sin(2 * math.pi * freq * r * t)
                        for r, a, d in PARTIALS)


def main():
    frames = int(RATE * LENGTH)
    samples = []
    for n in range(frames):
        t = n / RATE
        samples.append(sum(bell(t - at, f) for at, f in STRIKES if t >= at))

    # Scale to 80 % of full scale, and fade out the last 50 ms.
    peak = max(abs(s) for s in samples)
    fade = int(RATE * 0.05)
    out = bytearray()
    for n, s in enumerate(samples):
        gain = min(1.0, (frames - n) / fade)
        out += struct.pack('<h', int(s / peak * 0.8 * 32767 * gain))

    with wave.open(sys.argv[1], 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(bytes(out))


if __name__ == '__main__':
    main()
