# Stock replay and observer regression checks

The replay crash came from the custom strip requesting
`ControlBar.wnd:ControlBarProBlockInputMoney`, absent from the stock control bar. The replay strip
now anchors above the visible stock `ControlBarParent`, or at the screen bottom when
that window is unavailable. Its position is clamped to the display on every layout pass. It retains
Zero Hour Reforged's dark background, gold active speed and timeline, Pause/Resume and five explicit speeds,
with exact Next Frame available while paused. Native transparent hit windows expose the painted
controls. Seeking commits on release, right-click cancels it, and hover previews the target. The
existing checkpoint path preserves pause state and speed; unfinished recordings retain their watched
range after rewinding. No UI placement depends on a fork money panel.

The observer crash came from enumerating the neutral map player as a computer opponent. The neutral
player deliberately has `PLAYER_COMPUTER` type and a null PlayerTemplate (`Player::init(NULL)`), so
fetching its faction EnabledImage dereferenced the null template. Observer rows now follow mapped
player seats in the reference order, use occupied GameInfo only for team metadata, and exclude
neutral/map/observer players before looking up stock faction icons. The eight buttons, player/team
labels, original information view and cancel interaction remain available. Campaign fallback lists the
original human player. The reference loops and stock fields are in
`Core/GameEngine/Source/GameClient/GUI/ControlBar/ControlBarObserver.cpp` in the improved-original tree.

## Native replay check

Open a recorded skirmish through the original replay browser. The stock-skirmish fixture in
`build-linux/classic-goal/evidence/integrated-replay` can also be used for playback.
Capture the replay strip above the stock HUD before following a player. Check Pause/Resume,
each speed from 0.5x through 8x, and Next Frame (one exact frame and still paused).
Check running and paused forward/backward seeks,
release-only scrubbing, right-click cancellation, hover preview and the visible gold timeline. Drag
from the strip background and double-click there to restore its anchor. Confirm containment at
800x600 and 1280x720, after a resolution change and while no player is followed. Repeat with both
graphics presets. Zero-duration recordings show an unknown total and keep the already watched range
through rewind; direct socket forward seeks still run to their target or EOF.

## Native observer check

Repeat the parent verifier's `-observer` Twilight Flame startup from the fixture/command under
`build-linux/classic-goal/evidence/integrated-crash` (area.full-log records the former failure).
Confirm no null-template image lookup and visible original observer buttons for occupied players.
Select each available player, verify the stock name/team and faction icon plus original information
widgets, then cancel back to the list. Test an ordinary replay observer, a defeated player who stays,
and a second match in the same process to catch stale widget/row state. Both graphics presets must
retain the same original controls. No proprietary WND/art is copied into tracked sources.

Replay screenshots and native input checks are kept under
`build-linux/classic-goal/native-acceptance/replay-playback-only` for each tested build and resolution.

## Wide HUD anchoring and persistent observer visibility

The release-shape witness is `native-acceptance/runs/6b66fe0c6766` under the goal scratch.
Its USA 1280x720 root at y579 and Toxin 2560x1080 root at y1940 were captured during the
bottom slide. The slide displaced vertically by display **width**, while velocity/slowdown were
cached when the animation manager was created, potentially at the shell's old resolution. The
bottom slide now uses display height and refreshes its height-based velocity/threshold at each
registration. This preserves the original easing without stretching its duration on ultrawide.
Before capturing the stock default anchor, layout now resets any running slide to its saved rest;
Show/Toggle also reset before applying the requested stage. No extra child/radar/command scaling
is introduced: archive placement and scheme painting keep their shared 800x600 transform.

The observer-list tree in that witness contains only ControlBarParent and LeftHUD after opening.
`isCurrentSchemePainted()` wrongly accepted every stock scheme, enabling the fork observer console's
`keepConsoleWindows()` and hiding every original root child except the radar. The predicate now
requires an actual Pro scheme and a nonretail layout, so the existing console guard restores/retains
stock windows. Observer rows refresh twice per second after player/seat initialization. Mapped seats
remain authoritative even if the live lobby metadata is absent; neutral/map/null-template players
are still excluded before icon lookup.

For the next native pass, repeat 800x600 GLA, 1024x768 China, 1280x720 America, 2560x1080 Toxin,
and 1280x720 Twilight Flame observer. Wait for the control-bar animation manager itself to settle
(the shell's `uistate.anim` does not report that manager). At rest the root's x/y must be
`(0, floor(416 * height / 600))`, matching the archived WND, with width
`floor(799 * width / 800)` and height `floor(183 * height / 600)` under the existing loader.
Expected y values are 416, 532, 499 and 748 respectively; unchanged 4:3 radar and command hit
rectangles must line up with their art. Repeat Show/Hide during a slide, reapply a scheme, change
resolution/rebuild the layout, and start a second match; the rest anchor must not accumulate an
animated offset or a second scale. Observer should expose exactly the three actual faction rows,
allow each row to open its original information pane, and Cancel should return to the list.
This pass is source-only: no build, game, GPU, install or stage operation was performed by this worker.
