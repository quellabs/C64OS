"""Writes an original short tune as a Standard MIDI File (type 1).

Am - F - C - G, twice, at 132 BPM: a square-wave lead, a synth bass and drums
(General MIDI). It is disk/TUNE.MID, for PLAYFILE:

    python tools/make-tune.py disk/TUNE.MID
"""
import struct
import sys

PPQ = 480                      # ticks per quarter note
E = PPQ // 2                   # an eighth note

# Note numbers: middle C is 60.
A2, C3, F2, G2 = 45, 48, 41, 43
NOTES = {'A4': 69, 'B4': 71, 'C5': 72, 'D5': 74, 'E5': 76, 'F5': 77, 'G5': 79, 'A5': 81,
         'G4': 67, 'E4': 64, 'F4': 65}

# The lead, one bar per line, in eighths: (note or None for a rest, eighths).
LEAD = [
    [('A4', 1), ('C5', 1), ('E5', 2), ('D5', 1), ('C5', 1), ('E5', 2)],
    [('F5', 2), ('E5', 1), ('C5', 1), ('A4', 3), (None, 1)],
    [('G4', 1), ('C5', 1), ('E5', 1), ('G5', 1), ('F5', 2), ('E5', 2)],
    [('D5', 3), ('B4', 1), ('G4', 3), (None, 1)],
    [('A4', 1), ('C5', 1), ('E5', 2), ('A5', 2), ('G5', 1), ('E5', 1)],
    [('F5', 1), ('E5', 1), ('D5', 1), ('C5', 1), ('A4', 2), ('C5', 2)],
    [('E5', 2), ('G5', 2), ('E5', 1), ('D5', 1), ('C5', 2)],
    [('B4', 2), ('D5', 2), ('G4', 2), (None, 2)],
]
ROOTS = [A2, F2, C3, G2] * 2   # one bass root per bar


def var_len(n):
    """A MIDI variable-length number."""
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.insert(0, 0x80 | (n & 0x7F))
        n >>= 7
    return bytes(out)


def track(events):
    """A track chunk from (tick, bytes) events, with its end marker."""
    data, now = b'', 0
    for tick, msg in sorted(events, key=lambda e: (e[0], e[1][0] & 0xF0 != 0x80)):
        data += var_len(tick - now) + msg
        now = tick
    data += b'\x00\xFF\x2F\x00'
    return b'MTrk' + struct.pack('>I', len(data)) + data


def note(events, channel, tick, length, key, velocity):
    events.append((tick, bytes([0x90 | channel, key, velocity])))
    events.append((tick + length - 10, bytes([0x80 | channel, key, 0])))


def lead_track():
    ev = [(0, bytes([0xC0, 81]))]                  # Lead 1 (square)
    tick = 0
    for bar in LEAD:
        for name, eighths in bar:
            if name:
                note(ev, 0, tick, eighths * E, NOTES[name], 100)
            tick += eighths * E
    return track(ev)


def bass_track():
    ev = [(0, bytes([0xC1, 39]))]                  # Synth Bass 1
    for bar, root in enumerate(ROOTS):
        for i, step in enumerate((0, 0, 12, 0, 7, 0, 12, 7)):
            note(ev, 1, bar * 8 * E + i * E, E, root + step, 90)
    return track(ev)


def drum_track():
    ev = []
    for bar in range(len(ROOTS)):
        start = bar * 8 * E
        for i in range(8):
            note(ev, 9, start + i * E, E, 42, 60)              # closed hi-hat
        for beat in (0, 4):
            note(ev, 9, start + beat * E, E, 36, 110)          # bass drum
        for beat in (2, 6):
            note(ev, 9, start + beat * E, E, 38, 100)          # snare
    note(ev, 9, len(ROOTS) * 8 * E, 4 * E, 49, 100)            # crash at the end
    return track(ev)


def tempo_track():
    us = 60_000_000 // 132
    ev = [(0, b'\xFF\x51\x03' + us.to_bytes(3, 'big')),
          (0, b'\xFF\x58\x04\x04\x02\x18\x08')]                # 4/4
    return track(ev)


def main():
    tracks = [tempo_track(), lead_track(), bass_track(), drum_track()]
    header = b'MThd' + struct.pack('>IHHH', 6, 1, len(tracks), PPQ)
    with open(sys.argv[1], 'wb') as f:
        f.write(header + b''.join(tracks))


if __name__ == '__main__':
    main()
