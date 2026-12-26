# The title screen's main menu gets "Split screen" below Start Game and loses the game's "Exit to title screen" (it is
# the title screen already), and while split screen is on the game's Help & Options list (in its menu on the ship and
# in its pause menu) gets "End split screen" before Back. Written in Python syntax and compiled to ActionScript 1
# bytecode by build_pause.py. The items call the mod through the game's own profile.SetFOV command (id 50), and
# profile.GetFOV(50) says whether split screen is on. The main menu also tells the mod when it opens and when something is
# chosen in it (54, 55), for the question about an update (update.cpp).
P = _global.DFScreens.Options.prototype
P.gp_SetupInitialValues = P.SetupInitialValues
P.gp_OnSelect = P.OnSelect
def SetupInitialValues():
    this.gp_SetupInitialValues()
    this.gp_split = False
    if _global.RunGameCommand("profile.GetFOV(50)") > 0.5:
        this.m_aOptions.splice(3, 0, "END SPLIT SCREEN")
        this.gp_split = True
P.SetupInitialValues = SetupInitialValues
def OnSelect():
    if this.gp_split:
        if this.m_iSelectedIndex == 3:
            _global.Common.Sounds.PlaySound(_global.Common.Sounds.SOUND_SELECT)
            _global.RunGameCommand("profile.SetFOV(1,50)")
            return 0
        if this.m_iSelectedIndex == 4:
            this.m_iSelectedIndex = 3
    this.gp_OnSelect()
P.OnSelect = OnSelect
M = _global.DFScreens.PauseMenu.prototype
M.gp_SetupOptions = M.SetupOptions
M.gp_OnSelect = M.OnSelect
def SetupOptions():
    this.gp_SetupOptions()
    if this.m_bIntro:
        _global.RunGameCommand("profile.GetFOV(54)")      # the main menu is open: the mod may ask about an update now
        # the game lists Exit to Title Screen on the title screen's own menu too (second to last, before Exit Game)
        n = this.m_aOptionActions.length - 2
        if this.m_aOptionActions[n] == _global.DFScreens.PauseMenu.kEXIT:
            this.m_aOptionNames.splice(n, 1)
            this.m_aOptionActions.splice(n, 1)
        if _global.RunGameCommand("profile.GetFOV(50)") < 0.5:
            this.m_aOptionNames.splice(1, 0, "SPLIT SCREEN")
            this.m_aOptionActions.splice(1, 0, 900)
            this.m_iLeaderboardsIndex = this.m_iLeaderboardsIndex + 1
            this.m_iOptionIndex = this.m_iOptionIndex + 1
M.SetupOptions = SetupOptions
def OnSelectMain():
    if this.m_bIntro:
        _global.RunGameCommand("profile.GetFOV(55)")
    if this.m_aOptionActions[this.m_iSelectedIndex] == 900:
        _global.Common.Sounds.PlaySound(_global.Common.Sounds.SOUND_SELECT)
        _global.RunGameCommand("profile.SetFOV(1,50)")
        return 0
    this.gp_OnSelect()
M.OnSelect = OnSelectMain
