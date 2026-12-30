# Original match setup checks

The Linux restoration loads `SkirmishGameOptionsMenu.wnd`, `LanGameOptionsMenu.wnd`, and
`GameSpyGameOptionsMenu.wnd` from the installed archives. Release staging excludes the three fork
layouts. No extracted EA layout is added to this repository.

`CreateClassicLobbyControls` places a framed Advanced button beside the original Limit Superweapons
checkbox. Its dialog groups the controls under Match rules, Gameplay, and Players. The Players tab
identifies seats by number and name and shows the applicable personality and handicap fields. Their
existing IDs and parent-forwarded messages preserve the recorded rules and network advertisements.
The Close button and Escape return focus to Advanced in the room. The dialog blocks clicks on
the controls behind it.

The archive supplies fixed seats 1–8, original army/color/team dropdowns, player name, map preview,
map/start buttons, starting cash and limit-superweapons checkbox. `InitLobbySeatVisuals` no longer
installs room restyling, sorting or `FactionPicker` callbacks. Random keeps the original dropdown's
item data. The Advanced superweapon list projects silently onto the original checkbox, avoiding
`GadgetCheckBoxSetChecked`'s selection callback. Clicking the checkbox dispatches the normal combo
selection path once. The stock skirmish speed slider selects the same four simulation speeds as
Advanced (1.0x, 1.25x, 1.5x, 2.0x), independently of the render frame limit.

## Native verification

Run `python GeneralsMD/Code/Tools/ui_walk.py advanced` against a staged build to change a field
on each tab, close the dialog and verify each value after reopening it. For the menu paths below,
test both positions of the Original Main Menu checkbox in Options → Interface. With the checkbox
cleared, enter Skirmish from Solo Play on the Zero Hour main menu.

1. Start with both a fresh profile and an older profile, under each graphics preset. Open ordinary
   Skirmish from the main menu. There must be eight fixed rows, the stock map geography, and an original
   army dropdown with Random, the twelve stock armies, and the appropriate observer availability.
   Selecting a general, Random, an available color, and teams 1–4 must update the same seat. Opening
   another dropdown must dismiss the previous one. The lower rows must remain usable.
2. Open Advanced beside Limit Superweapons. Toggle a match rule and a gameplay rule. In Players,
   enable Strategic AI, choose a computer personality and set a handicap. Close with its button,
   then reopen and close with Escape. Check that the room keeps its seat selections and that
   clicks outside the dialog leave the room alone. The three normal AI difficulties remain available with
   enhanced AI disabled; additional difficulty choices require the enhanced rule. Both “Projectile
   targeting and flight” and “Enhanced aircraft flight” must default off, change independently, and
   remain visible/clickable under both graphics presets. Twelve optional rule selectors are recorded
   through the same shared mask; the manual developer layouts use two columns of six.
3. Change the original limit-superweapons checkbox and confirm Advanced mirrors Allow/Limit. Pick None
   in Advanced and confirm the original checkbox remains checked without changing None into Limit.
   Unchecking the original checkbox must return to Allow without hanging or repeated advertisements.
4. Move the original skirmish speed slider using mouse and arrow keys. Confirm its label, Advanced
   list and saved preference agree. Start a stock map and verify ordinary spawn locations, factions,
   teams, colors, starting cash, rule state and selected simulation speed.
5. Host/join LAN and GameSpy rooms. Confirm the same stock dropdowns/geography and eight seats. Only
   the host may edit shared Advanced rules; guests may inspect them. Change a host rule and ensure
   clients receive it and ready states reset. Choose original map starts and launch. Existing admission
   checks must still reject unsupported maps/content and occupied overflow seats.
6. Check ordinary map selection and return, multiplayer ready/unready, kick/close/open seats, and
   cancellation/back. No retired faction picker or generated-mode setup should appear.

All three installed `WindowZH.big` layouts contain color, army and team rows 0–7 and use the
original `CheckboxLimitSuperweapons` spelling.

## Native map-row follow-up

All three ordinary map controllers now leave the archive's vertical list draw/input and official/custom
radio gadgets intact. Their fork MapPicker and RandomMap tab hooks are removed; stock row item data
still drives the preview and accepted canonical path. Custom/authored maps remain available; generated
map templates are outside ordinary navigation. Skirmish again installs the original map-medal row
tooltip. LAN still posts SEND_GAME_OPTS; GameSpy still resets ready/start state and advertises options.

`uirow` now reports `hitRow`/`hitColumn` from the same `GadgetListBoxGetEntryBasedOnXY` function used
by the native list. A row is marked shown only when that inverse hit test also returns the requested
cell. The walkthrough should select Tournament Desert's visible title in column1, read back its real
selected row, and verify GameInfo's canonical path after OK. Repeat official/custom switch, preview,
cancel and double-click OK in all three hosts. The reference list widget supports Up/Down after focus;
Home/End are not implemented in that reference widget and are not used as evidence of row targeting.

A source audit found a similar unguarded custom Save Replay popup presentation; it is now disabled
under retail layout. MainMenu/SinglePlayer has no live draw/input takeover. Checked Challenge,
Replay Menu, Save/Load, Credits, LAN lobby, Online welcome/custom/QuickMatch and host/join presentation
takeovers already have retail guards. The optional `-online` player-record card now also keeps original popup geometry, draw and controls
under retail layout. Service stats refresh the original widgets for the actual viewed player; the
original communicator button retains its existing service-profile action when available. Friend/party
service functions remain accessible from their existing buddy/service pages; the stock popup does not
create or position fork card keys or tabs. No new native run was performed by this worker.
