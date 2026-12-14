# The trench's reticle follows the FOV while playing. The game's HUD places its reticle once, on its first update, from the
# spot the game gives it when the HUD starts. This asks the mod for the spot on every update instead (profile.GetFOV(51):
# a fraction of the screen's height, 0 while there is none) and moves the reticle there. The game turns that fraction into
# the HUD's units the same way: 720 for the screen's height. Written in Python syntax and compiled to ActionScript 1
# bytecode by build_pause.py.
P = _global.DFScreens.HUD.prototype
P.gp_Update = P.Update
def Update():
    this.gp_Update()
    y = _root.RunGameCommand("profile.GetFOV(51)")
    if y > 0:
        h = _root.HUD
        h.reticle._y = y * 720 - h._y
P.Update = Update
