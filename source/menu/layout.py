# Row positions, in the units of the options movie (= pixels of its 464 x 720 page backgrounds).
# The pages share one background: the game's Display page art (bitmap 80), with its "ADVANCED" heading band painted over
# by a copy of one of its own row bands (rows 230-275 of the bitmap drawn at 312-357). That gives a heading and ten
# evenly spaced row bands. The separator lines above each row and under the last (measured in game), and the row
# centres halfway between them. Rows under the art's ten (an eleventh and twelfth on the Display, Graphics and More
# Options pages, and a thirteenth on More Options) are made from copies of the tenth moved down by its height.
LINES = [152.4, 192.9, 232.4, 273.8, 314.3, 355.6, 392.6, 433.9, 474.4, 515.7, 557.1]
LINES += [round(LINES[10] + k * (LINES[10] - LINES[9]), 1) for k in (1, 2, 3)]
SLOTS = [round((LINES[k] + LINES[k+1]) / 2, 1) for k in range(13)]
STRIP_SRC, STRIP_Y0, STRIP_Y1 = 230, 312, 357     # bitmap rows copied, and where they go
# The art splits every row into a label and a value column with a thin line at x 234. Rows that hold a full-width
# button get that line painted over with the same art from 30 units further left.
DIV_X, DIV_W, DIV_SHIFT = 234, 24, 30
# Where each kind of control has to be placed for its label to sit in the middle of a band (measured in game): toggles
# and choices draw their label 0.8 units above their origin, sliders 2 units above, buttons 15 units below.
OFF = {69: 0.8, 79: 2.0, 85: 0.8, 28: -15}
# Graphics: frame rate, frame rate counter, supersampling, texture filter, shadow quality, shadow distance, draw
# distance, object detail, grass, grass distance, grass brightness, Vulkan (DXVK), More Options. More Options: fog,
# smoke and dust, bloom, depth of field, vignette, color grading, button icons, more pads, HUD at the screen's edges,
# check for updates, three presets. Settings & Controls has an eleventh row of its own for the Gyro Aiming button.
# A twelfth row (the Display page) reaches where the Back button and the controller hint bar sit, so there they are
# drawn this much lower.
ROWS6 = [CHO, TOG, CHO, CHO, CHO, SLI, SLI, SLI, SLI, CHO, SLI, TOG, BTN]
LOWER = 24
ROWS7 = [TOG, TOG, SLI, TOG, TOG, TOG, CHO, TOG, TOG, TOG, BTN, BTN, BTN]
ROWS8 = [CHO, CHO, CHO, CHO]    # Gyro Aiming: when, sensitivity, space, calibration
DEEPER = round(LOWER + LINES[10] - LINES[9], 1)    # and on the mod's own pages, with their thirteenth row, one row lower again
