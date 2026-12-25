# RetroBlast menu reference and tutorial guide for AI agents

Last checked against the source: **2026-12-24**.

This is the repository's maintained reference for explaining RetroBlast to people.
It describes implemented behavior, including the split keyboard controllers and
named save archive. Read [AGENTS.md](AGENTS.md) for the upkeep rule. Build and
packaging instructions remain in [README.md](README.md).

## How to use this guide

- Quote visible labels. Uppercase below reflects the application's rendered text;
  core and file names retain their own spelling. Labels containing `<...>` are
  templates, not literal menu items.
- Describe semantic inputs: **OK**, **Back**, **Menu**, **Start**, and directions.
  Gamepad OK/Back and the in-game menu shortcut are configured per controller.
- Give a starting screen, prerequisites, numbered steps and expected result.
  Avoid “press Down four times”: rows, page sizes and optional entries vary.
- Verify core-specific options in the running build or the linked source. A
  console's presence on the home screen does not prove its core is bundled.
- If implementation changes, update the menu catalog, affected tutorials, source
  links and checked date together. This document is not a promise of future features.

## Navigation vocabulary

| Input | Meaning and exceptions |
|---|---|
| Up / Down | Move through the current list or setup section. Holding a direction repeats after 350 ms, every 85 ms thereafter. |
| OK | Open or activate the highlighted item. Recording a controller input instead requires a continuous two-second hold, followed by release. |
| Back | Usually return or cancel. On the home screen it exits the frontend. On the pause menu it resumes gameplay directly. In the file browser it can navigate to a parent before leaving. |
| Left / Right | Depends on screen: home/game-list Actions focus, setting values, player assignment, keyboard keys, or Recent/Archive panes. |
| Menu | A context action whose meaning is listed per screen. During gameplay use the configured in-game menu shortcut. |
| Start | Starts/continues player assignment. Also opens save actions where documented. It is separate from the game's Start action. |

Outside text entry, desktop keyboard defaults are arrows for navigation,
Enter/keypad Enter/Space for OK, Escape/Backspace for Back, M/Tab for Menu, and P
for Start. During keyboard gameplay ordinary letter shortcuts are gameplay keys;
Escape opens the pause menu. During text entry Space and letters type characters.

Do not tell a user to hold every menu selection for two seconds. That duration
applies to navigation registration and gameplay mapping wizards only. Menu repeat
is disabled during gameplay and those recording wizards.

## Menu map

```text
SELECT CONSOLE
  NES / SNES / Sega Genesis / Nintendo 64 / PlayStation / Game Boy
    ROMS
      <game> -> LOADING... -> SELECT CONTROLLERS -> LOADING... -> game
      ACTIONS [Right]
        CHANGE SOURCE DIRECTORY -> folder picker or per-core folder list
    CONFIGURE CONTROLLER
      gamepad: BUTTONS / ANALOG / MODIFIER BUTTONS
        MODIFIER BUTTONS -> ALT1 / ALT2
      keyboard: KEYBOARD 1 / LEFT and KEYBOARD 2 / RIGHT
    VIDEO
    SETTINGS
  ACTIONS [Right]
    SETTINGS
      HIDE VIRTUAL CONTROLLERS
      EXCLUSIVE USB CONTROLLERS [Android only]
    RECONFIGURE NAVIGATION

game -> configured menu shortcut -> PAUSED
  RESUME / SAVE / LOAD / RESET / CHEATS
  P<n> ANALOG: ON/OFF              [conditional]
  DISC: <current>/<count>         [conditional]
  CLOSE

LOAD / RECENT AND ARCHIVE
  RECENT / NEWEST FIRST  <-- Left / Right -->  ARCHIVE / BY NAME
  selected save -> OK loads; Menu/Start opens SAVE ACTIONS
    Recent: ADD TO ARCHIVE / DELETE SAVE / CANCEL
    Archive: RENAME / DELETE SAVE / CANCEL
```

`ArchiveGames` in the source is the **ZIP member picker**, not the named save
Archive. Never conflate the two in tutorials.

## Home: SELECT CONSOLE

The home menu is vertical. Its ordered console labels are **NES**, **SNES**,
**Sega Genesis**, **Nintendo 64**, **PlayStation**, and **Game Boy**. Only consoles
appear in this list; Up/Down wraps between NES and Game Boy. Selecting a console prepares its core
and opens its submenu, with ROMS initially selected. Back exits the frontend.
Press Right or Menu to focus the right-side ACTIONS panel, then highlight
SETTINGS and press OK to open global settings without loading a core.
**RECONFIGURE NAVIGATION** is the second action, directly below SETTINGS; use
Up/Down or another Right to highlight it, then OK to configure navigation. Left or
Back leaves Actions and restores the same console selection; Back from SETTINGS
returns to Actions. Navigation setup also returns directly to Actions when
completed or cancelled; there is no bottom navigation shortcut.
The ACTIONS heading aligns with SELECT CONSOLE; both columns start their cards
at the same height with matching space below their headings.

| Console | Current default/selection | Important tutorial detail |
|---|---|---|
| NES | FCEUmm | NES Game Genie cheats use six or eight allowed letters. |
| SNES | Supafaust | Available core options differ from older SNES integrations. |
| Sega Genesis | ares Mega Drive | Standard cartridge ROMs, two six-button controllers, no BIOS. The active game viewport excludes overscan and blanking artifacts automatically. Existing ROM folders migrate from BlastEm; save states are core-specific. |
| Nintendo 64 | Mupen64Plus-Next, accelerated GLideN64 | Four ports; independent C-buttons and existing stick mappings are preserved. VIDEO offers Angrylion/CXD4 as an explicit software alternative; restart the game after changing renderer. No xBRZ or extra renderer thread. ParaLLEl states are incompatible; ROM folders, library metadata, frontend video preferences and cartridge/pak saves carry over. |
| PlayStation | Auto, Beetle PSX or PCSX-ReARMed | Core preference is under SETTINGS. BIOS and multi-disc behavior are described below. |
| Game Boy | mGBA family | One menu covers GB, GBC and GBA; the ROM format chooses the model. |

## Console submenu

### Private Android Genesis prototype

Only builds explicitly enabled with `-PgenesisPrototype=true` offer ClownMDEmu.
They are labelled **PRIVATE PROTOTYPE** and are not cleared for public
distribution or store submission. Ordinary Android, desktop and Apple builds
retain ares; the prototype cannot be enabled in an Apple or Release build.

Starting at **Sega Genesis → SETTINGS**, select **GENESIS CORE** with Up/Down.
Left/Right or OK cycles **AUTO (CLOWNMDEMU)**, **CLOWNMDEMU**, and **ARES MEGA DRIVE**;
Menu resets Auto. Back returns without changing another console's core.
Then enter **ROMS** and launch a game normally. Existing Genesis controller
profiles retain their logical A/B/C/X/Y/Z bindings.

ClownMDEmu initially inherits the ares ROM folder unless its own source is set.
Both cores support the existing MD/GEN/BIN/SMD/ZIP browser formats; SMD inputs
are normalized in a temporary buffer/file without changing the source.
Duplicate source entries are combined in the Genesis game list.

Core saves are deliberately separate. ClownMDEmu battery saves, Recent states and
Archive states live below `core-data/clownmdemu/saves/`; ares keeps its existing
`saves/` paths. Old progress is not automatically converted. To use an ares state
or battery save again, select **ARES MEGA DRIVE** first. Cancelling a core change
does not convert or delete any save.

These four entries appear in this order for a selected console:

| Label | Purpose | Result |
|---|---|---|
| ROMS | Select a game or change its source directory. | Opens the console's game list. |
| CONFIGURE CONTROLLER | Map gameplay inputs for this console. | Gamepad sections or the two keyboard sections, depending on how setup was entered. |
| VIDEO | Edit frontend display options and core-advertised graphics/system options. | Saved per core; some options apply on the next ROM load. |
| SETTINGS | Set Recent-save retention; for PlayStation, choose the PS1 core. | Changes persist automatically. |

Back returns to SELECT CONSOLE. Cheats are in the in-game menu, not this submenu.
Missing cores can prevent ROM/controller/video actions from opening successfully.

## ROMS, ZIPs and loading

| Item/action | What it does |
|---|---|
| `<game title>` + OK | Begins loading that game, then player assignment. |
| Up / Down | Select games and scroll vertically; inside Actions, select an action. |
| Right | Enter the Actions panel, which contains only CHANGE SOURCE DIRECTORY. |
| Left | Return from Actions to the same selected game; never pages games. |
| CHANGE SOURCE DIRECTORY | Pick the core's ROM directory. If the console has multiple registered cores, first choose the core folder to edit. |
| Menu | Open the Actions panel. |
| Back | Close Actions first; from the game list, return to the console submenu. |

When no source directory is configured for this console, CHANGE SOURCE DIRECTORY
is preselected on entering ROMS, so OK immediately opens its picker/core-folder
list. Configured sources shared by the Game Boy family count for the combined
list. With a configured source, the games list initially has focus, even if the
folder is empty. Selecting a source returns focus to games; cancelling the picker
keeps the existing source. There is no single-ROM file-browsing action.
The ACTIONS heading aligns with the ROMS title and its first card aligns with
the game list. Long source paths are shortened at the beginning with `...`,
preserving the folder-name suffix within the games column rather than covering
the Actions column.

Folder listings do not import ROMs. Cartridge ROMs are read from their original
source when selected. ZIPs with one matching game load that member; ZIPs with
several matching games open a list headed **CHOOSE A GAME FROM THIS ZIP ARCHIVE**.
Choose a member and press OK. ZIP-member lists use Up/Down and do not have the Actions panel. The source-directory action is in the right panel, not at the bottom of the games.
Game Boy ZIP collections can contain several supported Game Boy models.

The animated **LOADING...** screen can show **READING ROM**, **OPENING ZIP ARCHIVE**,
**PREPARING EMULATOR** or **STARTING GAME**. Back requests cancellation. A current
file operation may need to finish before **CANCELLING...** closes; a second press
does not force-terminate it. Authentication failures may open a credential prompt.

Supported file extensions come from the console adapters. In particular, PS1
disc ZIPs are not offered: retain CUE companion BIN files together, or use CHD.
PS1 CUE/BIN, CHD and M3U sources can stream through KitFS VFS. Local BIOS and saves
are separate from the ROM source. Other file-based cores may need a temporary
session file; do not promise every core streams every format.

## File browser, source registration and core folders

On Android TV, the **ROM folder access** startup prompt requests access to shared
local ROM storage. On Android 11+, **Open settings** leads to Android's all-files
access screen; enable it for RetroBlast. On Android 8–10, **Allow** requests read
access. **Not now**, denial or Back keeps network/app-owned sources available but
does not grant shared-storage access. Android can expose folders while hiding
non-media files such as NES ROMs and ZIPs. After granting access, reopen the folder;
restart RetroBlast if an already configured ROM list needs rescanning. See the
[Android TV guide](targets/android-tv/README.md#local-rom-storage-access).

In KitFS, Left opens Settings over the left side of the file list, including at
Sources root. Desktop users can also click SETTINGS beside the list heading.
Phones use the top-right sliders icon. The panel contains Hidden files and Filename encoding; Up/Down and OK or a tap changes a setting.
Right/Back, or a tap outside, closes it without changing the selected file.

The browser shows configured/local sources, discovered network sources and folder
favourites where available. Discovery depends on the network; entering a server
manually is a supported alternative. OK opens a source or folder. The source
picker selects directories, not individual ROMs; the subsequent scan filters
games for the selected console, including GB/GBC/GBA for the Game Boy family.
Folder favourites remain available;
copy/cut/paste, archive extraction, executable installation and other general
file-manager actions are not enabled in RetroBlast's browser.

When KitFS's automatic layout selects the phone layout, vertical touch drags move
the list by their pixel displacement, rather than snapping whole rows. Partially
visible rows are clipped to the list viewport and taps use the displayed row
positions. Releasing a drag continues scrolling with decelerating momentum;
movement stops at the list ends. A new touch or keyboard/controller navigation
stops momentum. This shared KitFS behavior does not change TV D-pad navigation
or make the Leanback-only Android package a phone-targeted app.

For directory selection, enter the intended folder and activate
**Set as <core display name> ROMs Folder**. **Start** is an additional shortcut to
select that directory when a credential/conflict modal is not open. Browser Back
may go to a parent folder; Menu leaves the browser when no such modal is active.

### Add source form

Open the browser's Add Source entry, or use **+ ADD NETWORK / LOCAL SOURCE
(WEBDAV / FTP / SMB)** in core folders. The form supports the following fields:

| Visible label | Purpose / operation |
|---|---|
| PROTOCOL | Left/Right or OK cycles SMB, SMBS, FTP, FTPS, WEBDAV, WEBDAVS and LOCAL. |
| LABEL (OPT) | Friendly source name; leaving it blank generates one. |
| SERVER/SHARE | SMB server or server/share, such as `192.0.2.10/Games`. A server alone allows share browsing. |
| HOST / PATH | Remote host and path for FTP/WebDAV variants. |
| LOCAL PATH | Local source directory when LOCAL is selected. |
| USER (OPT), PASS (OPT) | Remote credentials, when required. An empty field may mean guest access or a later server prompt. |
| DOMAIN (OPT) | Optional SMB domain/workgroup; shown for SMB protocols. |
| SAVE LOGIN | Persist credentials for reconnect, or keep them for this session only. |
| FILENAME ENC | Per-source filename encoding or APP DEFAULT, for incorrectly decoded remote filenames. |
| ADD & BROWSE | Register and immediately browse when the form was opened from the browser. |
| ADD SOURCE | Register the source when opened from core settings. |
| CANCEL / Back | Close without adding the source. |

Use Up/Down between fields. OK on a text field opens the on-screen keyboard;
SHIFT, SPACE, BKSP and DONE operate that keyboard. DONE finishes field entry;
it does not submit the whole source form. Hardware typing is also supported.
Existing-source authentication prompts belong to KitFS and may have different
labels from this Add Source form; use the buttons actually visible there.
The protocol selector lists these labels regardless of which optional network
backends a particular build enables. Check the target build before promising
FTP/WebDAV connectivity in a platform-specific tutorial.

### Core-folder screen

| Row template | OK | Menu/Start |
|---|---|---|
| `<core> (<console>) - SET ROMS FOLDER` | Choose its source directory. | Rescan that core's configured folder. |
| `RESET <core> TO DEFAULT ROMS FOLDER` | Clear the custom path and rescan the default. Appears only for custom paths. | No separate action. |
| DEFAULT FILENAME ENCODING (KITFS) | Cycle the app's fallback filename encoding; Left/Right also changes it. | No separate action. |
| + ADD NETWORK / LOCAL SOURCE (WEBDAV / FTP / SMB) | Open Add Source. | No separate action. |
| `SOURCE: <label>` | Open the registered source in the current console's directory picker. | Remove that source registration; this does not delete remote ROM files. |

Changing a Game Boy family source through its folder picker applies the selected
folder to the family filters. Existing model-specific identity/save files remain
separate internally. The core-folder screen can still list internal core aliases.

## Navigation registration: CONTROLLER NAVIGATION

New gamepads enter this wizard automatically. To repeat it manually, open
**SELECT CONSOLE → Right → RECONFIGURE NAVIGATION** with the controller being
configured. It is the second home action, directly below SETTINGS, not inside it.
If entered by keyboard/remote without a target, press a button on the target pad.

Complete these prompts in order, holding each for two seconds and releasing
before recording the next:

1. **OK** — button that selects menu items.
2. **BACK** — button that returns/cancels in menus.
3. **UP** — the controller's upward menu direction.
4. **DOWN** — downward menu direction.
5. **LEFT** — leftward menu direction.
6. **RIGHT** — rightward menu direction.
7. **MENU HOTKEY** — hold one button or all buttons of a combination together.

D-pad directions can be reported as buttons or axes. There is no separate
single-button/combination choice for the hotkey. Completion saves automatically;
keyboard Escape or remote Back cancels. Profiles are reused on reconnect.
The current input name is displayed in larger text above one changing
hold/release instruction and its progress bar. Combination instructions appear
only for a gamepad's MENU HOTKEY, not ordinary inputs or IR-remote buttons.

A newly detected gamepad during gameplay pauses the game, opens navigation
registration, then player-side selection, then PAUSED. Choose RESUME explicitly
after setup. Several newly connected gamepads are handled in sequence.

## Gameplay controls: CONFIGURE CONTROLLER

Open **<console> → CONFIGURE CONTROLLER** using OK on the gamepad to configure.
The entering pad is the target, not whichever device connected first. If no target
was selected, press OK on the desired gamepad.
During recording, the current button or stick-direction name is enlarged;
keyboard recording uses the same larger prompt style. The step counter and
hold/release status remain separate from that name.

| Section | Purpose |
|---|---|
| BUTTONS | Map D-pad, action buttons, optional turbo and Select/Start (Mode/Start on Genesis). The console diagram omits sticks and tilts about 45 degrees for L/R, L1/R1 and L2/R2. Genesis C stays on the face. |
| ANALOG / ONE STICK | Record the four directions of one stick. |
| ANALOG / TWO STICKS | Record both sticks for PlayStation. |
| MODIFIER BUTTONS | Opens two optional dedicated modifier slots: ALT1 and ALT2. |

### Modifier buttons: ALT1 and ALT2

Starting in **<console> → CONFIGURE CONTROLLER** with a gamepad selected, highlight
**MODIFIER BUTTONS** and press OK. Select **ALT1** or **ALT2**, press OK, then hold
the desired physical button for two seconds and release it. Each slot saves
independently; they must use different buttons. **Menu** on a slot clears it.
Back cancels recording without replacing its saved value. Both slots start at
**NONE**, so existing profiles behave as before.

After choosing the modifiers, return to **BUTTONS** setup. At an action such as
**C-Left**, hold ALT1's physical button together with the desired input for two
seconds, then release both. ALT2 works independently; holding ALT1+ALT2 together
with an input records a third, exact combination. Adding or removing a modifier
during a hold restarts the two-second capture. These modifier buttons alone do
not become game actions.

Example: register L as ALT1, keep normal A mapped to A, and record L+A for C-Left.
A alone sends A; L+A sends only C-Left, never A or L as well. If ALT2 is also held,
neither single-modifier combination activates: ALT1+ALT2+that input must have been
mapped explicitly. Unrelated controls, such as movement, continue working.
Menu hotkeys retain priority and cannot be captured as gameplay combinations.
Raw-button clone controllers retain their distinct button identities.

Modifiers and combinations are saved per console/controller, not per player
number; Game Boy family aliases share updates as usual. Clearing a modifier
leaves its combinations saved but inactive until that slot is assigned again.
This section does not change navigation mappings or the two keyboard setups.

Up/Down selects the section; Left selects BUTTONS and Right selects ANALOG.
OK starts that section's wizard. Hold the requested input for two seconds until
the bar fills, then release the button or return the stick to center. Each
completed section saves automatically on its final release and returns to this
page. There is no normal confirmation-button step. A disk-write failure can show
**SAVE FAILED / OK: RETRY** instead.

Select, then Start, are the last button prompts when those actions exist for the
console. There are no dedicated L3/R3 setup prompts; physical stick clicks can
still be used as gameplay buttons where accepted. NES button order is D-pad
Up/Down/Left/Right, B, A, Turbo B, Turbo A, Select, Start. Other console actions
come from their adapter. Skipping an optional step removes it; a required step
needs an existing valid mapping before it can be skipped.

While a gamepad input is being recorded, the target pad's ordinary menu actions
do not cancel or confirm the wizard. Keyboard Escape / remote Back cancels;
keyboard/remote Left goes to the previous prompt and Right skips a prompt.
Saving or canceling one section preserves the other section's mappings. A
single-button menu hotkey is reserved; a combination's members remain available
individually, while the complete menu combination is rejected as a game binding.

## Controller visibility and status messages

Android IR/key-based TV remotes can use **RECONFIGURE NAVIGATION** without
appearing as extra gameplay controllers. Release the button that opened the
screen, then hold each requested button for two seconds and release it. Holding
Back records it; a short Back cancels. Keyboard Escape remains an emergency
cancel. The final menu hotkey uses one remote button; Back may be reused when the
remote has no Menu key. Android-reserved Home, Power, Volume and voice-assistant
buttons are not captured. The profile is shared by Android key-based remotes;
gamepad navigation remains per-controller, and physical keyboard input is not
reclassified as IR input. Before a profile is saved, the existing default remote
navigation remains active.
Android key-only DPAD/IR devices (such as `ir_keypad0_0`) use this same TV Remote
identity before, during and after setup, even when SDL also lists them as
joysticks. They do not trigger gamepad registration or become assignable players.
Open **SELECT CONSOLE → Right → RECONFIGURE NAVIGATION** to change
their buttons; the configuration screen should identify the device as **TV Remote**.

In the home screen's **SETTINGS**, **HIDE VIRTUAL CONTROLLERS** is global and defaults
to **ON**. Names containing `virtual` are matched case-insensitively and kept for
navigation only, not mapping or player assignment. Their supported
direction/OK/Back/Menu input still navigates the frontend. Left/Right or OK toggles
the setting immediately; Menu resets it to On. Setting it Off restores those
controllers without restarting. Bluetooth/USB gamepads are not filtered merely
because their Linux path contains `virtual` or they have no vendor/product ID.

Status-bar messages disappear five seconds after being set. Showing another
message, including identical text, starts a new five-second lifetime.

### Android: exclusive USB controllers

Some USB gamepads trigger Android TV application shortcuts instead of usable
game inputs. Exclusive mode reads their HID reports directly and temporarily
detaches Android's input driver for the selected USB interface. This is separate
from the IR-remote fix and does not depend on a particular vendor/product ID.

**First-controller setup:** launch RetroBlast with the controller plugged into
the TV, or plug it in while the app is active. Eligible non-boot HID devices
automatically trigger Android's USB permission dialog; no existing gamepad is
needed to find a setting first. Approve access, then hold/release the new
controller's requested navigation inputs. New direct-USB gamepads automatically
enter CONTROLLER NAVIGATION, including D-pads reported as axes. If the clone
cannot operate Android's permission dialog, use the TV remote/TV buttons for that
system approval; the app cannot bypass it. Denying permission leaves normal
Android input enabled.

Starting on **SELECT CONSOLE → Right → SETTINGS**, highlight **EXCLUSIVE USB
CONTROLLERS** and press OK. Up/Down selects an attached HID device. OK switches
between normal/exclusive mode or retries permission after an error. Each row
shows its state; unsupported formats and USB failures report the reason instead
of claiming input was captured. Switching to normal restores Android's original
shortcuts. Back leaves this page without changing another device.

Mode preference is remembered by USB vendor/product model. USB permission is
still required for each physical connection. Direct-USB profiles have their own
identity, so old SDL/Android mappings are retained rather than overwritten.
Devices with serial numbers use them; otherwise matching devices use an ordinal
within that model. Swapping identical serial-less devices can swap their profiles.

Capture stops on activity pause/exit or unplug. Pending reads are cancelled,
held input is disconnected, the interface is released, and kernel-driver
reconnection is explicitly requested. Returning to the app reacquires permitted
exclusive devices and reuses their saved navigation profile. If Android refuses
ownership or reconnection, follow the visible error; unplug/replug may be needed.

Currently supported: one-configuration, single-interface, non-boot USB HID
gamepad/joystick devices with an interrupt IN endpoint; variable buttons, absolute
X/Y and common additional axes, eight-way hats (including diagonals), report IDs
and descriptor padding. No ID whitelist is used. Boot keyboards/mice, composite
devices, keyboard/media collections, proprietary protocols, button-array fields,
relative axes and multi-packet reports are not supported. Bluetooth and ordinary
controllers remain on their existing input path. Unsupported permission-approved
HIDs are released again after descriptor validation.

## Keyboard controllers: two independent sections

With a hardware keyboard connected, enter **<console> → CONFIGURE CONTROLLER**
using the keyboard. The page has **KEYBOARD 1 / LEFT** and **KEYBOARD 2 / RIGHT**.
Pressing OK on a gamepad on this page switches to that gamepad's setup.

1. Select the keyboard side using Up/Down or Left/Right.
2. Press OK to start its mapping wizard.
3. Hold each requested key for two seconds, then release it.
4. The final release saves that side automatically. Repeat for the other side.

Arrow keys, Enter, Space and Backspace can be recorded as gameplay keys without
activating their usual menu actions. Escape cancels, F1 returns to the previous
prompt, and F2 skips. Keys used by the other side are protected against accidental
overlap. Native analog directions can also be mapped to keys.

| Default | Keyboard 1 (Left) | Keyboard 2 (Right) |
|---|---|---|
| D-pad | W / S / A / D | Up / Down / Left / Right arrows |
| B / A | F / G | O / P |
| NES Turbo B / Turbo A | R / T | [ / ] |
| Select / Start | 1 / 2 | Backspace / Enter |

These names identify keyboard layouts, not fixed player numbers. Either side can
be assigned to either player, or used alongside a gamepad. Mappings persist per
console; Game Boy-family setup edits are shared across its three models.

## Player assignment: SELECT CONTROLLERS

This screen appears before an interactive game launch and after in-game new-pad
registration. It shows PLAYER 1, UNASSIGNED and the other supported PLAYER slots.
Keyboard entries are **Keyboard 1 (Left)** and **Keyboard 2 (Right)**.

Each device moves its own image from the central **UNASSIGNED** area to a
player position. Gamepads use their menu directions; each keyboard side uses
its configured gameplay D-pad directions.

| Direction from UNASSIGNED | Player position |
|---|---|
| Left | PLAYER 1, left |
| Right | PLAYER 2, right, when supported |
| Up | PLAYER 3, above, when supported |
| Down | PLAYER 4, below, when supported |

Two-player games show left and right slots. Four-player games show all four
positions around the centre. Single-player games expose only PLAYER 1. Moving
inward returns a device to UNASSIGNED: Right from P1, Left from P2, Down from
P3 or Up from P4. Pressing outward again leaves it assigned. A device cannot
replace an occupied slot; move the existing device out first.

Keyboards are never assigned automatically, including from saved preferences
or after reconnecting. At launch, exactly one connected gamepad is automatically
assigned to PLAYER 1, ignoring keyboards when counting gamepads. With multiple
gamepads, every device requires manual assignment. Saved player preferences do
not preselect slots; gameplay and navigation mappings remain saved independently.
Keyboard and gamepad images appear in the slot chosen by that device.

Player 1 must be assigned, and pending disconnects resolved, before starting.
Press OK/Start on **START: PLAY** to begin; the post-registration variant shows
**OK: CONTINUE** and returns to PAUSED.

If an assigned controller disconnects during play, **CONTROLLER DISCONNECTED**
pauses the game. Reconnect it, or use **SELECT: ASSIGN REPLACEMENT** for player
selection. **BACK: EXIT TO LIBRARY** closes the session; Back does not resume a
missing controller. Reconnect order does not determine player identity.

## VIDEO

Path: **SELECT CONSOLE → <console> → VIDEO**. Up/Down highlights an option;
Left selects the previous value, Right or OK selects the next. Changes save
automatically. Back returns to the console submenu.

| Fixed option | Values / purpose |
|---|---|
| ASPECT RATIO | CORE uses the core's aspect ratio; 4:3 forces that ratio; FILL SCREEN fills the display. |
| INTEGER SCALING | ON uses whole-number scaling when it fits; OFF permits fractional scaling. |
| TEXTURE FILTER | NEAREST keeps pixel edges sharp; LINEAR smooths scaled pixels. |

Additional rows are provided by the active core. They can include video,
graphics, system and accuracy options; categorized audio/input/DIP-switch rows
are filtered out. Do not prescribe a universal palette, resolution or PGXP menu.
Read the selected row's description and actual values. Some changes take effect
only when the game is loaded again. N64 defaults to accelerated GLideN64 through
Kit2D's offscreen GPU context; Angrylion/CXD4 is an explicit software alternative.
The bundled PS1 cores use software rendering.

Core and GPU host errors use Kit2D's platform logging when no custom log callback
is installed. On Android, collect the `SDL/APP` logcat tag while reproducing a failed
launch; the messages identify the core and distinguish an emulation shutdown
from a frontend quit event. A clean process exit is not evidence of a native
crash or of missing OpenGL ES support.
Debug Android builds with OpenGL ES 3.2 also report driver GL errors. Frame-capture
failures include the current draw/read and host framebuffer status and attachment
identities; they do not ignore the core's GL error.

## SETTINGS

### Global settings

Starting on SELECT CONSOLE, press Right, highlight SETTINGS and press OK.
This page contains:

| Label | Inputs and effect |
|---|---|
| HIDE VIRTUAL CONTROLLERS | Left/Right or OK toggles global controller filtering. Defaults to ON; Menu resets ON. Applies immediately and persists automatically. Available only in home Settings, not per-console Settings. |
| EXCLUSIVE USB CONTROLLERS | Android only. OK manages attached USB HID controller capture and permission retries; first-time permission requests also appear automatically at startup/attach. |

Back returns to the home Actions panel. RECONFIGURE NAVIGATION is outside this
page, directly below SETTINGS in that panel.

### Per-console settings

Path: **SELECT CONSOLE → <console> → SETTINGS**.

| Label | Inputs and effect |
|---|---|
| SAVE HISTORY LIMIT (PER GAME) | Left decreases, Right increases; range 1–1000, default 20. Menu resets it to 20. This limits Recent states, not Archive. Lowering it immediately prunes older Recent states for this emulator. |
| PS1 CORE | PlayStation only. Left/Right or OK cycles AUTO, BEETLE PSX, PCSX-REARMED. Menu resets AUTO. Affects subsequent launches. |

The Game Boy family shares new retention/video settings. Other consoles keep
their own settings. Changes save automatically; Back returns.

PlayStation AUTO selects Beetle when an appropriate local BIOS is present, and
PCSX-ReARMed/HLE without one. Lower-end Android devices also prefer PCSX in AUTO.
A failed Beetle launch can retry PCSX. Recognized BIOS filenames are
`scph5500.bin`, `scph5501.bin`, and `scph5502.bin`, each 512 KiB, under the app's
BIOS directory. HLE compatibility varies. Do not imply the app downloads a BIOS.
States remain tied to the producing core; changing the core is not a save-state
conversion. Old SwanStation states remain on disk but are not offered by the
replacement PS1 cores.

## PAUSED: in-game menu

Open using the registered in-game menu hotkey; keyboard Escape and supported TV
remote Back/Menu also open it. Up/Down selects an entry.

| Entry | Action | Result |
|---|---|---|
| RESUME | OK | Continue the game. Back anywhere on PAUSED also resumes directly. |
| SAVE | OK | Immediately append a new Recent save, rotating older Recent entries as needed. Stay paused. |
| SAVE, after saving | Menu/Start | Open save actions for the last save written in this session. |
| LOAD | OK | Open Recent/Archive with the latest Recent state selected. |
| RESET | OK | Reset and resume the emulator, preserving stored saves and reapplying cheats. |
| CHEATS | OK | Manage cheat groups for the current game. |
| `P<n> ANALOG: ON/OFF` | OK toggles; Left disables; Right enables | Appears for assigned gamepads with a complete saved stick mapping and an applicable console. Off blocks gameplay stick movement, including stick-to-D-pad and stick-driven game actions; physical D-pad/buttons/triggers remain usable. |
| `DISC: <current>/<count>` | OK/Right next disc; Left previous | Appears when the loaded content exposes multiple discs, for example an M3U playlist. Changes while paused. |
| CLOSE | OK | Save battery RAM and a hidden one-shot resume, unload the game/core and return to SELECT CONSOLE. No Recent/Archive entry is created. |

Analog and Disc entries appear between Cheats and Close when applicable. Do not
describe Close or another action by a fixed row number. RESET is not deletion of
save files; SAVE is not a named-archive operation until the follow-up is chosen.

### Hidden exit resume

Starting screen: gameplay or PAUSED, with a game successfully started. Open
PAUSED, highlight **CLOSE** and press OK, or quit the frontend normally. The app
stores one hidden resume for that game and core. On the next start of that same
game/core it restores the resume automatically, then deletes it only after
gameplay starts successfully. Merely preparing a ROM, cancelling loading or
backing out of controller assignment does not consume it.

If that resume is corrupt, incompatible with the ROM/core version, or rejected by
the emulator, the app starts fresh with a status/log warning and no prompt. A
failed restore recreates the core and reloads the ROM and stored battery data;
it never continues a partially restored emulator. If even the fresh ROM launch
fails, the resume is retained. A failure to write or delete a resume is reported
rather than silently claiming success.

Hidden resumes are separate from **SAVE**, Recent and Archive and never create
a visible checkpoint when restored. Pausing or backgrounding creates no visible
save entry. Existing history is not cleaned up or reclassified. Battery saves,
manual states and named archives retain their existing behavior. ClownMDEmu
resumes use its isolated `core-data/clownmdemu/` storage, not ares storage.
Abrupt process termination is not a normal exit and may prevent a new resume.

## LOAD: Recent and named Archive

The screen title is **LOAD / RECENT AND ARCHIVE**. The left pane is **RECENT /
NEWEST FIRST**; the right pane is **ARCHIVE / BY NAME**.

| Input | Behavior |
|---|---|
| Open LOAD | Focus the newest Recent save, even if Archive was selected on a previous visit. |
| OK | Load the selected state, first saving current progress as a new Recent checkpoint; successful loading resumes gameplay. |
| Up / Down | Browse the current pane. |
| Right | Switch to Archive only if it has entries; already in Archive, stay there. |
| Left | Return to the previously selected Recent entry; already in Recent, stay there. |
| Menu / Start | Open SAVE ACTIONS for the selected entry. An available X/Y-style button can also open these actions. |
| Back | Return to the pause menu; it does not load a state. |

The latest Recent row has a LATEST label. The screen shows timestamps, a preview
when available, and core/version information. Archive sorts by name and remembers
the focused save through renaming. Empty Archive displays an explanatory message
and cannot take focus. An Archive-only game can still load by switching Right.

Recent defaults to 20 entries per game; every save allocates a fresh identity.
Archive entries are extra, excluded from retention and untouched when loaded.
Loading an Archive entry does not send later saves back into that archive.
Battery RAM/memory cards are stored separately from both state lists.

### SAVE ACTIONS, naming and deletion

| Context | Actions |
|---|---|
| Recent entry, including the post-save action | ADD TO ARCHIVE / DELETE SAVE / CANCEL |
| Archived entry | RENAME / DELETE SAVE / CANCEL |

ADD TO ARCHIVE opens a suggested name such as `Save 14 - <timestamp>`. SAVE starts
focused, so OK accepts the suggestion immediately. Typing replaces the initially
selected name. Quick tags are **Level Start**, **Before Boss**, **Checkpoint**,
**Secret Area**, **Clean Run**, and **Use Default**. The on-screen keyboard has
SHIFT, SPACE, BACKSPACE and SAVE; Menu/Start can also submit the name. Names allow
punctuation and have a 192-byte limit. Back cancels without undoing an already
completed rotating save. RENAME uses the same dialog with the existing name.

DELETE SAVE opens **DELETE THIS SAVE?** with **KEEP SAVE** selected. Highlight
**DELETE SAVE** and press OK to remove it. Back or KEEP SAVE leaves it intact.

An archived state whose reported core version differs from the installed core
opens **CORE VERSION CHANGED**. **CANCEL** is selected initially; **TRY LOADING**
permits an explicit attempt, which the core can still reject. Different PS1-core
states are filtered out instead of being silently converted.

Archiving/renaming updates a small index without rewriting the state/thumbnail
bundle. New states carry UUID/core-version metadata; legacy states remain
readable. Archives are local, with no configured cloud sync.

## CHEATS

Path: **game → PAUSED → CHEATS**. The screen lists saved groups and
**ADD NEW CHEAT / COMPOSITE CHEAT**.

| Input on the group list | Action |
|---|---|
| Up / Down | Select a group or the add row. |
| OK on a group | Toggle all codes in that group on/off together. |
| OK on the add row, or Menu | Open the custom code keyboard for a new group. |
| Right on a group | Append a code to that existing group. |
| Left on a group | Delete that group immediately; there is no confirmation dialog. |
| Back | Save/apply changes and return to PAUSED. |

On the code keyboard, directions select keys and OK activates a key. **DELETE**
removes a character; **ADD CODE** validates and adds the code. Continue entering
codes to make a composite group, then Start/Back finishes editing that group.
Back again leaves the cheat screen. Valid groups are persisted and reapplied.

NES Game Genie accepts six or eight letters from **APZLGITYEOXUKSVN**. Other
consoles use their adapter's advertised format and character set; do not reuse
NES letters or claim every core supports the same raw-code syntax.

## Ready-to-adapt tutorials

### First game from a local folder

1. Starting on SELECT CONSOLE, finish navigation registration if a new pad prompts for it.
2. Choose the console, then ROMS.
3. If no source is configured, CHANGE SOURCE DIRECTORY is already selected; otherwise press Right to enter ACTIONS. Press OK. If core rows appear, choose the intended core's SET ROMS FOLDER row.
4. Browse to the directory containing the games. Activate Set as <core> ROMs Folder, or use Start to select the directory.
5. Back in ROMS, highlight a game and press OK. If a ZIP-member list appears, choose the intended member.
6. Wait for loading, assign a controller/keyboard to PLAYER 1, and activate START: PLAY.
7. Expected result: gameplay starts. The ROM stays at its source; future saves use local app storage.

### Add an SMB ROM source

1. Starting in <console> → ROMS, press Right to enter ACTIONS and select CHANGE SOURCE DIRECTORY. If core rows appear, select the intended core's SET ROMS FOLDER row.
2. At Sources, open Add Source. Choose SMB under PROTOCOL.
3. Enter the server/share in SERVER/SHARE, for example `192.0.2.10/Games`; fill USER/PASS/DOMAIN only as required by that server.
4. Choose whether SAVE LOGIN should retain those credentials, then activate ADD & BROWSE.
5. Enter the folder containing the ROMs and activate Set as <core> ROMs Folder, or press Start. The app scans the folder and returns to ROMS; highlight a game and press OK.
6. If the server requests authentication, complete the visible KitFS credential prompt; OK on a text field can open its keyboard.
7. Expected result: the selected ROM loads from the configured directory. Adding the network source alone does not choose a console's ROM directory; selecting its folder does. Cancelling leaves the previous ROM folder unchanged.

### Configure a gamepad's buttons and stick

1. On SELECT CONSOLE, choose the intended console.
2. Use that gamepad's configured OK to enter CONFIGURE CONTROLLER.
3. Select BUTTONS, press OK, and follow each two-second hold/release prompt through Select and Start where present.
4. After the automatic save returns to the page, choose ANALOG and press OK.
5. Hold each requested stick direction, then return to neutral; configure both sticks if PlayStation prompts for both.
6. Expected result: the two sections save independently. Canceling a wizard leaves its earlier saved section intact.

### Two people sharing one keyboard

1. Connect the keyboard. Use it to open <console> → CONFIGURE CONTROLLER.
2. Configure KEYBOARD 1 / LEFT, then KEYBOARD 2 / RIGHT. Hold each key for two seconds and release; F1/F2 navigate prompts and Escape cancels.
3. Open a game from ROMS and wait for SELECT CONTROLLERS.
4. Press the intended Player 1 layout's configured Left, then the intended Player 2 layout's configured Right. Both layouts start UNASSIGNED. For a four-player console, Up and Down choose Players 3 and 4. Move inward to return to UNASSIGNED if a slot must be freed.
5. Press Enter/OK to play. Expected result: both layouts control their assigned players, with independent mappings. Single-player consoles still expose only one player slot.

### Save quickly, or keep a named milestone

1. During gameplay, open the in-game menu and select SAVE. The rotating save is complete immediately; remain paused.
2. To keep it, leave SAVE highlighted and press Menu/Start.
3. Choose ADD TO ARCHIVE. Accept the suggested name with OK, select a quick tag, or enter a custom name and activate SAVE.
4. Expected result: this state is protected from Recent rotation. Canceling step 3 leaves the normal Recent save intact.

### Load latest, an older checkpoint, or a named archive

1. During gameplay, open PAUSED and choose LOAD.
2. For the latest Recent save, press OK immediately. For an older one, use Up/Down before OK.
3. For a named milestone, press Right, browse Archive by name, and press OK. Left returns to the previous Recent selection.
4. If a core-version warning appears, choose CANCEL or deliberately select TRY LOADING.
5. Expected result: current progress is first saved into Recent, then the selected state loads and gameplay resumes. The archived original remains unchanged.

### Add several codes to one cheat group

1. With a game running, open PAUSED → CHEATS → ADD NEW CHEAT / COMPOSITE CHEAT.
2. Enter a code using the allowed-character keyboard and activate ADD CODE.
3. Enter another code and activate ADD CODE again; it joins the same group.
4. Press Start/Back to finish the group. OK on its row toggles every included code together.
5. Press Back to return to PAUSED, then RESUME to play with the enabled group.

### Change retention or switch a PS1 core

1. Starting on SELECT CONSOLE, open the console's SETTINGS.
2. For retention, select SAVE HISTORY LIMIT (PER GAME) and use Left/Right. Lowering the value immediately removes older Recent states; archives are retained.
3. For PlayStation only, select PS1 CORE and cycle AUTO, BEETLE PSX or PCSX-REARMED.
4. Back returns; settings are already saved. Core changes apply on a later launch, and do not convert existing states.

## Configuration reset and storage locations

There is a RECONFIGURE NAVIGATION item, but no dedicated “Forget All Controllers”
menu entry. For a manual reset, quit RetroBlast first and identify its persistent
storage root; the desktop default on macOS is:

```text
~/Library/Application Support/retroblast/retroblast/
```

| Relative path | Purpose |
|---|---|
| `profiles/navigation_profiles.rbcfg` | Navigation registration. Removing only this file makes gamepads register navigation again. |
| `profiles/controller_profiles.rbcfg` | Gameplay mappings, including keyboard sides; separate from navigation. |
| `profiles/emulator_settings.rbcfg` | Retention limits and PS1 core preference. |
| `profiles/video_<core>.rbcfg` | Display/core options. |
| `saves/battery/<console>/<game>.srm` | Battery RAM / memory-card data. |
| `saves/states/<console>/<game>/` | Recent and archived state bundles, with `archive.rbcfg` for named-archive membership; core-specific `.rbresume` files are hidden, single-use exit resumes. |

An explicit data-directory override changes these locations. Android uses its app
storage directories; tvOS separates persistent data from cacheable ROM/BIOS data.
Do not tell someone to delete the whole application-support directory merely to
reset navigation; that also contains saves and other configuration.

## Source map for future updates

Use renderer labels plus their handlers as the final check. These files are local
source references, not extra menu entries.

| Subject | Source |
|---|---|
| Screens and state | [TvFrontendApp.hpp](modules/frontend-tv/include/retroblast/frontend/TvFrontendApp.hpp) |
| Home, ROMs, sources, credentials form, assignment, cheats, keyboard dispatch | [TvFrontendApp.cpp](modules/frontend-tv/src/TvFrontendApp.cpp) |
| Console submenu, Video, Settings and PS1 selection | [ConsoleMenus.cpp](modules/frontend-tv/src/ConsoleMenus.cpp) |
| New-controller registration and reconnect flow | [NavigationSetup.cpp](modules/frontend-tv/src/NavigationSetup.cpp) |
| Gamepad and split-keyboard setup pages | [ControllerConfiguration.cpp](modules/frontend-tv/src/ControllerConfiguration.cpp) |
| Pause entries and conditional Analog/Disc actions | [PauseMenu.cpp](modules/frontend-tv/src/PauseMenu.cpp) |
| Recent/Archive, naming, quick tags, deletion, version warning | [SaveHistoryMenu.cpp](modules/frontend-tv/src/SaveHistoryMenu.cpp) |
| Loading/cancellation and launch stages | [GameLoading.cpp](modules/frontend-tv/src/GameLoading.cpp) |
| Menu hold-repeat timing | [MenuNavigationRepeat.hpp](modules/frontend-tv/include/retroblast/frontend/MenuNavigationRepeat.hpp) |
| Logical keyboard identities and defaults | [KeyboardController.hpp](modules/input/include/retroblast/input/KeyboardController.hpp), [MappingProfile.cpp](modules/input/src/MappingProfile.cpp) |
| Wizard capture order, exclusions and hold/release rules | [MappingWizard.cpp](modules/input/src/MappingWizard.cpp), [NavigationProfile.hpp](modules/input/include/retroblast/input/NavigationProfile.hpp) |
| Player movement and occupied-slot rules | [PortAssigner.cpp](modules/input/src/PortAssigner.cpp) |
| Physical buttons/keys and menu events | [TvPlatform.cpp](modules/platform/src/TvPlatform.cpp), [ControllerInput.cpp](modules/platform/src/ControllerInput.cpp), [KeyboardInput.cpp](modules/platform/src/KeyboardInput.cpp) |
| Console names, core registration and Game Boy grouping | [CoreRegistry.cpp](modules/console-adapters/src/CoreRegistry.cpp), [ConsoleGroups.hpp](modules/console-adapters/include/retroblast/adapters/ConsoleGroups.hpp) |
| Supported ROM extensions and gameplay actions | [NesAdapter.cpp](modules/console-adapters/src/NesAdapter.cpp), [StandardConsoleAdapter.cpp](modules/console-adapters/src/StandardConsoleAdapter.cpp) |
| Save/archive behavior and storage paths | [SaveManager.cpp](modules/storage/src/SaveManager.cpp), [StorageLayout.cpp](modules/storage/src/StorageLayout.cpp), [PlatformPaths.cpp](modules/platform/src/PlatformPaths.cpp) |
| Current implemented workflow checks | [FrontendUiTests.cpp](tests/FrontendUiTests.cpp), [InputRoutingTests.cpp](tests/InputRoutingTests.cpp), [StorageTests.cpp](tests/StorageTests.cpp) |

For embedded KitFS labels, also inspect the configured KitFS dependency's
`src/ui/controller/ActionPolicy.cpp`, `src/ui/controller/ContextMenu.cpp` and `src/ui/view/`; its
available actions are restricted by RetroBlast's setup code.
