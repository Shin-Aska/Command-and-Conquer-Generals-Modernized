#!/usr/bin/env python3
"""Generate the native ten-tab Options screen, authored on the original 800x600 grid.

The tabs use the v4.2.0 native art and geometry. Effects and Water each fit on one page.
Graphics, Controls and Interface expose additional settings through their More button.
Pages and their More counterparts share one bounds rectangle; OptionsMenu.cpp shows one.
All controls keep their existing IDs so changing presentation does not change saved options.

    python3 optionsmenu_layout.py <retail or generated .wnd> <output .wnd>
    python3 optionsmenu_layout.py selfcheck

The generator accepts the original retail OptionsMenu.wnd, previous generated layouts, and
its own output. It is deterministic and never needs the installed game's loose files.
"""

import os
from pathlib import Path
import re
import sys

import wndlayout
from wndlayout import clone


# The panel and everything on it, in the layout's own 800x600 creation resolution.  One inner edge,
# 16 pixels in from the panel on both sides, is where the title, the tabs, the pages, the buttons
# and the version line all start and stop.  The frame is as tall as the tallest group column needs -
# Effects' Shadows column and Graphics' Quality column both end 312 pixels below their heading, on the
# page's last pixel - plus the title, the tabs and the buttons, and it is centred on the 600 line: 58
# above it, 58 below.  A column that runs past the page is refused when the layout is built.  Ten tabs
# share the inner width.
PANEL = (20, 58, 760, 484)          # left, top, width, height
INNER_LEFT, INNER_WIDTH = 36, 728
TITLE = (INNER_LEFT, 64, 400, 32)
RULE = (20, 100, 760, 1)
TAB_TOP, TAB_HEIGHT, TAB_GAP = 108, 28, 4
PAGE = (INNER_LEFT, 142, INNER_WIDTH, 320)
BUTTON_TOP, BUTTON_HEIGHT, BUTTON_WIDTH = 478, 32, 180
VERSION = (INNER_LEFT, 518, INNER_WIDTH, 16)

TABS = [
    ("PageDisplay",  "TabDisplay",  "GUI:OptionsTabDisplay"),
    ("PageGraphics", "TabGraphics", "GUI:OptionsTabGraphics"),
    ("PageEffects",  "TabEffects",  "GUI:OptionsTabEffects"),
    ("PageWater",    "TabWater",    "GUI:OptionsTabWater"),
    ("PageAudio",    "TabAudio",    "GUI:OptionsTabAudio"),
    ("PageControls", "TabControls", "GUI:OptionsTabControls"),
    ("PageInterface", "TabInterface", "GUI:OptionsTabInterface"),
    ("PageNetwork",  "TabNetwork",  "GUI:OptionsTabNetwork"),
    ("PageHotkeys",  "TabHotkeys",  "GUI:OptionsTabHotkeys"),
    ("PageMods",     "TabMods",     "GUI:OptionsTabMods"),
]

# The Hotkeys page is two lists rather than groups of settings: every command on the left, and on the
# right the command bar of one building or unit, picked by general and object.  Its lists are cloned
# from the LAN lobby's chat list, the one scrolling list box with EA's art that is two layouts away,
# and its buttons from the Network page's Refresh.  OptionsMenuHotkeys.cpp fills all of it in.
#   (name, left, top, width, height)
HOTKEY_LIST_SOURCE = "ListboxChatWindowLanGame"
HOTKEY_COMMANDS = ("ListboxHotkeyCommands", 40, 182, 344, 220)
HOTKEY_FACTION = ("ComboBoxHotkeyFaction", 408, 182, 352, 24)
HOTKEY_OBJECT = ("ComboBoxHotkeyObject", 408, 214, 352, 24)
HOTKEY_BUTTONS = ("ListboxHotkeyButtons", 408, 246, 352, 156)
# four lines of the notes' 10 point lettering: a clash names every button on the letter
HOTKEY_NOTE = ("HotkeyNote", 34, 408, 398, 54)
HOTKEY_HEADINGS = [("GUI:HotkeysCommands", 40), ("GUI:HotkeysCommandBar", 408)]
#   (name, caption key, left)
HOTKEY_BUTTON_ROW = [("ButtonHotkeyChange", "GUI:HotkeysChange", 440),
                     ("ButtonHotkeyClear", "GUI:HotkeysClear", 548),
                     ("ButtonHotkeyDefault", "GUI:HotkeysDefault", 656)]
HOTKEY_BUTTON_TOP, HOTKEY_BUTTON_WIDTH = 412, 104
# the share of each list's width a column takes: name and key, and on the bar a cameo first
HOTKEY_COMMAND_COLUMNS = (68, 32)
HOTKEY_BUTTON_COLUMNS = (12, 66, 22)
# strings OptionsMenuHotkeys.cpp shows besides the captions above
HOTKEY_STRINGS = ["GUI:HotkeysNone", "GUI:HotkeysPressKey", "GUI:HotkeysPressLetter",
                  "GUI:HotkeysClash", "GUI:HotkeysAlsoOn", "GUI:HotkeysFixed", "GUI:HotkeysGameKey",
                  "GUI:HotkeysMoved", "GUI:HotkeysPick", "GUI:HotkeysOnFixedKey",
                  "GUI:HotkeysButtonMoved", "TOOLTIP:HotkeyChange", "TOOLTIP:HotkeyClear",
                  "TOOLTIP:HotkeyDefault"]

# EA's four group panels.  Each drew a framed box of its own inside the page, sized for a heading
# and a row that are gone, so no two pages had their first control in the same place.  The panels
# go and their controls stand on the page; the two volume sliders EA left outside the audio panel
# come along with the rest.
GROUPS = ["VideoParent", "AudioParent", "ScrollParent", "NetworkParent"]
LOOSE = ["SliderMusicVolume", "SliderSFXVolume"]

# The advanced display popup.  Every setting in it is a graphics setting and it opened only when
# Custom was picked in a combo box on the display page, so a player choosing High never saw what
# High turns on.  Its controls move onto the Graphics page; the popup, its two buttons, its heading,
# its rules and its captions go.
ADVANCED = "WinAdvancedDisplayOptions"
GRAPHICS_CHECKS = [
    "Check3DShadows", "Check2DShadows", "CheckCloudShadows", "CheckGroundLighting",
    "CheckSmoothWater", "CheckShowProps", "CheckExtraAnimations",
    "CheckBehindBuilding", "CheckNoDynamicLOD",
]
ADVANCED_KEEP = GRAPHICS_CHECKS + ["CheckUnlockFPS", "LowResSlider", "ParticleCapSlider",
                                   "LabelTextureResolution", "LabelParticleCap"]

# Check boxes of the fork's that OptionsMenu.cpp fills in by name rather than through the catalog:
# swaying trees are a GameLOD.ini field like the popup's boxes, so they save under Custom with them.
MENU_CHECKS = ["CheckTreeSway"]

# Combo boxes OptionsMenu.cpp fills in by name for the same reason: the monitors on the desktop and
# the audio endpoints are not a range a catalog row can describe, and the speaker setup is EA's
# SpeakerType string in Options.ini, which the audio manager reads itself.
MENU_COMBOS = ["ComboBoxMonitor", "ComboBoxGraphicsAdapter", "ComboBoxSpeakerType", "ComboBoxAudioDevice"]

# The catalog's shadow rows, which stood in GameData.ini with no control until the Effects page.
SHADOW_CHECKS = ["Check3DShadows", "Check2DShadows", "CheckCloudShadows", "CheckInfantryShadows",
                 "CheckProjectileShadows", "CheckPropShadows", "CheckParticleShadows"]

# The tab a page opens is already captioned with the page's name, so EA's caption inside the panel
# says the same word a second time, and the rule under it then divides nothing from nothing.  Both
# go: the headings are unnamed statics inside the four group panels, found by the string they draw,
# and the four rules are loose children of the old parent.
HEADINGS = ["GUI:DisplayOptions", "GUI:AudioOptions", "GUI:ControlOptions", "GUI:NetworkOptions"]
RULES = ["Line1", "Line2", "Line3", "Line4"]

# The keyboard button opens a screen that no longer exists, so it goes out here rather than being
# deleted from the output by hand every time this runs.  It shipped HIDDEN and off the right edge
# with nothing behind it: the layout its code wanted was never in any .big.
DROP = ["ButtonKeyboardOptions"]

# Controls EA left unnamed that still have to be positioned, found by what they draw and given a
# name on the way through.
NAME_THE_UNNAMED = [
    ("GUI:AntiAliasing", "AntiAliasingLabel"),
    ("GUI:LowResSlider", "LabelTextureResolution"),
    ("GUI:ParticleCap", "LabelParticleCap"),
    ("GUI:Options", "LabelTitle"),
]

# The templates new controls are cloned from, and whose lettering the moved ones take.
CHECK, LABEL, COMBO, SLIDER = "Retaliation", "DetailLabel", "ComboBoxDetail", "SliderGamma"

# The fork's own controls.  Where they stand is decided below with everything else.
#   (template, name, text key)
NEW_CONTROLS = [
    ("ButtonFirewallRefresh", "ButtonShaderCache", "GUI:ShaderCacheButton"),
    (LABEL,  "LabelMonitor",           "GUI:Monitor"),
    (COMBO,  "ComboBoxMonitor",        None),
    (LABEL,  "LabelGraphicsAdapter",   "GUI:GraphicsAdapter"),
    (COMBO,  "ComboBoxGraphicsAdapter", None),
    (LABEL,  "LabelWindowMode",        "GUI:WindowMode"),
    (COMBO,  "ComboBoxWindowMode",     None),
    (LABEL,  "LabelFullscreenScaling", "GUI:FullscreenScaling"),
    (COMBO,  "ComboBoxFullscreenScaling", None),
    (LABEL,  "LabelRenderScale",       "GUI:RenderScale"),
    (SLIDER, "SliderRenderScale",      None),
    (CHECK,  "CheckVSync",             "GUI:VSync"),
    (LABEL,  "LabelFrameRateLimit",    "GUI:FrameRateLimit"),
    (COMBO,  "ComboBoxFrameRateLimit", None),
    (LABEL,  "LabelBackgroundFrameRateLimit", "GUI:BackgroundFrameRateLimit"),
    (COMBO,  "ComboBoxBackgroundFrameRateLimit", None),
    (CHECK,  "CheckUseOriginalMainMenu", "GUI:UseOriginalMainMenu"),
    (CHECK,  "CheckClassicGraphics",   "GUI:ClassicGraphics"),
    (LABEL,  "LabelWaterStyle",       "GUI:WaterStyle"),
    (COMBO,  "ComboBoxWaterStyle",      None),
    (LABEL,  "LabelCloudStyle",        "GUI:CloudStyle"),
    (COMBO,  "ComboBoxCloudStyle",      None),
    (LABEL,  "LabelWaterReflection",   "GUI:WaterReflection"),
    (COMBO,  "ComboBoxWaterReflection", None),
    (LABEL,  "LabelWaterReflectionDetail", "GUI:WaterReflectionDetail"),
    (COMBO,  "ComboBoxWaterReflectionDetail", None),
    (CHECK,  "CheckWaterReflectionEnabled", "GUI:WaterReflectionEnabled"),
    (CHECK,  "CheckWaterShoreWaveTurning", "GUI:WaterShoreWaveTurning"),
    (CHECK,  "CheckWaterWaveFiltering", "GUI:WaterWaveFiltering"),
    (LABEL,  "LabelWaterFftResolution", "GUI:WaterFftResolution"),
    (COMBO,  "ComboBoxWaterFftResolution", None),
    (LABEL,  "LabelWaterShadingResolution", "GUI:WaterShadingResolution"),
    (COMBO,  "ComboBoxWaterShadingResolution", None),
    (LABEL,  "LabelWaterRefractionQuality", "GUI:WaterRefractionQuality"),
    (COMBO,  "ComboBoxWaterRefractionQuality", None),
    (LABEL,  "LabelMSAA",              "GUI:MSAA"),
    (COMBO,  "ComboBoxMSAA",           None),
    (LABEL,  "LabelBloom",             "GUI:Bloom"),
    (COMBO,  "ComboBoxBloom",          None),
    (LABEL,  "LabelTextureFilter",     "GUI:TextureFilter"),
    (COMBO,  "ComboBoxTextureFilter",  None),
    (LABEL,  "LabelAnisotropy",        "GUI:Anisotropy"),
    (SLIDER, "SliderAnisotropy",       None),
    (LABEL,  "LabelHealthBars",        "GUI:HealthBars"),
    (COMBO,  "ComboBoxHealthBars",     None),
    (LABEL,  "LabelPlayerColors",      "GUI:PlayerColors"),
    (COMBO,  "ComboBoxPlayerColors",   None),
    (LABEL,  "LabelLanguage",          "GUI:Language"),
    (COMBO,  "ComboBoxLanguage",       None),
    (CHECK,  "CheckOrderLines",        "GUI:OrderLines"),
    (LABEL,  "LabelRallyPointStyle",   "GUI:RallyPointStyle"),
    (COMBO,  "ComboBoxRallyPointStyle", None),
    (CHECK,  "CheckAircraftAltitudeLine", "GUI:AircraftAltitudeLine"),
    (LABEL,  "LabelSelectionOutlines", "GUI:SelectionOutlines"),
    (COMBO,  "ComboBoxSelectionOutlines", None),
    (CHECK,  "CheckNetBox",            "GUI:NetBox"),
    (CHECK,  "CheckEmptyBuildingPips", "GUI:EmptyBuildingPips"),
    (CHECK,  "CheckZoomToCursor",      "GUI:ZoomToCursor"),
    (CHECK,  "CheckIsometricCamera",   "GUI:IsometricCamera"),
    (CHECK,  "CheckCameraShake",       "GUI:CameraShake"),
    (CHECK,  "CheckStartAtMaxZoom",    "GUI:StartAtMaxZoom"),
    (CHECK,  "CheckSnapCamera45",      "GUI:SnapCamera45"),
    (CHECK,  "CheckGridBuild",         "GUI:GridBuild"),
    (CHECK,  "CheckSnapBuild45",       "GUI:SnapBuild45"),
    (CHECK,  "CheckSnapBuildNeighbour", "GUI:SnapBuildNeighbour"),
    (CHECK,  "CheckNudgeBuild",        "GUI:NudgeBuild"),
    (LABEL,  "LabelDragTolerance",     "GUI:DragTolerance"),
    (SLIDER, "SliderDragTolerance",    None),
    (CHECK,  "CheckTreeSway",          "GUI:TreeSway"),
    (CHECK,  "CheckInfantryShadows",   "GUI:InfantryShadows"),
    (CHECK,  "CheckProjectileShadows", "GUI:ProjectileShadows"),
    (CHECK,  "CheckPropShadows",       "GUI:PropShadows"),
    (CHECK,  "CheckParticleShadows",   "GUI:ParticleShadows"),
    (LABEL,  "LabelSmoke",             "GUI:Smoke"),
    (COMBO,  "ComboBoxSmoke",          None),
    (CHECK,  "CheckParticleBounce",    "GUI:ParticleBounce"),
    (CHECK,  "CheckChromaLighting",    "GUI:ChromaLighting"),
    (LABEL,  "LabelAmbientVolume",     "GUI:AmbientVolume"),
    (SLIDER, "SliderAmbientVolume",    None),
    (LABEL,  "LabelMasterVolume",      "GUI:MasterVolume"),
    (SLIDER, "SliderMasterVolume",     None),
    (CHECK,  "CheckDynamicMusic",      "GUI:DynamicMusic"),
    (LABEL,  "LabelAudioDevice",       "GUI:AudioDevice"),
    (COMBO,  "ComboBoxAudioDevice",    None),
    (LABEL,  "LabelSpeakerType",       "GUI:SpeakerType"),
    (COMBO,  "ComboBoxSpeakerType",    None),
    (CHECK,  "CheckMuteInBackground",  "GUI:MuteInBackground"),
    (CHECK,  "CheckLegacySound",       "GUI:LegacySound"),
    (LABEL,  "LabelZoomSpeed",         "GUI:ZoomSpeed"),
    (SLIDER, "SliderZoomSpeed",        None),
    (LABEL,  "LabelShadowQuality",     "GUI:ShadowQuality"),
    (COMBO,  "ComboBoxShadowQuality",  None),
    (CHECK,  "CheckVolumetricSmoke",   "GUI:VolumetricSmoke"),
    (LABEL,  "LabelLightingStyle",     "GUI:LightingStyle"),
    (COMBO,  "ComboBoxLightingStyle",  None),
    (CHECK,  "CheckSmokeFireLighting", "GUI:SmokeFireLighting"),
    (CHECK,  "CheckDebrisTrails",      "GUI:DebrisTrails"),
    (CHECK,  "CheckEdgeScrollWindowed", "GUI:EdgeScrollWindowed"),
    (CHECK,  "CheckFormationDrag",     "GUI:FormationDrag"),
    (CHECK,  "CheckBuildWithoutWorker", "GUI:BuildWithoutWorker"),
    (LABEL,  "LabelHealthBarColors",   "GUI:HealthBarColors"),
    (COMBO,  "ComboBoxHealthBarColors", None),
    (LABEL,  "LabelHudPlacement",     "GUI:HudPlacement"),
    (COMBO,  "ComboBoxHudPlacement",  None),
    (LABEL,  "LabelHudScale",          "GUI:HudScale"),
    (SLIDER, "SliderHudScale",         None),
    (LABEL,  "LabelHudAccent",         "GUI:HudAccent"),
    (COMBO,  "ComboBoxHudAccent",      None),
    (LABEL,  "LabelHudWidth",          "GUI:HudWidth"),
    (COMBO,  "ComboBoxHudWidth",       None),
    (LABEL,  "LabelHotkeyScheme",      "GUI:HotkeyScheme"),
    (COMBO,  "ComboBoxHotkeyScheme",   None),
    (LABEL,  "LabelMenuTransitionSpeed", "GUI:MenuTransitionSpeed"),
    (SLIDER, "SliderMenuTransitionSpeed", None),
    (CHECK,  "CheckAssetPreloading", "GUI:AssetPreloading"),
    (LABEL,  "LabelMinimapSize",       "GUI:MinimapSize"),
    (SLIDER, "SliderMinimapSize",      None),
    (LABEL,  "LabelGameSpeedMissions", "GUI:GameSpeedMissions"),
    (COMBO,  "ComboGameSpeedMissions", None),
    (CHECK,  "CheckMapLight",          "GUI:MapLight"),
    (CHECK,  "CheckTeamGlow",          "GUI:TeamGlow"),
    (CHECK,  "CheckWaterFoam",         "GUI:WaterFoam"),
    (CHECK,  "CheckGroundMarks",       "GUI:GroundMarks"),
    (CHECK,  "CheckFirelight",         "GUI:Firelight"),
    (CHECK,  "CheckHemiAmbient",       "GUI:HemiAmbient"),
    (CHECK,  "CheckAmbientOcclusion",  "GUI:AmbientOcclusion"),
    (CHECK,  "CheckInternalHdr",       "GUI:InternalHdr"),
    (CHECK,  "CheckWeather",           "GUI:Weather"),
    (CHECK,  "CheckWaterSplashes",     "GUI:WaterSplashes"),
    (CHECK,  "CheckFloodPhysics",      "GUI:FloodPhysics"),
    (CHECK,  "CheckAtmosphere",        "GUI:Atmosphere"),
    (CHECK,  "CheckStructureCollapse", "GUI:StructureCollapse"),
    (CHECK,  "CheckSmoothMotion",      "GUI:SmoothMotion"),
    (CHECK,  "CheckHeatHaze",          "GUI:HeatHaze"),
    (CHECK,  "CheckGroundFoliage",     "GUI:GroundFoliage"),
    (LABEL,  "LabelEnhancedGrass",     "GUI:EnhancedGrass"),
    (COMBO,  "ComboBoxEnhancedGrass",  None),
    (CHECK,  "CheckInteractiveVegetation", "GUI:InteractiveVegetation"),
    (CHECK,  "CheckEnhancedTrees",     "GUI:EnhancedTrees"),
    (CHECK,  "CheckLeafLightingMotion","GUI:LeafLightingMotion"),
    (LABEL,  "LabelGraphicsQuality",   "GUI:GraphicsQuality"),
    (SLIDER, "SliderGraphicsQuality",  None),
]

NEW_CONTROLS += [
    (CHECK, "CheckHDPortraits", "GUI:HDPortraits"),
    (LABEL, "LabelModelDetail", "GUI:ModelDetail"),
    (COMBO, "ComboBoxModelDetail", None),
    (CHECK, "CheckUseHardwareRayTracing", "GUI:UseHardwareRayTracing"),
    (LABEL, "LabelSunShafts", "GUI:SunShafts"),
    (COMBO, "ComboBoxSunShafts", None),
    (CHECK, "CheckTerrainRelief", "GUI:TerrainRelief"),
    (CHECK, "CheckAircraftSurfaceEffects", "GUI:AircraftSurfaceEffects"),
    (CHECK, "CheckRagdoll", "GUI:Ragdoll"),
    (CHECK, "CheckUnderwaterClarity", "GUI:UnderwaterClarity"),
    (CHECK, "CheckIncomeSound", "GUI:IncomeSound"),
    (CHECK, "CheckIdleWorkerCamera", "GUI:IdleWorkerCamera"),
    (CHECK, "CheckGridKeys", "GUI:GridKeys"),
    (CHECK, "CheckAllyViews", "GUI:AllyViews"),
    (LABEL, "LabelIncomeReadout", "GUI:IncomeReadout"),
    (COMBO, "ComboBoxIncomeReadout", None),
    (CHECK, "CheckHitFlash", "GUI:HitFlash"),
    (CHECK, "CheckDamageNumbers", "GUI:DamageNumbers"),
    (CHECK, "CheckSkipIntro", "GUI:SkipIntro"),
    (CHECK, "CheckSkipCutscenes", "GUI:SkipCutscenes"),
]

# EA's check boxes that shipped HIDDEN off the panel's right edge with working code behind them in
# OptionsMenu.cpp, which saves each one the moment it is clicked.  They come onto the pages with a
# tooltip each; their captions are EA's labels, retitled in Patch.str.
#   (name, tooltip key)
EA_PARKED = [
    ("CheckBoxDrawAnchor", "TOOLTIP:DrawScrollAnchor"),
    ("CheckBoxMoveAnchor", "TOOLTIP:MoveScrollAnchor"),
    ("CheckBoxSaveCamera", "TOOLTIP:SaveCamera"),
    ("CheckBoxUseCamera",  "TOOLTIP:UseCamera"),
]

# A slider on its own says nothing about where it stands, so each one has a readout beside it that
# OptionsMenu.cpp writes.  Cloned from a label with its caption and tooltip taken off.
READOUTS = [
    "ValueRenderScale", "ValueGamma", "ValueTextureResolution", "ValueParticleCap", "ValueAnisotropy",
    "ValueMusicVolume", "ValueSFXVolume", "ValueVoiceVolume", "ValueScrollSpeed",
    "ValueDragTolerance", "ValueAmbientVolume", "ValueZoomSpeed", "ValueMenuTransitionSpeed",
    "ValueMasterVolume", "ValueGraphicsQuality", "ValueMinimapSize", "ValueHudScale",
]

# Lines of small grey text under a control that say what its current choice does, written by
# OptionsMenu.cpp.  The detail preset is the one that needs it: picking Ultra only fills in the boxes,
# and nothing on the shipped screen said that Accept is what applies them.
#   (name, label key whose entries 0..count-1 it shows, count)
# The resolution's line is one short sentence, shown only when the monitor lists the picked size.
NOTES = [("DetailNote", "GUI:DetailNote", 5), ("ResolutionNote", "GUI:ResolutionNote", 1),
         ("RenderScaleNote", "GUI:RenderScaleNote", 1),
         ("GraphicsAdapterNote", "GUI:GraphicsAdapterNote", 1)]
NOTE_HEIGHT = 80
NOTE_HEIGHTS = {"ResolutionNote": 20, "RenderScaleNote": 20, "GraphicsAdapterNote": 60}


def note_height(name):
    return NOTE_HEIGHTS.get(name, NOTE_HEIGHT)
NOTE_FONT = 'NAME: "Arial", SIZE: 10, BOLD: 0'
# UIStyle's MUTED, the front end's colour for a second line
NOTE_COLOR = ("ENABLED:  164 170 190 255, ENABLEDBORDER:  0 0 0 255, "
              "DISABLED: 164 170 190 255, DISABLEDBORDER: 0 0 0 255, "
              "HILITE:   164 170 190 255, HILITEBORDER:   0 0 0 255")

# a cloned slider keeps its template's range unless it is given one; selfcheck holds these to the
# catalog row's own bounds
SLIDER_RANGES = [("SliderRenderScale", 50, 100), ("SliderAnisotropy", 0, 16), ("SliderDragTolerance", 2, 50),
                 ("SliderAmbientVolume", 0, 100), ("SliderZoomSpeed", 25, 300),
                 ("SliderMenuTransitionSpeed", 25, 400), ("SliderMasterVolume", 0, 100),
                 ("SliderGraphicsQuality", 0, 10), ("SliderMinimapSize", 100, 200), ("SliderHudScale", 0, 37)]

# EA's captions that do not fit the page: two popup headings written in capitals, and a check box
# caption that ran 20 pixels past the panel's right edge once it stood in a 268 pixel column.
#   (control, text key)
TEXT_OVERRIDES = [
    ("LabelTextureResolution", "GUI:TextureResolution"),
    ("LabelParticleCap", "GUI:ParticleLimit"),
    ("CheckNoDynamicLOD", "GUI:NeverLowerDetail"),
]

# Three columns on every page, one spacing scale: 4 8 16 24 32.  Columns 224 wide, 24 apart, 4 in
# from the page edge; a group's heading on its top and its content 32 below, the first heading on
# 150.  A setting is its label over its control, pitch 56, and a slider stops at 136 with its readout
# beside it on the same row; a check box takes 28, a button 32.  A column holds one group, or two
# stacked 16 apart when a page has more groups than columns.
COLUMNS = (40, 288, 536)
COLUMN_WIDTH = 224
HEADING_TOP, CONTENT_TOP = 150, 182
HEADING_PITCH, GROUP_GAP = CONTENT_TOP - HEADING_TOP, 16
ROW_HEIGHT, SETTING_PITCH, CHECK_PITCH, BUTTON_PITCH = 24, 56, 28, 32
READOUT_LEFT, READOUT_WIDTH = 144, 80
INLINE_LABEL_WIDTH = 100
# A static text draws its first glyph 6px inside its rectangle, so labels, headings and readouts start
# 6px left of the edge the boxes and check glyphs share, and their text lands on it.  A readout still
# sits a few pixels below its slider's bar - the bar is drawn in the top of the slider's rectangle -
# and lifting it would push its rectangle into the label above, which the overlap check refuses.
TEXT_NUDGE = 6
GROUP_HEADING_COLOR = ("ENABLED:  186 255 12 255, ENABLEDBORDER:  0 2 0 255, "
                       "DISABLED: 186 255 12 255, DISABLEDBORDER: 0 2 0 255, "
                       "HILITE:   186 255 12 255, HILITEBORDER:   0 2 0 255")
# The open tab is the disabled button, and EA drew its caption 62,64,92 on the dark panel - about
# 2:1, and it read as a tab that could not be pressed.  It takes the heading green; the others stay white.
TAB_CAPTION_COLOR = ("ENABLED:  255 255 255 255, ENABLEDBORDER:  0 0 0 255, "
                     "DISABLED: 186 255 12 255, DISABLEDBORDER: 0 2 0 255, "
                     "HILITE:   186 255 12 255, HILITEBORDER:   0 2 0 255")


def setting(label, control, readout=None):
    return ("setting", label, control, readout)


# Each page's groups in reading order, sorted by what a setting does rather than where EA put it.
# Display is the screen itself; Graphics what the picture costs and how sharp it is, with the glow;
# Effects what stands in the world - shadows, scenery, smoke; Controls the camera, the orders, the
# placement of a building and the input devices; Interface the HUD, what is drawn over the
# battlefield and the language of the words.
#   (page, [(heading key, items)])
GROUP_LAYOUT = [
    ("PageDisplay", [
        ("GUI:OptionsGroupScreen", [
            setting("LabelMonitor", "ComboBoxMonitor"),
            setting("ResolutionLabel", "ComboBoxResolution"),
            ("note", "ResolutionNote"),
            setting("LabelWindowMode", "ComboBoxWindowMode"),
            setting("LabelFullscreenScaling", "ComboBoxFullscreenScaling"),
            ("check", "CheckVSync")]),
        ("GUI:OptionsGroupPicture", [
            setting("LabelRenderScale", "SliderRenderScale", "ValueRenderScale"),
            ("note", "RenderScaleNote"),
            setting("GammaLabel", "SliderGamma", "ValueGamma"),
            ("check", "CheckSmoothMotion"),
            # beside Classic Graphics on the Graphics page if there were room
            # the Screen column is full with the monitor and the resolution note
            setting("LabelFrameRateLimit", "ComboBoxFrameRateLimit"),
            setting("LabelBackgroundFrameRateLimit", "ComboBoxBackgroundFrameRateLimit")]),
        ("GUI:OptionsGroupHardware", [
            setting("LabelGraphicsAdapter", "ComboBoxGraphicsAdapter"),
            ("note", "GraphicsAdapterNote")]),
        # from Interface, whose first column ran past the page once HUD took Layout and HUD Width
        ("GUI:OptionsGroupMenus", [
            setting("LabelMenuTransitionSpeed", "SliderMenuTransitionSpeed", "ValueMenuTransitionSpeed"),
            ("check", "CheckAssetPreloading"),
            ("button", "ButtonShaderCache")])]),

    ("PageGraphics", [
        # the particle limit went to Effects' Particles group to make room for the quality slider
        ("GUI:OptionsGroupDetail", [
            setting("DetailLabel", "ComboBoxDetail"),
            setting("LabelGraphicsQuality", "SliderGraphicsQuality", "ValueGraphicsQuality"),
            ("note", "DetailNote"),
            setting("LabelTextureResolution", "LowResSlider", "ValueTextureResolution"),
            ("check", "CheckNoDynamicLOD")]),
        ("GUI:OptionsGroupImage", [
            ("check", "CheckClassicGraphics"),
            setting("LabelMSAA", "ComboBoxMSAA"),
            setting("LabelTextureFilter", "ComboBoxTextureFilter"),
            setting("LabelAnisotropy", "SliderAnisotropy", "ValueAnisotropy"),
            ("check", "CheckMapLight"),
            ("check", "CheckTeamGlow"),
            ("check", "CheckAtmosphere")]),
        ("GUI:OptionsGroupLighting", [
            setting("LabelLightingStyle", "ComboBoxLightingStyle"),
            setting("LabelBloom", "ComboBoxBloom"),
            ("check", "CheckGroundLighting"),
            ("check", "CheckHeatHaze"),
            ("check", "CheckHemiAmbient"),
            ("check", "CheckAmbientOcclusion"),
            ("check", "CheckInternalHdr"),
            ("check", "CheckFirelight")])]),

    ("PageEffects", [
        ("GUI:OptionsGroupShadows",
            [setting("LabelShadowQuality", "ComboBoxShadowQuality")]
            + [("check", name) for name in SHADOW_CHECKS]
            + [("check", "CheckVolumetricSmoke")]),
        ("GUI:OptionsGroupBattlefield", [
            ("inline", "LabelEnhancedGrass", "ComboBoxEnhancedGrass"),
            ("check", "CheckShowProps"),
            ("check", "CheckGroundFoliage"),
            ("check", "CheckInteractiveVegetation"),
            ("check", "CheckEnhancedTrees"),
            ("check", "CheckLeafLightingMotion"),
            ("check", "CheckTerrainRelief"),
            ("check", "CheckTreeSway"),
            ("check", "CheckWeather"),
            ("check", "CheckGroundMarks"),
            ("check", "CheckExtraAnimations"),
            ("check", "CheckStructureCollapse"),
            ("check", "CheckBehindBuilding"),
            ("check", "CheckRagdoll")]),
        ("GUI:OptionsGroupParticles", [
            setting("LabelParticleCap", "ParticleCapSlider", "ValueParticleCap"),
            setting("LabelSmoke", "ComboBoxSmoke"),
            setting("LabelCloudStyle", "ComboBoxCloudStyle"),
            ("check", "CheckParticleBounce"),
            ("check", "CheckSmokeFireLighting"),
            ("check", "CheckDebrisTrails"),
            ("check", "CheckAircraftSurfaceEffects")])]),

    ("PageWater", [
        ("GUI:OptionsGroupSurface", [
            setting("LabelWaterStyle", "ComboBoxWaterStyle"),
            ("check", "CheckSmoothWater"),
            ("check", "CheckWaterFoam"),
            ("check", "CheckWaterSplashes"),
            ("check", "CheckFloodPhysics")]),
        ("GUI:OptionsGroupWaves", [
            ("check", "CheckWaterShoreWaveTurning"),
            ("check", "CheckWaterWaveFiltering"),
            setting("LabelWaterFftResolution", "ComboBoxWaterFftResolution"),
            setting("LabelWaterShadingResolution", "ComboBoxWaterShadingResolution")]),
        ("GUI:OptionsGroupReflectionsClarity", [
            ("check", "CheckWaterReflectionEnabled"),
            setting("LabelWaterReflection", "ComboBoxWaterReflection"),
            setting("LabelWaterReflectionDetail", "ComboBoxWaterReflectionDetail"),
            ("check", "CheckUnderwaterClarity"),
            setting("LabelWaterRefractionQuality", "ComboBoxWaterRefractionQuality")])]),

    ("PageAudio", [
        ("GUI:OptionsGroupVolume", [
            setting("LabelMasterVolume", "SliderMasterVolume", "ValueMasterVolume"),
            setting("SFXVolumeLabel", "SliderSFXVolume", "ValueSFXVolume"),
            setting("VoiceVolumeLabel", "SliderVoiceVolume", "ValueVoiceVolume"),
            setting("LabelAmbientVolume", "SliderAmbientVolume", "ValueAmbientVolume")]),
        ("GUI:OptionsGroupMusic", [
            setting("MusicVolumeLabel", "SliderMusicVolume", "ValueMusicVolume"),
            ("check", "CheckDynamicMusic")]),
        ("GUI:OptionsGroupOutput", [
            setting("LabelAudioDevice", "ComboBoxAudioDevice"),
            setting("LabelSpeakerType", "ComboBoxSpeakerType"),
            ("check", "CheckMuteInBackground"),
            ("check", "CheckLegacySound")])]),

    ("PageControls", [
        ("GUI:OptionsGroupCamera", [
            setting("ScrollSpeedLabel", "SliderScrollSpeed", "ValueScrollSpeed"),
            setting("LabelZoomSpeed", "SliderZoomSpeed", "ValueZoomSpeed"),
            ("check", "CheckIsometricCamera"),
            ("check", "CheckZoomToCursor"),
            ("check", "CheckStartAtMaxZoom"),
            ("check", "CheckSnapCamera45"),
            ("check", "CheckEdgeScrollWindowed"),
            ("check", "CheckCameraShake")]),
        ("GUI:OptionsGroupOrders", [
            setting("LabelDragTolerance", "SliderDragTolerance", "ValueDragTolerance"),
            ("check", "CheckAlternateMouse"),
            ("check", "Retaliation"),
            ("check", "CheckDoubleClickAttackMove"),
            ("check", "CheckFormationDrag"),
            ("check", "CheckBoxDrawAnchor"),
            ("check", "CheckBoxMoveAnchor")]),
        ("GUI:OptionsGroupPlacement", [
            ("check", "CheckGridBuild"),
            ("check", "CheckSnapBuild45"),
            ("check", "CheckSnapBuildNeighbour"),
            ("check", "CheckNudgeBuild"),
            ("check", "CheckBuildWithoutWorker")]),
        ("GUI:OptionsGroupInput", [
            ("check", "CheckChromaLighting")])]),

    ("PageInterface", [
        ("GUI:OptionsGroupHud", [
            setting("LabelHudPlacement", "ComboBoxHudPlacement"),
            setting("LabelHudWidth", "ComboBoxHudWidth"),
            setting("LabelHudScale", "SliderHudScale", "ValueHudScale"),
            setting("LabelHudAccent", "ComboBoxHudAccent")]),
        ("GUI:OptionsGroupMenus", [("check", "CheckUseOriginalMainMenu")]),
        ("GUI:OptionsGroupBattlefield", [
            setting("LabelHealthBars", "ComboBoxHealthBars"),
            setting("LabelHealthBarColors", "ComboBoxHealthBarColors"),
            setting("LabelPlayerColors", "ComboBoxPlayerColors"),
            setting("LabelSelectionOutlines", "ComboBoxSelectionOutlines"),
            ("check", "CheckOrderLines"),
            ("check", "CheckAircraftAltitudeLine"),
            ("check", "CheckEmptyBuildingPips")]),
        # after the battlefield: a combo row is taller than the box it replaced, and the first column
        # ran past the page with it there
        ("GUI:OptionsGroupSpeed", [
            setting("LabelGameSpeedMissions", "ComboGameSpeedMissions")]),
        ("GUI:OptionsGroupLanguage", [
            setting("LabelLanguage", "ComboBoxLanguage")]),
        ("GUI:OptionsGroupReplays", [
            ("check", "CheckBoxSaveCamera"),
            ("check", "CheckBoxUseCamera")])]),

    ("PageNetwork", [
        ("GUI:OptionsGroupAddresses", [
            setting("StaticTextOnlineIpAddresses", "ComboBoxOnlineIP"),
            setting("StaticTextLANIpAddresses", "ComboBoxIP")]),
        ("GUI:OptionsGroupFirewall", [
            setting("StaticTextFirewallPortOverride", "TextEntryFirewallPortOverride"),
            ("button", "ButtonFirewallRefresh"),
            ("check", "CheckSendDelay")]),
        ("GUI:OptionsGroupProxy", [
            setting("StaticTextHTTPProxy", "TextEntryHTTPProxy")])]),
]

# New controls that fit an existing group use its remaining space. Crowded historical pages
# keep their first-page placement and put additions on an ordinary second native page.
dict(GROUP_LAYOUT)["PageAudio"][1][1].append(("check", "CheckIncomeSound"))
MORE_GROUP_LAYOUT = [
    ("PageGraphicsMore", [
        ("GUI:OptionsGroupDetail", [setting("LabelModelDetail", "ComboBoxModelDetail"),
                                   ("check", "CheckUseHardwareRayTracing")]),
        ("GUI:OptionsGroupLighting", [setting("LabelSunShafts", "ComboBoxSunShafts")]),
        ("GUI:OptionsGroupHDArtwork", [("check", "CheckHDPortraits")])]),
    ("PageControlsMore", [
        ("GUI:OptionsGroupCamera", [("check", "CheckIdleWorkerCamera")])]),
    ("PageInterfaceMore", [
        ("GUI:OptionsGroupHud", [("check", "CheckGridKeys"), ("check", "CheckAllyViews"),
                                setting("LabelIncomeReadout", "ComboBoxIncomeReadout"),
                                setting("LabelMinimapSize", "SliderMinimapSize", "ValueMinimapSize"),
                                setting("LabelHotkeyScheme", "ComboBoxHotkeyScheme"),
                                ("check", "CheckNetBox")]),
        ("GUI:OptionsGroupBattlefield", [("check", "CheckHitFlash"), ("check", "CheckDamageNumbers"),
                                        setting("LabelRallyPointStyle", "ComboBoxRallyPointStyle")]),
        ("GUI:OptionsGroupMenus", [("check", "CheckSkipIntro"), ("check", "CheckSkipCutscenes")])]),
]
MORE_BUTTON = (604, 66, 156, 28)


def item_height(item):
    if item == ("button", "ButtonShaderCache"):
        return ROW_HEIGHT  # last row, no gap below it
    if item[0] == "note":
        return note_height(item[1]) + 4
    return {"setting": SETTING_PITCH, "inline": ROW_HEIGHT + 4, "check": CHECK_PITCH, "button": BUTTON_PITCH}[item[0]]


def group_height(group):
    return HEADING_PITCH + sum(item_height(item) for item in group[1])


def flow(groups):
    """Groups into columns, in order: one a column while they fit three, otherwise the split into
    three runs whose tallest column is shortest.  A group never breaks across two columns."""
    if len(groups) <= len(COLUMNS):
        return [[group] for group in groups]
    best = None
    for first in range(1, len(groups) - 1):
        for second in range(first + 1, len(groups)):
            columns = [groups[:first], groups[first:second], groups[second:]]
            tallest = max(sum(group_height(g) for g in column) + GROUP_GAP * (len(column) - 1)
                          for column in columns)
            if best is None or tallest < best[0]:
                best = (tallest, columns)
    return best[1]


# EA controls that ship hidden and stay hidden, parked on a page rather than off the panel
#   (page, name, column, top)
HIDDEN_PARKED = [
    ("PageDisplay",  "AntiAliasingLabel",    2, CONTENT_TOP),
    ("PageDisplay",  "ComboBoxAntiAliasing", 2, CONTENT_TOP + ROW_HEIGHT),
    ("PageGraphics", "CheckUnlockFPS",       0, CONTENT_TOP + 3 * SETTING_PITCH),
]

# Retail retained these controls directly on OptionsMenuParentOld. LanguageFilter is still
# initialized and saved by OptionsMenu.cpp despite being hidden. The three old quality radios
# are inert but remain named for layout compatibility. Never discard old-parent widgets merely
# because they are absent from the option catalog.
LEGACY_HIDDEN = [
    ("RadioHigh", "RADIOBUTTON", (135, 183, 144, 32), "GUI:High"),
    ("RadioMedium", "RADIOBUTTON", (135, 215, 144, 32), "GUI:Medium"),
    ("RadioLow", "RADIOBUTTON", (135, 247, 144, 32), "GUI:Low"),
    ("CheckLanguageFilter", "CHECKBOX", (723, 155, 212, 36), "GUI:LanguageFilter"),
]


def legacy_hidden_control(controls, name, kind, rect, text):
    source = controls.get(name)
    if source is None:
        # Retail and shipped tabbed layouts already contain these windows. For other inputs,
        # use the tracked WND as the single source of native art, never a Python copy of it.
        try:
            source = wndlayout.load(LAYOUT).find(name)
        except OSError as error:
            raise ValueError("input lacks legacy widget %s and canonical layout %s is unavailable" % (name, LAYOUT)) from error
        if source is None:
            raise ValueError("input and canonical layout %s both lack legacy widget %s; restore the canonical WND" % (LAYOUT, name))
    if source.prop("WINDOWTYPE") != "WINDOWTYPE = %s;" % kind:
        raise ValueError("legacy widget %s must retain its native %s type" % (name, kind))
    control = clone(source, "OptionsMenu.wnd:" + name)
    control.children = []
    control.rect = tuple(control.rect[:4]) + (800, 600)
    control.place(*rect)
    control.put_prop("TEXT", '"%s"' % text)
    set_hidden(control, True)
    return control


def _named(name):
    return "OptionsMenu.wnd:%s" % name


def detach(parent, name):
    """Take one child out of parent's list and return it."""
    for i, child in enumerate(parent.children):
        if (child.name or "").split(":")[-1] == name:
            return parent.children.pop(i)
    raise KeyError(name)


def short(window):
    return (window.name or "").split(":")[-1]


def statement_end(props, start):
    end = start
    while ";" not in props[end]:
        end += 1
    return end


def drop_prop(window, key):
    """Take a statement out of a window, if it has one."""
    start = window.prop_index(key)
    if start >= 0:
        del window.props[start:statement_end(window.props, start) + 1]


def restyle(window, template, keys=("FONT", "HEADERTEMPLATE", "TEXTCOLOR")):
    """Give a control the lettering of the template.  The popup's check boxes were 10 point and the
    page's 14, and the network labels were 10 point beside 14 point labels on every other page; a
    column of settings in two type sizes does not read as one column."""
    for key in keys:
        source, target = template.prop_index(key), window.prop_index(key)
        if source < 0 or target < 0:
            continue
        lines = template.props[source:statement_end(template.props, source) + 1]
        moved = [window.indent + line[len(template.indent):] if line.startswith(template.indent)
                 else line for line in lines]
        window.props[target:statement_end(window.props, target) + 1] = moved


def make_page(video_parent, name):
    """An empty container the size of the page area.

    Cloned from VideoParent for one property: SYSTEMCALLBACK is PassMessagesToParentSystem, without
    which a click on anything inside the page stops at the page and never reaches OptionsMenuSystem.
    SEE_THRU then keeps it from drawing over the panel art behind it."""
    page = clone(video_parent, _named(name))
    page.children = []
    page.place(PAGE[0], PAGE[1], PAGE[2], PAGE[3])
    page.set_prop("STATUS", "ENABLED+NOFOCUS+SEE_THRU")
    return page


def make_tab(button_template, name, text, index):
    """The tabs share the inner width; the last takes the pixels the division leaves over, so the
    strip ends exactly where the pages and the buttons end."""
    width = (INNER_WIDTH - (len(TABS) - 1) * TAB_GAP) // len(TABS)
    left = INNER_LEFT + index * (width + TAB_GAP)
    if index == len(TABS) - 1:
        width = INNER_LEFT + INNER_WIDTH - left
    tab = clone(button_template, _named(name))
    tab.place(left, TAB_TOP, width, TAB_HEIGHT)
    tab.put_prop("TEXT", '"%s"' % text)
    # the Defaults button's tooltip came along with the clone and said "reset" over every tab
    drop_prop(tab, "TOOLTIPTEXT")
    tab.set_prop("TEXTCOLOR", TAB_CAPTION_COLOR)
    return tab


def make_readout(label_template, name):
    readout = clone(label_template, _named(name))
    readout.children = []
    drop_prop(readout, "TEXT")
    drop_prop(readout, "TOOLTIPTEXT")
    readout.put_prop("STATICTEXTDATA", "CENTERED: 0")
    return readout


def make_note(label_template, name):
    """A readout in the combo boxes' 10 point lettering and a quieter grey, tall enough to wrap."""
    note = make_readout(label_template, name)
    note.set_prop("FONT", NOTE_FONT)
    note.set_prop("HEADERTEMPLATE", '"LabelRegular"')
    note.set_prop("TEXTCOLOR", NOTE_COLOR)
    return note


def setting_of(name):
    """The setting a control belongs to, which is its name without the kind in front.  A label and
    the combo box under it are two controls for one setting and share one tooltip string."""
    for prefix in ("ComboBox", "Combo", "Slider", "Check", "Label"):
        if name.startswith(prefix):
            return name[len(prefix):]
    return name


def make_control(template, name, text, left, top, width, height):
    control = clone(template, _named(name))
    control.children = []
    control.place(left, top, width, height)
    if text is not None:
        control.put_prop("TEXT", '"%s"' % text)
    stem = setting_of(name)
    tooltip = "TOOLTIP:" + stem
    if tooltip not in read_strings() and "OPTIONTIP:" + stem in read_strings():
        tooltip = "OPTIONTIP:" + stem
    control.put_prop("TOOLTIPTEXT", '"%s"' % tooltip)
    # a label wide enough to read is a label that starts at the left, not one centred in 230 pixels
    if control.prop("STATICTEXTDATA") is not None:
        control.set_prop("STATICTEXTDATA", "CENTERED: 0")
    return control


def drawn_text(window):
    """The TEXT a window draws, or None.  Used to reach the controls EA left unnamed."""
    statement = window.prop("TEXT")
    if statement is None:
        return None
    match = re.search(r'"([^"]*)"', statement)
    return match.group(1) if match else None


def drop_by_text(root, texts):
    """Delete every window drawing one of these strings, wherever it sits."""
    wanted = set(texts)
    for node in list(root.walk()):
        node.children = [child for child in node.children
                         if drawn_text(child) not in wanted]


def make_heading(templates, name, key):
    """A group's heading: a label in the buttons' lettering and the heading green."""
    heading = clone(templates[LABEL], _named(name))
    heading.children = []
    heading.put_prop("TEXT", '"%s"' % key)
    drop_prop(heading, "TOOLTIPTEXT")
    restyle(heading, templates["ButtonDefaults"], keys=("FONT", "HEADERTEMPLATE"))
    heading.set_prop("TEXTCOLOR", GROUP_HEADING_COLOR)
    heading.put_prop("STATICTEXTDATA", "CENTERED: 0")
    return heading


def make_list(templates, spec, columns):
    """A scrolling list cloned from the LAN lobby's chat, which takes the focus so the arrow keys
    walk it, and keeps no more rows than it is given."""
    name, left, top, width, height = spec
    listbox = clone(templates[HOTKEY_LIST_SOURCE], _named(name))
    # the lobby room is laid out at 1920x1080 now, and this page is 800x600
    listbox.rect = (left, top, left + width, top + height, 800, 600)
    listbox.set_prop("STATUS", "ENABLED")
    widths = "".join("COLUMNSWIDTH: %d, " % share for share in columns)
    listbox.set_prop("LISTBOXDATA", "LENGTH: 300, AUTOSCROLL: 0, SCROLLIFATEND: 0, AUTOPURGE: 0, SCROLLBAR: 1, "
                     "MULTISELECT: 0, COLUMNS: %d, %sFORCESELECT: 0" % (len(columns), widths))
    return listbox


def build_mods_page(page, templates):
    for name, key, x, top, width in (("Library", "ModsLibrary", 40, HEADING_TOP, 366),
                                     ("Priority", "ModsPriority", 426, HEADING_TOP, 180),
                                     ("Water", "ModsWater", 426, 230, 180),
                                     ("Clouds", "ModsClouds", 426, 304, 180),
                                     ("BloomBox", "ModsBloomBox", 426, 378, 180)):
        heading = make_heading(templates, "GroupHeadingMods" + name, "GUI:" + key)
        heading.place(x - TEXT_NUDGE, top, width, ROW_HEIGHT)
        page.children.append(heading)
    page.children.append(make_list(templates, ("ListboxMods", 40, 174, 366, 70), (65, 35)))
    for name, top, help_key in (("Priority", 174, None), ("Water", 230, "ModsWaterHelp"),
                                ("Clouds", 304, "ModsCloudHelp"), ("BloomBox", 378, "ModsBloomBoxHelp")):
        combo = clone(templates[COMBO], _named("ComboBoxMod" + name))
        left = 426 if name == "Priority" else 606
        combo.place(left, top, 760 - left, 24)
        if help_key:
            combo.put_prop("TOOLTIPTEXT", '"GUI:%s"' % help_key)
        else:
            drop_prop(combo, "TOOLTIPTEXT")
        combo.set_prop("COMBOBOXDATA", "ISEDITABLE: 0, MAXCHARS: 64, MAXDISPLAY: 2, ASCIIONLY: 0, LETTERSANDNUMBERS: 0")
        page.children.append(combo)
    for name, top in (("ModsWaterSummary", 254), ("ModsCloudSummary", 328), ("ModsBloomBoxSummary", 402)):
        summary = make_readout(templates[LABEL], name)
        summary.set_prop("FONT", NOTE_FONT)
        summary.set_prop("HEADERTEMPLATE", '"LabelRegular"')
        summary.place(426, top, 334, 18)
        page.children.append(summary)
    for name, rect in (("ModsOrder", (426, 198, 334, 32)), ("ModsWaterHelp", (426, 272, 334, 32)),
                       ("ModsCloudHelp", (426, 346, 334, 32)),
                       ("ModsStatus", (38, 426, 722, 36))):
        note = make_note(templates[LABEL], name)
        note.place(*rect)
        page.children.append(note)
    # Profile deletion replaces both update options during removal.
    for name, left in (("Erase", 40), ("Update", 40), ("Patch", 236)):
        check = clone(templates[CHECK], _named("CheckMod" + name))
        check.children = []
        check.put_prop("TEXT", '"GUI:Mods%s"' % name)
        drop_prop(check, "TOOLTIPTEXT")
        check.place(left, 306, 366 if name == "Erase" else 170, 26)
        set_hidden(check, name == "Erase")
        page.children.append(check)
    # Package choices share the effects pane; runtime switches their visibility.
    # Keep all list capacities within the gadget's signed 16-bit row limit.
    def mod_button(name, text, x, y, width, height=24, hidden=True):
        button = clone(templates["ButtonFirewallRefresh"], _named("ButtonMod" + name))
        button.children = []
        button.place(x, y, width, height)
        button.put_prop("TEXT", '"GUI:Mods%s"' % text)
        drop_prop(button, "TOOLTIPTEXT")
        restyle(button, templates["ButtonDefaults"])
        if height == 24:
            button.set_prop("FONT", 'NAME: "Arial", SIZE: 10, BOLD: 0')
        set_hidden(button, hidden)
        page.children.append(button)

    entry_source = wndlayout.load(LAYOUT).find("TextEntryFirewallPortOverride")
    for name, x, y, width, hidden in (("Name", 40, 248, 366, False), ("Exclude", 426, 270, 334, True)):
        entry = clone(entry_source, _named("TextEntryMod" + name))
        entry.place(x, y, width, 24)
        entry.put_prop("TEXT", '""')
        drop_prop(entry, "TOOLTIPTEXT")
        entry.set_prop("TEXTENTRYDATA", "MAXLEN: %d, SECRETTEXT: 0, NUMERICALONLY: 0, ALPHANUMERICALONLY: 0, ASCIIONLY: 0" % (96 if name == "Name" else 240))
        set_hidden(entry, hidden)
        page.children.append(entry)
    for name, x, width in (("Rename", 40, 116), ("Clone", 164, 116), ("History", 288, 118)):
        mod_button(name, name, x, 276, width, 28, False)
    for left, right, y in (("Import", "Folder", 334), ("Move", "Remove", 366),
                           ("RestoreDeleted", "Reclaim", 398)):
        mod_button(left, left, 40, y, 188, 28, False)
        mod_button(right, right, 236, y, 170, 28, False)
    mod_button("Cancel", "Cancel", 236, 398, 170, 28)
    mod_button("Packages", "Packages", 620, 146, 140, 26, False)
    parent = clone(templates[COMBO], _named("ComboBoxModParent"))
    parent.place(426, 174, 334, 24)
    drop_prop(parent, "TOOLTIPTEXT")
    parent.set_prop("COMBOBOXDATA", "ISEDITABLE: 0, MAXCHARS: 96, MAXDISPLAY: 8, ASCIIONLY: 0, LETTERSANDNUMBERS: 0")
    set_hidden(parent, True)
    page.children.append(parent)
    # Review actions stay beside the list, away from the opening buttons.
    affected = make_heading(templates, "GroupHeadingModsAffected", "GUI:ModsAffected")
    affected.place(426 - TEXT_NUDGE, HEADING_TOP, 334, ROW_HEIGHT)
    retained = make_note(templates[LABEL], "ModsRetainedVersions")
    retained.put_prop("TEXT", '"GUI:ModsRetainedVersions"')
    retained.place(426, 336, 334, 56)
    for control in (affected, retained):
        set_hidden(control, True)
        page.children.append(control)
    mod_button("Confirm", "Confirm", 426, 396, 164, 30)
    mod_button("Keep", "Keep", 596, 396, 164, 30)
    for name, y, height in (("Parents", 200, 42), ("Sources", 348, 40), ("Affected", 174, 158)):
        control = make_list(templates, ("ListboxMod"+name, 426, y, 334, height), (100,))
        set_hidden(control, True)
        page.children.append(control)
    for name, text, x, y, width in (
        ("ParentAdd", "ParentAdd", 426, 244, 79), ("ParentRemove", "ParentRemove", 511, 244, 79),
        ("ParentUp", "ParentUp", 596, 244, 79), ("ParentDown", "ParentDown", 681, 244, 79),
        ("Exclude", "Exclude", 426, 296, 334),
        ("Preview", "Preview", 426, 322, 164), ("ApplyRules", "ApplyRules", 596, 322, 164),
        ("SourcePrevious", "SourcePrevious", 426, 390, 164), ("SourceNext", "SourceNext", 596, 390, 164)):
        mod_button(name, text, x, y, width)


def build_hotkeys_page(page, templates):
    for index, (key, left) in enumerate(HOTKEY_HEADINGS):
        heading = make_heading(templates, "GroupHeadingHotkeys%d" % index, key)
        heading.place(left - TEXT_NUDGE, HEADING_TOP, 344, ROW_HEIGHT)
        page.children.append(heading)
    page.children.append(make_list(templates, HOTKEY_COMMANDS, HOTKEY_COMMAND_COLUMNS))
    for name, left, top, width, height in (HOTKEY_FACTION, HOTKEY_OBJECT):
        combo = clone(templates[COMBO], _named(name))
        combo.place(left, top, width, height)
        drop_prop(combo, "TOOLTIPTEXT")
        combo.set_prop("COMBOBOXDATA", "ISEDITABLE: 0, MAXCHARS: 64, MAXDISPLAY: 12, ASCIIONLY: 0, LETTERSANDNUMBERS: 0")
        page.children.append(combo)
    page.children.append(make_list(templates, HOTKEY_BUTTONS, HOTKEY_BUTTON_COLUMNS))
    name, left, top, width, height = HOTKEY_NOTE
    note = make_note(templates[LABEL], name)
    note.place(left, top, width, height)
    page.children.append(note)
    for name, key, left in HOTKEY_BUTTON_ROW:
        button = clone(templates["ButtonFirewallRefresh"], _named(name))
        button.children = []
        button.place(left, HOTKEY_BUTTON_TOP, HOTKEY_BUTTON_WIDTH, ROW_HEIGHT)
        button.put_prop("TEXT", '"%s"' % key)
        button.put_prop("TOOLTIPTEXT", '"TOOLTIP:%s"' % name[len("Button"):])
        restyle(button, templates["ButtonDefaults"])
        page.children.append(button)


def build_footer(layout):
    """Keep the native Defaults, Back and Accept footer on every page."""
    layout.find("ButtonDefaults").place(INNER_LEFT, BUTTON_TOP, BUTTON_WIDTH, BUTTON_HEIGHT)
    layout.find("ButtonBack").place(INNER_LEFT + INNER_WIDTH - 2 * BUTTON_WIDTH - 16,
                                     BUTTON_TOP, BUTTON_WIDTH, BUTTON_HEIGHT)
    layout.find("ButtonAccept").place(INNER_LEFT + INNER_WIDTH - BUTTON_WIDTH,
                                       BUTTON_TOP, BUTTON_WIDTH, BUTTON_HEIGHT)


def set_hidden(window, hidden):
    flags = re.sub(r"^STATUS\s*=\s*|;\s*$", "", window.prop("STATUS") or "STATUS = ENABLED;").split("+")
    flags = [flag.strip() for flag in flags if flag.strip() and flag.strip() != "HIDDEN"]
    if hidden:
        flags.append("HIDDEN")
    window.put_prop("STATUS", "+".join(flags))


def build(layout):
    old = layout.find("OptionsMenuParentOld")
    # Flatten both the old rail's Row/Fader wrappers and native pages. Generated decoration
    # never becomes a control source, which makes subsequent generations byte-identical.
    generated = ("Page", "Tab", "Row", "Fader", "Head", "GroupHeading", "ButtonMore",
                 "ButtonLook", "OptionsPane", "HotkeyPicked")
    controls = {short(node): node for node in old.walk()
                if short(node) and not short(node).startswith(generated)}
    for text, name in NAME_THE_UNNAMED:
        source = next((node for node in old.walk() if drawn_text(node) == text and not short(node)), None)
        if source is not None:
            source.name = _named(name)
            controls[name] = source
    templates = {name: clone(controls[name]) for name in
                 (CHECK, LABEL, COMBO, SLIDER, "ButtonDefaults", "ButtonFirewallRefresh")}
    for template in templates.values():
        set_hidden(template, False)
    page_source = next((node for node in old.walk() if short(node) in ("VideoParent", "PageDisplay", "PageSystem")), None)
    if page_source is None:
        raise KeyError("no page container template")
    templates["VideoParent"] = clone(page_source)
    templates[HOTKEY_LIST_SOURCE] = wndlayout.load(LAN_LAYOUT).find(HOTKEY_LIST_SOURCE)
    # Every generated window is explicitly authored at the original native resolution, even
    # when the input came from the later 1920x1080 sidebar layout.
    for node in layout.root.walk():
        node.rect = tuple(node.rect[:4]) + (800, 600)
    for template in templates.values():
        template.rect = tuple(template.rect[:4]) + (800, 600)
    for template, name, text in NEW_CONTROLS:
        if name not in controls:
            controls[name] = make_control(templates[template], name, text, 0, 0, 1, 1)
        elif text:
            controls[name].put_prop("TEXT", '"%s"' % text)
    for name in READOUTS:
        controls[name] = make_readout(templates[LABEL], name)
    for name, _key, _count in NOTES:
        controls[name] = make_note(templates[LABEL], name)
    for name, low, high in SLIDER_RANGES:
        controls[name].put_prop("SLIDERDATA", "MINVALUE: %d, MAXVALUE: %d" % (low, high))
    for name, key in TEXT_OVERRIDES + [("ButtonBack", "GUI:OptionsCancel")]:
        controls[name].put_prop("TEXT", '"%s"' % key)
    for name, tooltip in EA_PARKED:
        controls[name].put_prop("TOOLTIPTEXT", '"%s"' % tooltip)
    old.children = [controls[name] for name in
                    ("LabelTitle", "Line", "LabelVersion", "ButtonDefaults", "ButtonBack", "ButtonAccept")]
    old.children.extend(legacy_hidden_control(controls, *spec) for spec in LEGACY_HIDDEN)
    pages = {name: make_page(templates["VideoParent"], name)
             for name in [p for p, _t, _s in TABS] + [p for p, _g in MORE_GROUP_LAYOUT]}

    def put(page_name, name, left, top, width, height, template=None, hidden=False):
        control = controls.pop(name)
        control.children = []
        control.place(left, top, width, height)
        if template is not None:
            restyle(control, templates[template])
        if template == LABEL:
            control.put_prop("STATICTEXTDATA", "CENTERED: 0")
        set_hidden(control, hidden)
        pages[page_name].children.append(control)

    for page_name, groups in GROUP_LAYOUT + MORE_GROUP_LAYOUT:
        index = 0
        for column, stack in enumerate(flow(groups)):
            left, heading_top = COLUMNS[column], HEADING_TOP
            for heading_key, items in stack:
                name = "GroupHeading%s%d" % (page_name[4:], index)
                index += 1
                heading = make_heading(templates, name, heading_key)
                heading.place(left - TEXT_NUDGE, heading_top, COLUMN_WIDTH, ROW_HEIGHT)
                pages[page_name].children.append(heading)
                top = heading_top + HEADING_PITCH - (4 if page_name == "PageInterface" and heading_key == "GUI:OptionsGroupMenus" else 0)
                # Four dropdowns and three checkboxes fit the Interface column with
                # four pixels less space after each row. Keep the full hit areas.
                compact = page_name == "PageInterface" and heading_key == "GUI:OptionsGroupBattlefield"
                # Keep the check boxes and hit areas inside the page even in
                # the fourteen-row Battlefield column. The glyph itself is 18px.
                pitch = CHECK_PITCH
                checks = sum(item[0] == "check" for item in items)
                if len(stack) == 1 and checks and all(item[0] in ("check", "inline") for item in items):
                    bottom = PAGE[1] + PAGE[3] - sum(item_height(item) for item in items if item[0] == "inline")
                    top = max(heading_top + ROW_HEIGHT, min(top, bottom - checks * ROW_HEIGHT))
                    pitch = max(20, min(CHECK_PITCH, (bottom - top) // checks))
                for item in items:
                    kind = item[0]
                    if kind == "setting":
                        _, label, control, readout = item
                        put(page_name, label, left - TEXT_NUDGE, top, COLUMN_WIDTH, ROW_HEIGHT, LABEL)
                        if readout:
                            put(page_name, readout, left + READOUT_LEFT - TEXT_NUDGE, top + ROW_HEIGHT,
                                READOUT_WIDTH, ROW_HEIGHT, LABEL)
                        put(page_name, control, left, top + ROW_HEIGHT,
                            READOUT_LEFT - 8 if readout else COLUMN_WIDTH, ROW_HEIGHT)
                    elif kind == "inline":
                        put(page_name, item[1], left - TEXT_NUDGE, top, INLINE_LABEL_WIDTH, ROW_HEIGHT, LABEL)
                        put(page_name, item[2], left + INLINE_LABEL_WIDTH, top, COLUMN_WIDTH - INLINE_LABEL_WIDTH, ROW_HEIGHT)
                    elif kind == "check":
                        put(page_name, item[1], left, top, COLUMN_WIDTH, min(pitch, ROW_HEIGHT), CHECK)
                    elif kind == "note":
                        put(page_name, item[1], left - TEXT_NUDGE, top, COLUMN_WIDTH, note_height(item[1]))
                    elif kind == "button":
                        put(page_name, item[1], left, top, 160, ROW_HEIGHT, "ButtonDefaults")
                    top += pitch if kind == "check" else item_height(item)
                    if compact:
                        top -= 4
                if top > PAGE[1] + PAGE[3]:
                    raise ValueError("%s column %d exceeds the page: %d" % (page_name, column, top))
                heading_top = top + (0 if page_name == "PageInterface" and heading_key == "GUI:OptionsGroupHud" else GROUP_GAP)
    for page_name, name, column, top in HIDDEN_PARKED:
        put(page_name, name, COLUMNS[column], top, COLUMN_WIDTH, ROW_HEIGHT, hidden=True)
    build_hotkeys_page(pages["PageHotkeys"], templates)
    build_mods_page(pages["PageMods"], templates)
    # Only generated/deprecated controls may remain. Missing a modern control is an error,
    # rather than silently discarding it when the menu is regenerated.
    retired = {"LabelHudLayout", "ComboBoxHudLayout", "CheckMapAwareWaveHeading",
               "LabelTextureFiltering", "ComboBoxTextureFiltering", "LabelReflections", "ComboBoxReflections",
               "CheckHDTextures", "CheckDetailedModels"}
    placed = {short(node) for page in pages.values() for node in page.walk()}
    for row in read_catalog():
        name = row["widget"]
        if name and name not in placed and name not in retired:
            raise KeyError("catalog control has no place: %s" % name)
    layout.root.rect = (0, 0, 799, 599, 800, 600)
    layout.find("OptionsMenuParent").place(*PANEL)
    old.place(*PANEL)
    layout.find("LabelTitle").place(*TITLE)
    layout.find("Line").place(*RULE)
    layout.find("LabelVersion").place(*VERSION)
    layout.find("LabelVersion").put_prop("STATICTEXTDATA", "CENTERED: 1")
    build_footer(layout)
    for index, (_page, name, text) in enumerate(TABS):
        old.children.append(make_tab(templates["ButtonDefaults"], name, text, index))
    old.children.extend(pages.values())
    for more_name, _groups in MORE_GROUP_LAYOUT:
        suffix = more_name[len("Page"):-len("More")]
        button = clone(templates["ButtonDefaults"], _named("ButtonMore" + suffix))
        button.children = []
        button.place(*MORE_BUTTON)
        button.put_prop("TEXT", '"GUI:OptionsMore"')
        drop_prop(button, "TOOLTIPTEXT")
        old.children.append(button)
    return layout


def build_linux(layout):
    return build(layout)


# ---------------------------------------------------------------------------
# selfcheck: the three files have to agree
#
# TheOptionCatalog names a widget, the layout has to carry a control with that name, and both the
# label and the tooltip have to be in Patch.str or the screen draws a row of raw key names.  Nothing
# at build time notices any of that - a typo in a widget name just means the control is silently
# never filled in - so it is checked here, against the tracked files.
# ---------------------------------------------------------------------------

_HERE = os.path.dirname(os.path.abspath(__file__))
_CODE = os.path.dirname(_HERE)

CATALOG = os.path.join(_CODE, "GameEngine", "Source", "Common", "OptionsCatalog.cpp")
STRINGS = os.path.join(_CODE, "Data", "Patch.str")
LAYOUT = os.path.join(_CODE, "Data", "Window", "Menus", "OptionsMenuClassic.wnd")
LAN_LAYOUT = os.path.join(_CODE, "Data", "Window", "Menus", "LanGameOptionsMenu.wnd")
INCLUDE = os.path.join(_CODE, "GameEngine", "Include")

_ROW = re.compile(
    r'\{\s*"(?P<ini>[^"]+)",\s*'
    r'(?:OPT_WND\(\s*"(?P<widget>[^"]+)"\s*\)|"")\s*,\s*'
    r'"(?P<label>[^"]*)",\s*'
    r'(?P<kind>OPTION_\w+),\s*APPLY_\w+,\s*(?P<lo>[^,]+?),\s*(?P<hi>[^,]+?),')


def read_catalog():
    with open(CATALOG, "rb") as fp:
        text = fp.read().decode("latin-1")
    return [match.groupdict() for match in _ROW.finditer(text)]


# a row of TheGraphicsQualityTable: the control, its cost and its value at every step of the slider
_QUALITY_ROW = re.compile(r'\{\s*"(?P<control>\w+)",\s*(?P<cost>-?[\d.]+)f?,\s*\{(?P<values>[^}]*)\}\s*\}')


def read_quality_table():
    with open(CATALOG, "rb") as fp:
        text = fp.read().decode("latin-1")
    table = text[text.index("TheGraphicsQualityTable[] ="):]
    table = table[:table.index("};")]
    return [(match.group("control"), [bound(value) for value in match.group("values").split(",")])
            for match in _QUALITY_ROW.finditer(table)]


def bound(text):
    """A catalog bound or preset value can be a number, an enum, or an enum count minus one."""
    text = text.strip()
    match = re.fullmatch(r"([A-Z][A-Z0-9_]*)(\s*-\s*1)?", text)
    if not match:
        return int(text)
    value = enum_count(match.group(1))
    if value is None:
        raise ValueError("unknown option constant: %s" % text)
    return value - 1 if match.group(2) else value


def read_strings():
    """The keys defined in Patch.str.  A key is a line of its own, the value is the quoted line
    under it, and '//' is the only comment GameText.cpp's parseStringFile knows."""
    keys = set()
    with open(STRINGS, "rb") as fp:
        for line in fp.read().decode("latin-1").splitlines():
            line = line.strip()
            if line and not line.startswith("//") and not line.startswith('"') and line != "END":
                keys.add(line)
    return keys


def graphics_text_problems():
    """Check both tooltip formats in the English patch and the translated menus."""
    data = Path(STRINGS).parent
    entries = re.compile(r'^([\w:]+)[ \t]*\n[ \t]*"(.*)"', re.MULTILINE)
    obsolete = re.compile(r'Direct\s*3D|DirectX|\b(?:D3D|DX)\s*(?:9|11)\b|SDL GPU', re.I)
    required = ("GUI:FloodPhysics", "TOOLTIP:FloodPhysics", "OPTIONTIP:FloodPhysics",
                "GUI:RenderScale", "GUI:RenderScaleNote0", "TOOLTIP:RenderScale",
                "TOOLTIP:Bloom", "TOOLTIP:ShadowQuality", "TOOLTIP:SunShafts",
                "TOOLTIP:GroundFoliage", "TOOLTIP:EnhancedGrass", "TOOLTIP:InteractiveVegetation", "TOOLTIP:EnhancedTrees", "TOOLTIP:LeafLightingMotion", "TOOLTIP:UseHardwareRayTracing",
                "ERROR:VulkanFailurePrompt", "ERROR:VulkanFailureMessage")
    for path in [Path(STRINGS), *sorted(data.glob("*/Generals.str"))]:
        name = path.relative_to(data)
        strings = dict(entries.findall(path.read_text(encoding="utf-8-sig")))
        for key in required:
            if not strings.get(key):
                yield f"{name} is missing {key}"
        for key, text in strings.items():
            if key.startswith(("TOOLTIP:", "OPTIONTIP:", "GUI:OptionsNeed", "GUI:OptionsReason")):
                if obsolete.search(text) or key == "TOOLTIP:SunShaftsLinux":
                    yield f"{name} has obsolete renderer guidance in {key}"


def enum_count(name):
    """The value of an enum constant like WINDOW_MODE_COUNT, out of whichever header declares it:
    WINDOW_MODE_COUNT = 3, or the last of a list with no values, enum { HUD_LAYOUT_CLASSIC, ..., HUD_LAYOUT_COUNT }."""
    pattern = re.compile(r"\b%s\s*=\s*(\d+)" % re.escape(name))
    listed = re.compile(r"\benum\s*\{([^{}=]*?)\b%s\s*[,}]" % re.escape(name))
    for root, _dirs, files in os.walk(INCLUDE):
        for filename in files:
            if not filename.endswith(".h"):
                continue
            with open(os.path.join(root, filename), "rb") as fp:
                text = fp.read().decode("latin-1")
            match = pattern.search(text)
            if match:
                return int(match.group(1))
            match = listed.search(text)
            if match:
                return len([entry for entry in match.group(1).split(",") if entry.strip()])
    return None


def overlaps(layout):
    """Two visible controls on one page drawn over each other.  Nothing at build time notices that,
    and on a page laid out by arithmetic it is the one mistake arithmetic makes."""
    found = []
    for page_name in [p for p, _t, _s in TABS] + [p for p, _g in MORE_GROUP_LAYOUT]:
        page = layout.find(page_name)
        if page is None:
            found.append("OptionsMenu.wnd has no %s" % page_name)
            continue
        visible = [(short(child), child.rect[:4]) for child in page.children
                   if "HIDDEN" not in (child.prop("STATUS") or "")]
        for index, (name, (left, top, right, bottom)) in enumerate(visible):
            for other, (other_left, other_top, other_right, other_bottom) in visible[index + 1:]:
                if left < other_right and other_left < right and top < other_bottom and other_top < bottom:
                    found.append("%s: %s and %s overlap" % (page_name, name, other))
    return found


def read_runtime_controls():
    """Literal widget IDs in live Options callbacks, including non-catalog legacy controls."""
    folder = os.path.join(_CODE, "GameEngine", "Source", "GameClient", "GUI", "GUICallbacks", "Menus")
    required = set()
    for filename in ("OptionsMenu.cpp", "OptionsMenuHotkeys.cpp", "OptionsMenuMods.cpp"):
        with open(os.path.join(folder, filename), encoding="utf-8") as fp:
            source = fp.read()
        source = re.sub(r"/\*.*?\*/|//[^\n]*", "", source, flags=re.S)
        required.update(re.findall(r'"OptionsMenu\.wnd:([A-Za-z]\w*)"', source))
    # This is the prefix passed to strlen while constructing a More button ID, not a window.
    required.discard("Page")
    return required


def runtime_contract_problems(layout):
    names = {short(node) for node in layout.root.walk()}
    problems = ["runtime requires missing widget %s" % name for name in sorted(read_runtime_controls() - names)]
    old = layout.find("OptionsMenuParentOld")
    for name, kind, (left, top, width, height), _text in LEGACY_HIDDEN:
        control = layout.find(name)
        if control is None:
            problems.append("legacy hidden widget %s is missing" % name)
        elif (old is None or control not in old.children or "HIDDEN" not in (control.prop("STATUS") or "")
              or control.prop("WINDOWTYPE") != "WINDOWTYPE = %s;" % kind
              or tuple(control.rect) != (left, top, left + width, top + height, 800, 600)):
            problems.append("legacy hidden widget %s lost its original parent, type, hidden state or rectangle" % name)
    return problems


def selfcheck():
    rows = read_catalog()
    keys = read_strings()
    layout = wndlayout.load(LAYOUT)
    controls = set((node.name or "").split(":")[-1] for node in layout.root.walk())

    problems = list(graphics_text_problems())
    if len(rows) < 9:
        problems.append("only %d catalog rows parsed, the regex has stopped matching" % len(rows))

    for _page, _tab, text in TABS:
        if text not in keys:
            problems.append("tab caption %s is not in Patch.str" % text)

    for row in rows:
        widget, label = row["widget"], row["label"]
        if widget is None:
            # a setting with no control yet is allowed, but then it has no label either
            if label:
                problems.append("%s has a label key and no widget" % row["ini"])
            continue

        if widget not in controls:
            problems.append("%s names %s, which is not in %s" % (row["ini"], widget, os.path.basename(LAYOUT)))
        if not label:
            problems.append("%s has a widget and no label key" % row["ini"])
            continue
        if label not in keys:
            problems.append("%s label %s is not in Patch.str" % (row["ini"], label))

        tooltip = "TOOLTIP:%s" % setting_of(widget)
        if tooltip not in keys and "OPTIONTIP:" + setting_of(widget) not in keys:
            problems.append("%s tooltip %s is not in Patch.str" % (row["ini"], tooltip))

        # a slider narrower than its row never reaches the row's ends, and says nothing about it
        if row["kind"] == "OPTION_INT":
            bounds = (bound(row["lo"]), bound(row["hi"]))
            if dict((name, (low, high)) for name, low, high in SLIDER_RANGES).get(widget) != bounds:
                problems.append("%s runs %d to %d and SLIDER_RANGES does not give %s that range"
                                % ((row["ini"],) + bounds + (widget,)))

        if row["kind"] == "OPTION_ENUM" or (row["kind"] == "OPTION_BOOL" and widget.startswith("ComboBox")):
            control = layout.find(widget)
            if control and control.prop("WINDOWTYPE") != "WINDOWTYPE = COMBOBOX;":
                problems.append("%s must be a native combo box" % widget)
            for entry in range(bound(row["lo"]), bound(row["hi"]) + 1):
                if "%s%d" % (label, entry) not in keys:
                    problems.append("%s entry %s%d is not in Patch.str" % (row["ini"], label, entry))

    for _control, key in TEXT_OVERRIDES:
        if key not in keys:
            problems.append("caption %s is not in Patch.str" % key)

    for name, tooltip in EA_PARKED:
        if tooltip not in keys:
            problems.append("%s tooltip %s is not in Patch.str" % (name, tooltip))
    for name in (READOUTS + GRAPHICS_CHECKS + MENU_CHECKS + MENU_COMBOS + [n for n, _k, _c in NOTES]
                 + [n for n, _t in EA_PARKED]):
        if name not in controls:
            problems.append("%s has no %s, which OptionsMenu.cpp fills in" % (os.path.basename(LAYOUT), name))
    for group in [g for _page, groups in GROUP_LAYOUT + MORE_GROUP_LAYOUT for g in groups]:
        if group[0] not in keys:
            problems.append("group heading %s is not in Patch.str" % group[0])
    hotkey_controls = [spec[0] for spec in (HOTKEY_COMMANDS, HOTKEY_FACTION, HOTKEY_OBJECT, HOTKEY_BUTTONS, HOTKEY_NOTE)]
    for name in hotkey_controls + [name for name, _key, _left in HOTKEY_BUTTON_ROW]:
        if name not in controls:
            problems.append("%s has no %s, which OptionsMenuHotkeys.cpp fills in" % (os.path.basename(LAYOUT), name))
    for key in [key for key, _left in HOTKEY_HEADINGS] + [key for _n, key, _l in HOTKEY_BUTTON_ROW] + HOTKEY_STRINGS:
        if key not in keys:
            problems.append("the Hotkeys page needs %s in Patch.str" % key)
    for name, key, count in NOTES:
        for entry in range(count):
            if "%s%d" % (key, entry) not in keys:
                problems.append("%s needs %s%d in Patch.str" % (name, key, entry))
    for name in MENU_COMBOS:
        for key in ("GUI:%s" % setting_of(name), "TOOLTIP:%s" % setting_of(name)):
            if key not in keys:
                problems.append("%s needs %s in Patch.str" % (name, key))
    # every row of the quality slider names a control on Graphics, Effects, Display or Water
    # and has a value for every step; a row one value short still compiles, with a 0 in the last step
    steps = enum_count("GRAPHICS_QUALITY_STEPS")
    quality = read_quality_table()
    if len(quality) < 9:
        problems.append("only %d quality rows parsed, the regex has stopped matching" % len(quality))
    on_pages = set(short(child) for page in ("PageGraphics", "PageEffects", "PageDisplay", "PageWater", "PageGraphicsMore")
                   for child in layout.find(page).children)
    for control, values in quality:
        if control not in on_pages:
            problems.append("quality row %s is not a control on the Graphics, Effects, Display or Water page" % control)
        if len(values) != steps:
            problems.append("quality row %s has %d values for %d steps" % (control, len(values), steps))

    if ADVANCED in controls:
        problems.append("%s still carries %s; its controls are on the Graphics page"
                        % (os.path.basename(LAYOUT), ADVANCED))
    problems.extend(overlaps(layout))

    if "CheckHeatEffects" in controls:
        problems.append("Heat Haze must have just one checkbox on Graphics")
    if {"PageEffectsMore", "ButtonMoreEffects"} & controls:
        problems.append("Effects must fit on its first page")
    for page_name, column, names in (
        ("PageInterface", 1, ("LabelSelectionOutlines", "ComboBoxSelectionOutlines")),
        ("PageGraphics", 2, ("CheckHeatHaze", "CheckHemiAmbient", "CheckAmbientOcclusion", "CheckInternalHdr", "CheckFirelight")),
        ("PageEffects", 1, ("CheckTerrainRelief", "CheckGroundFoliage", "LabelEnhancedGrass", "ComboBoxEnhancedGrass", "CheckInteractiveVegetation", "CheckEnhancedTrees", "CheckLeafLightingMotion", "CheckStructureCollapse", "CheckRagdoll")),
        ("PageEffects", 2, ("ComboBoxSmoke", "LabelCloudStyle", "ComboBoxCloudStyle", "CheckAircraftSurfaceEffects")),
        ("PageWater", 0, ("LabelWaterStyle", "ComboBoxWaterStyle", "CheckSmoothWater", "CheckWaterFoam", "CheckWaterSplashes", "CheckFloodPhysics")),
        ("PageWater", 1, ("CheckWaterShoreWaveTurning", "CheckWaterWaveFiltering",
                          "LabelWaterFftResolution", "ComboBoxWaterFftResolution",
                          "LabelWaterShadingResolution", "ComboBoxWaterShadingResolution")),
        ("PageWater", 2, ("CheckWaterReflectionEnabled", "LabelWaterReflection", "ComboBoxWaterReflection",
                          "LabelWaterReflectionDetail", "ComboBoxWaterReflectionDetail", "CheckUnderwaterClarity",
                          "LabelWaterRefractionQuality", "ComboBoxWaterRefractionQuality")),
    ):
        page = layout.find(page_name)
        for name in names:
            control = layout.find(name)
            left = COLUMNS[column] - (TEXT_NUDGE if name.startswith("Label") else 0)
            if name == "ComboBoxEnhancedGrass":
                left += INLINE_LABEL_WIDTH
            if not page or control not in page.children or control.rect[0] != left or "HIDDEN" in (control.prop("STATUS") or ""):
                problems.append("%s must be visible in column %d of %s" % (name, column + 1, page_name))
    water_label = layout.find("LabelWaterStyle")
    if water_label and water_label.rect[1] != CONTENT_TOP:
        problems.append("Water Style must be the first setting on Water")
    for name, help_key in (("Water", "ModsWaterHelp"), ("Clouds", "ModsCloudHelp"), ("BloomBox", "ModsBloomBoxHelp")):
        combo = layout.find("ComboBoxMod" + name)
        if not combo or "MAXDISPLAY: 2," not in (combo.prop("COMBOBOXDATA") or ""):
            problems.append("Mods must show both choices for " + name)
        if not combo or combo.prop("TOOLTIPTEXT") != 'TOOLTIPTEXT = "GUI:%s";' % help_key:
            problems.append("Mods must show the effects tooltip for " + name)
        summary = layout.find(help_key.replace("Help", "Summary"))
        if not summary or summary not in layout.find("PageMods").children:
            problems.append("Mods must show the compatibility summary for " + name)
    for name in ("Update", "Patch"):
        check = layout.find("CheckMod" + name)
        caption = "GUI:Mods" + name
        if (not check or check not in layout.find("PageMods").children or
                drawn_text(check) != caption or caption not in keys):
            problems.append("Mods must offer %s" % caption)
    smoke, cloud = layout.find("ComboBoxSmoke"), layout.find("ComboBoxCloudStyle")
    if smoke and cloud and cloud.rect[1] != smoke.rect[1] + SETTING_PITCH:
        problems.append("Toxin & Radiation Clouds must sit directly below Smoke")
    for name in ("CheckWaterMovementBehavior", "LabelWaterQuality", "ComboBoxWaterQuality"):
        if name in controls:
            problems.append("obsolete %s must not remain on the Water page" % name)
    for name in ("CheckWaterShoreWaveTurning", "CheckWaterWaveFiltering"):
        control = layout.find(name)
        if control and control.prop("WINDOWTYPE") != "WINDOWTYPE = CHECKBOX;":
            problems.append("%s must be a native checkbox" % name)
    for stem in ("CloudStyle", "WaterStyle", "WaterFftResolution", "WaterShadingResolution", "WaterRefractionQuality", "WaterReflection", "WaterReflectionDetail"):
        label, combo = layout.find("Label" + stem), layout.find("ComboBox" + stem)
        if label and combo and (label.rect[0] != combo.rect[0] - TEXT_NUDGE
                                or label.rect[1] != combo.rect[1] - ROW_HEIGHT):
            problems.append("%s label must sit above its combo box" % stem)
    for _page, tab, _text in TABS:
        control = layout.find(tab)
        if not control or control.rect[0] < INNER_LEFT or control.rect[2] > INNER_LEFT + INNER_WIDTH:
            problems.append("%s extends beyond the tab strip" % tab)

    # The historical header, tab strip and footer are deliberate design constraints. The
    # optional More action shares the otherwise empty right side of the title line.
    expected_rects = {
        "OptionsMenuParent": PANEL, "OptionsMenuParentOld": PANEL,
        "LabelTitle": TITLE, "Line": RULE, "LabelVersion": VERSION,
    }
    expected_rects.update({
        "ButtonDefaults": (INNER_LEFT, BUTTON_TOP, BUTTON_WIDTH, BUTTON_HEIGHT),
        "ButtonBack": (INNER_LEFT + INNER_WIDTH - 2 * BUTTON_WIDTH - 16, BUTTON_TOP, BUTTON_WIDTH, BUTTON_HEIGHT),
        "ButtonAccept": (INNER_LEFT + INNER_WIDTH - BUTTON_WIDTH, BUTTON_TOP, BUTTON_WIDTH, BUTTON_HEIGHT),
    })
    for index, (_page, name, _key) in enumerate(TABS):
        width = (INNER_WIDTH - (len(TABS) - 1) * TAB_GAP) // len(TABS)
        left = INNER_LEFT + index * (width + TAB_GAP)
        expected_rects[name] = (left, TAB_TOP,
                               INNER_LEFT + INNER_WIDTH - left if index == len(TABS) - 1 else width,
                               TAB_HEIGHT)
    for page_name, _groups in MORE_GROUP_LAYOUT:
        expected_rects[page_name] = PAGE
        expected_rects["ButtonMore" + page_name[4:-4]] = MORE_BUTTON
    for name, (left, top, width, height) in expected_rects.items():
        control = layout.find(name)
        if not control or tuple(control.rect[:4]) != (left, top, left + width, top + height):
            problems.append("%s differs from the native geometry" % name)
    if layout.find("LabelVersion").prop("STATICTEXTDATA") != "STATICTEXTDATA = CENTERED: 1;":
        problems.append("the version line must be centered under the footer")
    for key in ("GUI:OptionsMore", "GUI:OptionsLess"):
        if key not in keys:
            problems.append("%s is missing its page navigation caption" % key)

    display = layout.find("PageDisplay")
    cache = layout.find("ButtonShaderCache")
    if not cache or cache not in display.children or cache.rect[1] < layout.find("CheckAssetPreloading").rect[3]:
        problems.append("Shader Cache must follow Preload Assets on Display")
    for key in ("GUI:ShaderCacheButton", "TOOLTIP:ButtonShaderCache", "GUI:ShaderCacheTitle",
                "GUI:ShaderCacheStatus", "GUI:ShaderCacheCompile", "GUI:ShaderCacheRebuild",
                "GUI:ShaderCachePreparing", "GUI:ShaderCacheProgress", "GUI:ShaderCacheResult", "GUI:ShaderCacheError"):
        if key not in keys:
            problems.append("the shader cache needs %s in Patch.str" % key)

    menu_page = layout.find("PageInterface")
    original_menu = layout.find("CheckUseOriginalMainMenu")
    if not original_menu or original_menu not in menu_page.children:
        problems.append("UseOriginalMainMenu must remain on the first Interface page")
    elif original_menu.prop("WINDOWTYPE") != "WINDOWTYPE = CHECKBOX;":
        problems.append("UseOriginalMainMenu must remain a native checkbox")

    pack_page = layout.find("PageGraphicsMore")
    portraits = layout.find("CheckHDPortraits")
    if not portraits or portraits not in pack_page.children:
        problems.append("HD Portraits must remain on Graphics > More")
    for name in ("ButtonHDAssets", "CheckHDPackTextures", "CheckHDPackUnits", "CheckHDPackMaps", "CheckHDPackSkins"):
        if layout.find(name):
            problems.append("retired asset control %s remains" % name)

    problems.extend(runtime_contract_problems(layout))
    if "CheckLanguageFilter" not in read_runtime_controls():
        problems.append("runtime widget extraction lost CheckLanguageFilter")
    # A removed hidden widget must fail validation even though it is absent from the catalog.
    damaged = wndlayout.load(LAYOUT)
    parent = damaged.find("OptionsMenuParentOld")
    parent.children = [node for node in parent.children if short(node) != "CheckLanguageFilter"]
    if not any("CheckLanguageFilter" in error for error in runtime_contract_problems(damaged)):
        problems.append("runtime contract check accepted a missing CheckLanguageFilter")
    # Existing generated layouts that lost all four old-parent controls are recoverable without
    # the retail archive, including the native radio-button art and group data.
    legacy_names = {name for name, _kind, _rect, _text in LEGACY_HIDDEN}
    parent.children = [node for node in parent.children if short(node) not in legacy_names]
    try:
        repaired = build(damaged)
        if runtime_contract_problems(repaired):
            problems.append("generation did not recover the omitted legacy widget")
    except ValueError as error:
        problems.append(str(error))

    all_names = [short(node) for node in layout.root.walk() if short(node)]
    if len(all_names) != len(set(all_names)):
        problems.append("duplicate widget IDs")
    for node in layout.root.walk():
        if tuple(node.rect[4:]) != (800, 600):
            problems.append("%s is not authored at 800x600" % short(node))
    for page_name in [p for p, _t, _s in TABS] + [p for p, _g in MORE_GROUP_LAYOUT]:
        page = layout.find(page_name)
        if not page:
            problems.append("missing page %s" % page_name)
            continue
        for child in page.children:
            if (child.rect[0] < PAGE[0] - TEXT_NUDGE or child.rect[1] < PAGE[1]
                    or child.rect[2] > PAGE[0] + PAGE[2] or child.rect[3] > PAGE[1] + PAGE[3]):
                problems.append("%s extends beyond %s" % (short(child), page_name))
    for name in ("ComboBoxHudLayout", "LabelHudLayout", "OptionsPane", "ButtonLookClassic", "ButtonLookReforged",
                 "CheckHDTextures", "CheckDetailedModels"):
        if name in controls:
            problems.append("retired presentation control %s remains" % name)
    with open(LAYOUT, "rb") as fp:
        tracked = fp.read().decode("latin-1").replace("\r\n", "\n")
    try:
        if build(wndlayout.load(LAYOUT)).text().replace("\r\n", "\n") != tracked:
            problems.append("generation is not reproducible; regenerate OptionsMenuClassic.wnd")
    except ValueError as error:
        problems.append(str(error))

    for problem in problems:
        print("optionsmenu: %s" % problem)
    if problems:
        return 1

    print("optionsmenu: %d catalog rows agree with %s and %s"
          % (len(rows), os.path.basename(LAYOUT), os.path.basename(STRINGS)))
    return 0


def main(argv):
    argv = [arg for arg in argv if arg != "--linux"]
    if len(argv) == 2 and argv[1] == "selfcheck":
        return selfcheck()

    if len(argv) != 3:
        print(__doc__)
        return 2

    layout = wndlayout.load(argv[1])
    # Validate before opening the output, including when the tracked master is also the input.
    try:
        result = build(layout).text().replace("\r\n", "\n").encode("latin-1")
    except ValueError as error:
        print("optionsmenu: cannot generate: %s" % error)
        return 1
    with open(argv[2], "wb") as output:
        output.write(result)
    print("%s: %d windows" % (argv[2], sum(1 for _ in layout.root.walk())))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
