#!/usr/bin/env python3
"""music_check.py <sound.wav>: whether what xemu played is test-music.sh's album: each track's tones, left and right apart, in
turn, at their level, for their length and without holes in them, but for one pause. Exits 0 when it is."""
import sys
import numpy as np

TRACKS = [("WAV", 440, 660), ("MP3", 550, 880), ("FLAC", 700, 1100), ("Ogg Vorbis, 22 kHz", 330, 495)]
# The files' tones are at 0.25; xemu's codec starts at 23/31 of full volume, as QEMU's does. The console's has no volume.
SECONDS, LEVEL = 4.0, 0.25 * 189 / 255
data = open(sys.argv[1], "rb").read()
# The sizes in the header are filled in only as xemu ends cleanly, so the samples are taken from what's there.
start = data.index(b"data") + 8
rate = int.from_bytes(data[24:28], "little")
sound = np.frombuffer(data[start:start + (len(data) - start) // 4 * 4], "<i2").reshape(-1, 2) / 32768.0
print("%.1f s at %d Hz" % (len(sound) / rate, rate))
WINDOW = rate // 50  # 20 ms
count = len(sound) // WINDOW
blocks = sound[:count * WINDOW].reshape(count, WINDOW, 2)
t = np.arange(WINDOW) / rate


def level(channel, hz):
    """The tone's amplitude in each window."""
    return 2 * np.abs(blocks[:, :, channel] @ np.exp(-2j * np.pi * hz * t)) / WINDOW


ok, last_end, pauses = True, -1, []
for name, left, right in TRACKS:
    here = (level(0, left) > LEVEL * 0.6) & (level(1, right) > LEVEL * 0.6)
    at = np.flatnonzero(here)
    if len(at) == 0:
        print("FAIL: %s: not heard" % name)
        ok = False
        continue
    first, end = at[0], at[-1]
    # The pause: windows of silence, taken out with the one at each side, which it cuts.
    silent = np.flatnonzero(np.abs(blocks[first:end + 1]).max(axis=(1, 2)) == 0) + first
    paused = len(silent) * WINDOW / rate
    keep = np.ones(count, bool)
    if len(silent):
        keep[silent[0] - 1:silent[-1] + 2] = False
        pauses.append((paused, bool(keep[silent[0] - 1:silent[-1] + 2].sum() == 0 and silent[-1] - silent[0] + 1 == len(silent))))
    span = np.arange(first + 2, end - 1)
    span = span[keep[span]]
    inside = blocks[span]
    loud = np.sqrt((inside ** 2).mean(axis=(1, 2))) * np.sqrt(2)
    holes = int((~here[span]).sum())
    # The most the sound moves between two samples: a tone's own step, or a click.
    step = np.abs(np.diff(inside, axis=1)).max()
    smooth = step < 1.5 * LEVEL * 2 * np.pi * max(left, right) / rate + 0.02
    seconds = (end - first + 1) * WINDOW / rate - paused
    good = holes == 0 and smooth and abs(seconds - SECONDS) < 0.15 and abs(loud.mean() - LEVEL) < 0.05 and first > last_end - 2
    print("%s: %s: %d Hz left, %d Hz right, %.2f s, level %.3f, %d holes, largest step %.3f" % (
        "PASS" if good else "FAIL", name, left, right, seconds, loud.mean(), holes, step))
    ok, last_end = ok and good, end
good = len(pauses) == 1 and pauses[0][1] and 1.0 < pauses[0][0] < 2.0
print("%s: one pause, of about 1.5 s: %s" % ("PASS" if good else "FAIL", ", ".join("%.2f s" % p for p, _ in pauses) or "none"))
sys.exit(0 if ok and good else 1)
