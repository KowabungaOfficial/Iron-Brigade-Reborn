# The game's Help & Options list (in its main menu on the ship and in its pause menu) gets "Split screen" before Back.
# Written in Python syntax and compiled to ActionScript 1 bytecode by build_pause.py. The item calls the mod through
# the game's own profile.SetFOV command (id 50), and profile.GetFOV(50) says whether split screen is on.
P = _global.DFScreens.Options.prototype
P.gp_SetupInitialValues = P.SetupInitialValues
P.gp_OnSelect = P.OnSelect
def SetupInitialValues():
    this.gp_SetupInitialValues()
    if _global.RunGameCommand("profile.GetFOV(50)") > 0.5:
        this.m_aOptions.splice(3, 0, "END SPLIT SCREEN")
    else:
        this.m_aOptions.splice(3, 0, "SPLIT SCREEN")
P.SetupInitialValues = SetupInitialValues
def OnSelect():
    if this.m_iSelectedIndex == 3:
        _global.Common.Sounds.PlaySound(_global.Common.Sounds.SOUND_SELECT)
        _global.RunGameCommand("profile.SetFOV(1,50)")
        return 0
    if this.m_iSelectedIndex == 4:
        this.m_iSelectedIndex = 3
    this.gp_OnSelect()
P.OnSelect = OnSelect
