#!/usr/bin/env python3
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
"""Draw the charging screen: a battery filled with the wave of the logo

usage: generate.py <Barlow-Medium.ttf>

Writes battery_scale.png, battery_fail.png, battery_overheat.png,
percent_font.png and animation.txt next to this script. battery_scale.png holds
all the frames, with their lines interleaved, as libminui wants them.
"""

import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont, PngImagePlugin

HERE = os.path.dirname(os.path.abspath(__file__))

# The frames are shown in the centre of the 480x854 screen. The percentage goes
# into the empty part below the battery.
WIDTH, HEIGHT = 144, 404
SCREEN_HEIGHT = 854
PERCENT_Y = (SCREEN_HEIGHT - HEIGHT) // 2 + 296

BODY = (4, 20, 140, 268)        # left, top, right, bottom
CAP = (48, 4, 96, 24)
RADIUS, STROKE, GAP = 28, 4, 6
WAVE_HEIGHT = 5.0

STEP, PHASES, FRAME_MS, CYCLES = 5, 14, 70, 12

TEAL, DEEP = np.array([79, 214, 200.]), np.array([24, 104, 112.])
AMBER, RUST = np.array([240, 180, 90.]), np.array([128, 74, 30.])
WHITE, RED = np.array([245, 243, 239.]), np.array([240, 113, 103.])

Y, X = np.mgrid[0:HEIGHT, 0:WIDTH] + 0.5


def rounded(box, radius):
    """Signed distance to a rectangle with round corners"""
    x0, y0, x1, y1 = box
    dx = np.abs(X - (x0 + x1) / 2) - (x1 - x0) / 2 + radius
    dy = np.abs(Y - (y0 + y1) / 2) - (y1 - y0) / 2 + radius
    outside = np.hypot(np.maximum(dx, 0), np.maximum(dy, 0))
    return outside + np.minimum(np.maximum(dx, dy), 0) - radius


def cover(distance):
    return np.clip(0.5 - distance, 0, 1)


def paint(image, colour, alpha):
    image[:] = image * (1 - alpha[..., None]) + colour * alpha[..., None]


def battery(outline=WHITE):
    image = np.zeros((HEIGHT, WIDTH, 3))
    body = rounded(BODY, RADIUS)
    cap = np.maximum(rounded(CAP, 8), Y - BODY[1])
    paint(image, outline, cover(np.minimum(np.abs(body + STROKE / 2) -
                                           STROKE / 2, cap)))
    return image


def filled(level, phase):
    image = battery()
    inset = STROKE + GAP
    x0, y0, x1, y1 = BODY
    cavity = rounded((x0 + inset, y0 + inset, x1 - inset, y1 - inset),
                     RADIUS - inset)
    top, bottom = y0 + inset, y1 - inset
    light, dark = (AMBER, RUST) if level < 15 else (TEAL, DEEP)
    # keep the crests within the battery, and something to see when empty
    span = bottom - top - 2 * WAVE_HEIGHT
    surface = bottom - WAVE_HEIGHT - 4 - (span - 4) * level / 100
    # the waves come in from the right, as in the boot animation
    turn = 2 * np.pi * (X / (x1 - x0 - 2 * inset) + phase)

    behind = surface + WAVE_HEIGHT * np.sin(-turn + 2.1) - 2
    paint(image, dark, cover(np.maximum(cavity, behind - Y)))

    front = surface + WAVE_HEIGHT * np.sin(turn)
    depth = np.clip((Y - surface) / (bottom - top), 0, 1)[..., None]
    paint(image, light * (1 - 0.45 * depth) + dark * 0.45 * depth,
          cover(np.maximum(cavity, front - Y)))
    return image


def failed():
    image = battery()
    cx, cy = (BODY[0] + BODY[2]) / 2, (BODY[1] + BODY[3]) / 2
    paint(image, AMBER, cover(rounded((cx - 6, cy - 52, cx + 6, cy + 18), 6)))
    paint(image, AMBER, cover(np.hypot(X - cx, Y - cy - 42) - 8))
    return image


def overheated():
    image = battery()
    cx, cy = (BODY[0] + BODY[2]) / 2, (BODY[1] + BODY[3]) / 2
    tube = (cx - 14, cy - 66, cx + 14, cy + 40)
    glass = np.minimum(rounded(tube, 14), np.hypot(X - cx, Y - cy - 40) - 25)
    paint(image, RED, cover(np.abs(glass + 2) - 2))
    paint(image, RED, cover(np.hypot(X - cx, Y - cy - 40) - 15))
    paint(image, RED, cover(rounded((cx - 5, cy - 40, cx + 5, cy + 40), 5)))
    return image


def to_image(pixels):
    return Image.fromarray(np.uint8(np.rint(pixels)))


def percent_font(path):
    """96 characters from the space on, in a normal and a (same) bold row"""
    digits = ImageFont.truetype(path, 62)
    sign = ImageFont.truetype(path, 38)
    cell = round(max(digits.getlength(c) for c in '0123456789')) + 1
    ascent, descent = digits.getmetrics()
    height = ascent + descent
    font = Image.new('L', (96 * cell, 2 * height))
    draw = ImageDraw.Draw(font)
    for row in range(2):
        for c in '0123456789%':
            face = sign if c == '%' else digits
            x = (ord(c) - 32) * cell
            x += 2 if c == '%' else (cell - digits.getlength(c)) / 2
            draw.text((x, row * height + ascent), c, font=face, fill=255,
                      anchor='ls')
    return font


def main():
    levels = list(range(0, 101, STEP))
    frames = [to_image(filled(level + (STEP - 1) / 2 if level < 100 else 100,
                              phase / PHASES))
              for level in levels for phase in range(PHASES)]
    stack = np.stack([np.array(f) for f in frames], 1)
    stack = stack.reshape(HEIGHT * len(frames), WIDTH, 3)
    info = PngImagePlugin.PngInfo()
    info.add_text('Frames', str(len(frames)))
    Image.fromarray(stack).save(os.path.join(HERE, 'battery_scale.png'),
                                pnginfo=info, optimize=True)

    to_image(failed()).save(os.path.join(HERE, 'battery_fail.png'),
                            optimize=True)
    to_image(overheated()).save(os.path.join(HERE, 'battery_overheat.png'),
                                optimize=True)
    percent_font(sys.argv[1]).save(os.path.join(HERE, 'percent_font.png'),
                                   optimize=True)

    with open(os.path.join(HERE, 'animation.txt'), 'w') as f:
        f.write(f'''# Written by generate.py

# animation: num_cycles, first_frame_repeats, animation_file
animation: {CYCLES} 1 charger/battery_scale

# percent_display: pos_x, pos_y, color_r, color_g, color_b, color_a, font_file
percent_display: c {PERCENT_Y} 245 243 239 255 charger/percent_font

fail: charger/battery_fail
overheat: charger/battery_overheat

# frame: disp_time min_level max_level
''')
        for level in levels:
            last = 100 if level == 100 else level + STEP - 1
            f.write(f'frame: {FRAME_MS} {level} {last}\n' * PHASES)


main()
