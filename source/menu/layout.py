# Row positions, in the units of the options movie (= pixels of its 464 x 720 page backgrounds).
# The pages share one background: the game's Display page art (bitmap 80), with its "ADVANCED" heading band painted over
# by a copy of one of its own row bands (rows 230-275 of the bitmap drawn at 312-357). That gives a heading and ten
# evenly spaced row bands. The separator lines above each row and under the last (measured in game), and the row
# centres halfway between them:
LINES = [152.4, 192.9, 232.4, 273.8, 314.3, 355.6, 392.6, 433.9, 474.4, 515.7, 557.1]
SLOTS = [round((LINES[k] + LINES[k+1]) / 2, 1) for k in range(10)]
STRIP_SRC, STRIP_Y0, STRIP_Y1 = 230, 312, 357     # bitmap rows copied, and where they go
# The art splits every row into a label and a value column with a thin line at x 234. Rows that hold a full-width
# button get that line painted over with the same art from 30 units further left.
DIV_X, DIV_W, DIV_SHIFT = 234, 24, 30
# Where each kind of control has to be placed for its label to sit in the middle of a band (measured in game): toggles
# and choices draw their label 0.8 units above their origin, sliders 2 units above, buttons 15 units below.
OFF = {69: 0.8, 79: 2.0, 85: 0.8, 28: -15}
# Graphics: frame rate, frame rate counter, supersampling, draw distance, object detail, shadow distance, grass,
# grass distance, texture filter, More Options. More Options: bloom, depth of field, vignette, color grading, fog,
# button icons, more pads, three presets.
ROWS6 = [CHO, TOG, CHO, SLI, SLI, SLI, SLI, CHO, CHO, BTN]
ROWS7 = [SLI, TOG, TOG, TOG, TOG, CHO, TOG, BTN, BTN, BTN]
