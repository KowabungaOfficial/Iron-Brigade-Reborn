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
        if this.gpId == 26: this.gpOwner.gpVulkanLabel(this)
    c.update = up
    c.on_check.oCallbackObject = c
    c.on_check.sCallbackObjectFunctionName = "checkOn"
    c.off_check.oCallbackObject = c
    c.off_check.sCallbackObjectFunctionName = "checkOff"
P.gpToggle = gpToggle

# Vulkan takes effect when the game starts again: until then the row says so, like Frame Rate.
def gpVulkanLabel(c):
    s = this.gpGet(31)
    if s > 1.5: c.setLabel("VULKAN UNAVAILABLE")
    else:
        if s > 0.5: c.setLabel("RESTART GAME")
        else: c.setLabel("VULKAN (DXVK)")
P.gpVulkanLabel = gpVulkanLabel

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
        if this.gpId == 63: this.gpOwner.gpCal = val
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
    this.gpToggle(this.page3.gp_borderless, 18, "BORDERLESS WINDOW")
    this.gpToggle(this.page3.gp_taa, 24, "TAA")
    this.gpSlider(this.page3.gp_taasharp, 25, "TAA SHARPNESS", 0, 100)
    a = this.page6
    a.h0.text = "GRAPHICS"
    this.gpChoice(a.r0, 1, "FRAME RATE", ["30 FPS", "60 FPS", "90 FPS", "120 FPS", "144 FPS", "165 FPS", "240 FPS"])
    this.gpToggle(a.r1, 2, "SHOW FRAME RATE")
    this.gpChoice(a.r2, 17, "SUPERSAMPLING", ["OFF", "2X", "4X"])
    this.gpChoice(a.r3, 9, "TEXTURE FILTER", ["STANDARD", "2X", "4X", "8X", "16X"])
    this.gpChoice(a.r4, 21, "SHADOW QUALITY", ["ORIGINAL", "HIGH"])
    this.gpSlider(a.r5, 11, "SHADOW DISTANCE", 50, 300)
    this.gpSlider(a.r6, 12, "DRAW DISTANCE", 50, 400)
    this.gpSlider(a.r7, 13, "OBJECT DETAIL", 50, 400)
    this.gpSlider(a.r8, 14, "GRASS", 0, 100)
    this.gpChoice(a.r9, 20, "GRASS DISTANCE", ["ORIGINAL", "FAR", "VERY FAR", "MAXIMUM"])
    this.gpSlider(a.r10, 23, "GRASS BRIGHTNESS", 20, 100)
    this.gpToggle(a.r11, 26, "VULKAN (DXVK)")
    this.gpVulkanLabel(a.r11)
    this.gpButton(a.r12, "MORE OPTIONS", "gpMore")
    b = this.page7
    b.h0.text = "MORE OPTIONS"
    this.gpToggle(b.r0, 7, "FOG")
    this.gpToggle(b.r1, 22, "SMOKE AND DUST")
    this.gpSlider(b.r2, 10, "BLOOM", 0, 200)
    this.gpToggle(b.r3, 3, "DEPTH OF FIELD")
    this.gpToggle(b.r4, 4, "VIGNETTE")
    this.gpToggle(b.r5, 6, "COLOR GRADING")
    this.gpChoice(b.r6, 16, "BUTTON ICONS", ["AUTOMATIC", "XBOX", "PLAYSTATION"])
    this.gpToggle(b.r7, 15, "MORE PADS")
    this.gpToggle(b.r8, 27, "HUD AT SCREEN EDGES")
    this.gpToggle(b.r9, 28, "CHECK FOR UPDATES")
    this.gpButton(b.r10, "PRESET: CLEAN IMAGE", "gpClean")
    this.gpButton(b.r11, "PRESET: ORIGINAL LOOK", "gpOriginal")
    this.gpButton(b.r12, "PRESET: HIGHEST QUALITY", "gpHighest")
    this.gpFillGyro()
P.gpFill = gpFill

def gpFillGyro():
    a = this.page8
    a.h0.text = "GYRO AIMING"
    this.gpChoice(a.r0, 60, "GYRO AIMING", ["OFF", "ALWAYS ON", "WHILE AIMING"])
    this.gpChoice(a.r1, 61, "GYRO SENSITIVITY", ["0.25", "0.50", "0.75", "1.00", "1.25", "1.50", "1.75", "2.00", "2.25", "2.50", "2.75", "3.00", "3.25", "3.50", "3.75", "4.00", "4.25", "4.50", "4.75", "5.00", "5.25", "5.50", "5.75", "6.00", "6.25", "6.50", "6.75", "7.00", "7.25", "7.50", "7.75", "8.00", "8.25", "8.50", "8.75", "9.00", "9.25", "9.50", "9.75", "10.00"])
    this.gpChoice(a.r2, 62, "GYRO SPACE", ["PLAYER SPACE", "WORLD SPACE", "LOCAL YAW", "LOCAL ROLL"])
    this.gpChoice(a.r3, 63, "GYRO CALIBRATION", ["AUTOMATIC", "CALIBRATE NOW"])
    a.gpOwner = this
    def frame():
        if this.gpOwner.gpCal > 0.5:
            if this.gpOwner.gpGet(63) < 0.5:
                this.gpOwner.gpCal = 0
                this.gpOwner.gpChoice(this.r3, 63, "GYRO CALIBRATION", ["AUTOMATIC", "CALIBRATE NOW"])
    a.onEnterFrame = frame
P.gpFillGyro = gpFillGyro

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
def gpOpen():
    this.gotoPage(6)
def gpGyro():
    this.gotoPage(8)
P.gpClean = gpClean
P.gpOriginal = gpOriginal
P.gpHighest = gpHighest
P.gpMore = gpMore
P.gpOpen = gpOpen
P.gpGyro = gpGyro

# Settings & Controls: eleven rows on the shared background, Upload Error Reports (it reported to a server that is gone)
# left out. Display: Borderless Window under Fullscreen, TAA and TAA Sharpness under the game's own anti-aliasing, every
# row centred on its band.
def initControls():
    this.gp_initControls()
    p = this.page1
    p.invert_y._y = ROW(TOG,0)
    p.controller_vibration._y = ROW(TOG,1)
    p.camera_sensitivity._y = ROW(SLI,2)
    p.camera_fov._y = ROW(SLI,4)
    p.controller_remapping._y = ROW(BTN,5)
    p.xbox_controller_remapping._y = ROW(BTN,6)
    p.audio_options._y = ROW(BTN,8)
    p.display_options._y = ROW(BTN,9)
    p.upload_reports._visible = False
    q = this.page3
    q.subtitles._y = ROW(TOG,0)
    q.screen_brightness._y = ROW(SLI,1)
    q.resolution._y = ROW(CHO,2)
    q.fullscreen._y = ROW(TOG,3)
    q.vsync._y = ROW(TOG,5)
    q.shadowmapping._y = ROW(TOG,6)
    q.ssao._y = ROW(TOG,7)
    q.fxaa._y = ROW(TOG,8)
    q.bloom._y = ROW(TOG,11)
    this.gpButton(p.gp_gyro, "GYRO AIMING", "gpGyro")
    this.gpButton(p.gp_graphics, "GRAPHICS OPTIONS", "gpOpen")
    this.gpFill()
P.initControls = initControls

def setupMenuControls():
    this.gp_setupMenuControls()
    p = this.page1
    l1 = [p.invert_y, p.controller_vibration, p.camera_sensitivity, p.gp_padsens, p.camera_fov, p.controller_remapping, p.xbox_controller_remapping, p.gp_gyro, p.audio_options, p.display_options, p.gp_graphics]
    if this.iPage == 1:
        if this.m_bIsGamepad == False:
            l1.push(this.defaultsButton)
            l1.push(this.backButton)
    q = this.page3
    l3 = [q.subtitles, q.screen_brightness]
    if q.resolution.Enabled(): l3.push(q.resolution)
    l3.push(q.fullscreen)
    l3.push(q.gp_borderless)
    l3.push(q.vsync)
    l3.push(q.shadowmapping)
    l3.push(q.ssao)
    l3.push(q.fxaa)
    l3.push(q.gp_taa)
    l3.push(q.gp_taasharp)
    l3.push(q.bloom)
    if this.iPage == 3:
        if this.m_bIsGamepad == False:
            l3.push(this.backButton)
            if this.m_bOptionsChanged: l3.push(this.saveButton)
    a = this.page6
    b = this.page7
    la = [a.r0, a.r1, a.r2, a.r3, a.r4, a.r5, a.r6, a.r7, a.r8, a.r9, a.r10, a.r11, a.r12]
    lb = [b.r0, b.r1, b.r2, b.r3, b.r4, b.r5, b.r6, b.r7, b.r8, b.r9, b.r10, b.r11, b.r12]
    g = this.page8
    lg = [g.r0, g.r1, g.r2, g.r3]
    if this.m_bIsGamepad == False:
        if this.iPage == 8: lg.push(this.backButton)
        if this.iPage == 6: la.push(this.backButton)
        if this.iPage == 7: lb.push(this.backButton)
    _global.Options.OptionsControl.setupMenu(l1, True)
    _global.Options.OptionsControl.setupMenu(l3, True)
    _global.Options.OptionsControl.setupMenu(la, True)
    _global.Options.OptionsControl.setupMenu(lb, True)
    _global.Options.OptionsControl.setupMenu(lg, True)
P.setupMenuControls = setupMenuControls

# A twelfth row (the Display page) reaches down to the Back and Save buttons and the controller hint bar: there they sit
# lower, and on the mod's own pages (thirteen rows) one row lower again.
def gpLower(on):
    if this.gpBackY == None:
        this.gpBackY = this.backButton._y
        this.gpSaveY = this.saveButton._y
        this.gpHintY = this.hintbar._y
    if on:
        d = LOWER
        if this.iPage > 5: d = DEEPER
        this.backButton._y = this.gpBackY + d
        this.saveButton._y = this.gpSaveY + d
        this.hintbar._y = this.gpHintY + d
    else:
        this.backButton._y = this.gpBackY
        this.saveButton._y = this.gpSaveY
        this.hintbar._y = this.gpHintY
P.gpLower = gpLower

def gotoPage(page):
    this.gp_gotoPage(page)
    low = page > 5
    if page == 3: low = True
    if page == 8: low = False
    this.gpLower(low)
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
        if this.iPage == 7:
            this.gotoPage(6)
            _global.g_Navigator.SetCurrentFocus(this.page6.r12)
        else:
            gyro = this.iPage == 8
            this.gotoPage(1)
            if gyro: _global.g_Navigator.SetCurrentFocus(this.page1.gp_gyro)
            else: _global.g_Navigator.SetCurrentFocus(this.page1.gp_graphics)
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
