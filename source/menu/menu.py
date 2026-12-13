# Extra option pages, written in Python syntax and compiled to ActionScript 1 bytecode by build_menu.py.
# Values travel through the game's own profile.GetFOV / profile.SetFOV commands, which the mod extends with an id.
P = _global.Options.OptionsControl.prototype
P.gp_initControls = P.initControls
P.gp_setupMenuControls = P.setupMenuControls
P.gp_gotoPage = P.gotoPage
P.gp_exitToMenu = P.exitToMenu
P.gp_resetToDefaults = P.resetToDefaults

def gpGet(id):
    return _global.RunGameCommand("profile.GetFOV(" + id + ")")
def gpSet(id, v):
    _global.RunGameCommand("profile.SetFOV(" + v + "," + id + ")")
P.gpGet = gpGet
P.gpSet = gpSet

def gpToggle(c, id, label):
    c.update = None
    c.init(label)
    c.setValue(this.gpGet(id) > 0.5)
    c.updateControls()
    c.gpOwner = this
    c.gpId = id
    def up(val):
        if val: this.gpOwner.gpSet(this.gpId, 1)
        else: this.gpOwner.gpSet(this.gpId, 0)
    c.update = up
    c.on_check.oCallbackObject = c
    c.on_check.sCallbackObjectFunctionName = "checkOn"
    c.off_check.oCallbackObject = c
    c.off_check.sCallbackObjectFunctionName = "checkOff"
P.gpToggle = gpToggle

def gpChoice(c, id, label, list):
    c.update = None
    c.setLabel(label)
    c.init(list, this.gpGet(id))
    c.gpOwner = this
    c.gpId = id
    def up(val):
        this.gpOwner.gpSet(this.gpId, val)
        if this.gpId == 1:
            if this.gpOwner.gpGet(30) > 0.5: this.setLabel("RESTART GAME")
            else: this.setLabel("FRAME RATE")
    c.update = up
P.gpChoice = gpChoice

def gpSlider(c, id, label, lo, hi):
    c.update = None
    c.gpName = label
    c.init(lo, hi, label)
    c.gpOwner = this
    c.gpId = id
    c.forceSetValue(this.gpGet(id))
    def up(val):
        this.gpOwner.gpSet(this.gpId, val)
        this.setLabel(this.gpName + "  " + Math.round(val))
    c.setLabel(label + "  " + Math.round(c.value))
    c.update = up
P.gpSlider = gpSlider

def gpSliderPlain(c, id, label, lo, hi):
    c.update = None
    c.init(lo, hi, label)
    c.gpOwner = this
    c.gpId = id
    c.forceSetValue(this.gpGet(id))
    def up(val):
        this.gpOwner.gpSet(this.gpId, val)
    c.update = up
P.gpSliderPlain = gpSliderPlain

def gpButton(c, label, fn):
    c.label.text = label
    c.oCallbackObject = this
    c.sCallbackObjectFunctionName = fn
P.gpButton = gpButton

def gpFill():
    this.gpSliderPlain(this.page1.gp_padsens, 19, "CONTROLLER SENSITIVITY", 3, 12)
    a = this.page6
    a.h0.text = "FRAME RATE AND DISPLAY"
    a.h1.text = "IMAGE"
    this.gpChoice(a.r0, 1, "FRAME RATE", ["30 FPS", "60 FPS", "90 FPS", "120 FPS", "144 FPS", "165 FPS", "240 FPS"])
    this.gpToggle(a.r1, 2, "SHOW FRAME RATE")
    this.gpToggle(a.r2, 18, "BORDERLESS WINDOW")
    this.gpChoice(a.r3, 17, "SUPERSAMPLING", ["OFF", "2X", "4X"])
    this.gpChoice(a.r4, 9, "TEXTURE FILTER", ["STANDARD", "2X", "4X", "8X", "16X"])
    this.gpSlider(a.r5, 10, "BLOOM", 0, 200)
    this.gpToggle(a.r6, 3, "DEPTH OF FIELD")
    this.gpToggle(a.r7, 4, "VIGNETTE")
    this.gpButton(a.r8, "MORE OPTIONS", "gpMore")
    b = this.page7
    b.h0.text = "DISTANCE AND DETAIL"
    b.h1.text = "MORE"
    this.gpSlider(b.r0, 12, "DRAW DISTANCE", 50, 400)
    this.gpSlider(b.r1, 13, "OBJECT DETAIL", 50, 400)
    this.gpSlider(b.r2, 11, "SHADOW DISTANCE", 50, 300)
    this.gpSlider(b.r3, 14, "GRASS", 0, 100)
    this.gpToggle(b.r4, 6, "COLOR GRADING")
    this.gpToggle(b.r5, 7, "FOG")
    this.gpChoice(b.r6, 16, "BUTTON ICONS", ["AUTOMATIC", "XBOX", "PLAYSTATION"])
    this.gpToggle(b.r7, 15, "MORE PADS")
    this.gpButton(b.r8, "PRESETS", "gpPresets")
    c = this.page8
    c.h0.text = "PRESETS"
    c.h1.text = ""
    this.gpButton(c.r0, "CLEAN IMAGE", "gpClean")
    this.gpButton(c.r1, "ORIGINAL LOOK", "gpOriginal")
    this.gpButton(c.r2, "HIGHEST QUALITY", "gpHighest")
P.gpFill = gpFill

def gpClean():
    this.gpSet(40, 1)
    this.gpFill()
def gpOriginal():
    this.gpSet(40, 2)
    this.gpFill()
def gpHighest():
    this.gpSet(40, 3)
    this.gpFill()
def gpMore():
    this.gotoPage(7)
def gpPresets():
    this.gotoPage(8)
def gpOpen():
    if this.m_bOptionsChanged: this.saveDisplayChanges()
    if this.m_bIsSettingsAcceptPopupOpen == False: this.gotoPage(6)
P.gpClean = gpClean
P.gpOriginal = gpOriginal
P.gpHighest = gpHighest
P.gpMore = gpMore
P.gpPresets = gpPresets
P.gpOpen = gpOpen

def initControls():
    this.gp_initControls()
    p = this.page1
    p.controller_remapping._y = 368
    p.xbox_controller_remapping._y = 413
    p.audio_options._y = 462
    p.display_options._y = 508
    this.gpButton(this.page3.gp_open, "MORE GRAPHICS OPTIONS", "gpOpen")
    this.gpFill()
P.initControls = initControls

def setupMenuControls():
    this.gp_setupMenuControls()
    last = this.page3.bloom
    mine = this.page3.gp_open
    nxt = last.downControl
    last.downControl = mine
    mine.upControl = last
    mine.downControl = nxt
    nxt.upControl = mine
    fov = this.page1.camera_fov
    pad = this.page1.gp_padsens
    below = fov.downControl
    fov.downControl = pad
    pad.upControl = fov
    pad.downControl = below
    below.upControl = pad
    a = this.page6
    b = this.page7
    c = this.page8
    la = [a.r0, a.r1, a.r2, a.r3, a.r4, a.r5, a.r6, a.r7, a.r8]
    lb = [b.r0, b.r1, b.r2, b.r3, b.r4, b.r5, b.r6, b.r7, b.r8]
    lc = [c.r0, c.r1, c.r2]
    if this.m_bIsGamepad == False:
        if this.iPage == 6: la.push(this.backButton)
        if this.iPage == 7: lb.push(this.backButton)
        if this.iPage == 8: lc.push(this.backButton)
    _global.Options.OptionsControl.setupMenu(la, True)
    _global.Options.OptionsControl.setupMenu(lb, True)
    _global.Options.OptionsControl.setupMenu(lc, True)
P.setupMenuControls = setupMenuControls

def gotoPage(page):
    this.gp_gotoPage(page)
    this.page6._visible = page == 6
    this.page7._visible = page == 7
    this.page8._visible = page == 8
    if page > 5:
        this.page1._visible = False
        this.page2._visible = False
        this.page3._visible = False
        this.page4._visible = False
        this.page5._visible = False
        this.backButton.buttonText.text = "*BOAT007TEXT"
        this.backButton._visible = not this.m_bIsGamepad
        this.backButton.gotoAndStop("Normal")
        this.saveButton._visible = False
        this.defaultsButton._visible = False
        this.hintbar.ClearButtonText(_global.DFControls.HintBar.BUTTON_X)
        this.hintbar._visible = this.m_bIsGamepad
        this.hintbar.Layout()
        if page == 6: _global.g_Navigator.SetCurrentFocus(this.page6.r0)
        if page == 7: _global.g_Navigator.SetCurrentFocus(this.page7.r0)
        if page == 8: _global.g_Navigator.SetCurrentFocus(this.page8.r0)
P.gotoPage = gotoPage

def exitToMenu():
    if this.iPage > 5:
        this.gpSet(41, 0)
        if this.iPage == 8: this.gotoPage(7)
        else:
            if this.iPage == 7: this.gotoPage(6)
            else: this.gotoPage(3)
        _global.Common.Sounds.PlaySound(_global.Common.Sounds.SOUND_BACK)
    else:
        this.gpSet(41, 0)
        this.gp_exitToMenu()
P.exitToMenu = exitToMenu

def resetToDefaults():
    this.gp_resetToDefaults()
    this.gpSet(40, 4)
    this.gpFill()
P.resetToDefaults = resetToDefaults
