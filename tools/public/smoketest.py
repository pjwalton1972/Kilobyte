# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# A release build's smoke test: start Kilobyte with no window on screen (SDL's
# offscreen video), let the emulated computer boot, take a screenshot through
# the KILOBYTE_TEST harness and check it shows something.
# Usage: python3 smoketest.py path/to/Kilobyte[.exe] screenshot.bmp [--window]
# --window: a real window instead (on a Mac, where the offscreen driver wants
# an OpenGL that isn't there; GitHub's Macs have a desktop to open it on).
import os, struct, subprocess, sys

exe, shot = sys.argv[1], os.path.abspath(sys.argv[2])
window = "--window" in sys.argv[3:]
# (the software renderer: the offscreen driver has no OpenGL on some systems)
env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", KILOBYTE_TEST="250;;" + shot + ";")
if not window:
    env.update(SDL_VIDEO_DRIVER="offscreen", SDL_RENDER_DRIVER="software")
if os.path.exists(shot):
    os.remove(shot)
try:
    r = subprocess.run([exe], env=env, timeout=240, capture_output=True, text=True)
    print(r.stdout[-2000:], r.stderr[-2000:])
except subprocess.TimeoutExpired:
    sys.exit("Kilobyte didn't finish the test in 4 minutes")
if not os.path.exists(shot):
    sys.exit("no screenshot: Kilobyte exited with %d" % r.returncode)

# A 24- or 32-bit BMP: count the colours in it.
b = open(shot, "rb").read()
off, = struct.unpack_from("<I", b, 10)
w, h, _, bpp = struct.unpack_from("<iiHH", b, 18)
step = bpp // 8
colours = {b[i:i + 3] for i in range(off, len(b) - 2, step * 7)}
print("screenshot %dx%d, %d colours sampled" % (w, abs(h), len(colours)))
if len(colours) < 3:
    sys.exit("the screenshot is blank")
