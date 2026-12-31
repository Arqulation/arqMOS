# arqMOS

A libretro core, with its own standalone app, for consoles and computers built on MOS Technology's 6502
family: the Watara Supervision, the Bit Corporation Gamate, the TimeTop GameKing, the VTech
CreatiVision, the Apple II and IIGS, the BBC Micro and Master 128, and the Acorn Electron. For ARM and x86
handhelds.

arqMOS began as a copy of arqNES, which ran the Supervision and the Gamate beside the NES. Their code
moved here unchanged, and arqMOS plays them as arqNES did, frame for frame and sample for sample.

## Legal

- **Your own games.** arqMOS comes with no games and doesn't download any. Play only games you own,
  dumped from your own cartridges or bought legally. arqMOS doesn't support or promote piracy.
- **Nothing is shared in netplay.** Each player needs their own copy of the game, and of the BIOS or
  ROMs for Gamate, GameKing, CreatiVision, Apple II and BBC Micro games.
- **Independent.** arqMOS is not affiliated with or endorsed by Watara, Bit Corporation, TimeTop, VTech, Apple,
  Acorn or the BBC. The machines' names are their trademarks, and the Gamate, GameKing and CreatiVision BIOSes
  and the Apple II's and BBC Micro's ROMs are their makers' copyright.

## What it runs

The console is chosen by the game's file: `.sv` and `.ws` are the Supervision's; a `.bin` is the
Gamate's or a GameKing's when it has their header (a GameKing's may be a `.gk` or `.gk3` too) and otherwise the CreatiVision's, as a `.rom` is unless it
has Acorn's header, when it's the BBC Micro's or Electron's; and a disk
(`.dsk`, `.do`, `.po`, `.nib`, `.woz` or `.2mg`) is the Apple II's, or (`.ssd`, `.dsd` or `.fsd`) the
BBC Micro's or Electron's, as a tape (`.uef`) is, or (`.adf`, `.adm`, `.adl` or
`.fdi`) the BBC Master's or Electron's.

- Watara Supervision games (`.sv`, or `.ws`): its 65C02, 160x160 four-shade LCD, two square channels,
  noise, sample DMA, video DMA and timer, ported from MAME's driver, and cartridges up to 512 KB. A
  multicart without a menu (a game in every 64 KB) starts on the Multicart Game chosen, and Reset moves
  to the next. Its shades come in greys, the Gamate's green, a Game Boy's colors or amber (LCD
  Palette), with optional LCD ghosting, and Channel Selection switches its four sound channels.
  Achievements see its RAM, registers and video RAM.
- Gamate games (`.bin`), with its BIOS in the system folder: MAME's `gamate_bios_umc.bin` or
  `gamate_bios_bit.bin` or `gamate_bios_swk.bin` (loose or in `gamate.zip`), or No-Intro's
  `[BIOS] Gamate (World).bin` or its Rev 1 (loose or zipped). Its CPU (an NCR 65CX02, which acts as an
  NMOS 6502), 160x150 four-shade LCD with its scrolling and window (each bit plane read as the LCD
  takes it), the AY-3-8910's three channels, noise and 16-step envelope in stereo, the timer, and
  plain, banked and 4 in 1 cartridges with their protection check, ported from MAME's driver and
  Kevin Horton's notes. LCD Palette, LCD Ghosting and Channel Selection work as for the Supervision.
- Two Gamates on a link cable, for the games two can play over it, as arqGBA links two Game Boys
  (Link Mode, Off by default). Together, the mode for netplay, runs both Gamates on every device, the
  second on controller 2 or the second netplay player. Screen Layout shows both side by side (the
  default), top and bottom, or one player's; R2 goes to the next layout and L2 back (or
  fast-forwards, as L2 Button says), each change named on screen; in netplay each device changes its
  own screens with its own player's L2 and R2 (RetroArch after 1.22.2 says which player; with 1.22.2
  and before, a device that joined is player 2), or one chosen player's with Screen Layout Control.
  Switch Controller Combo (Start + L2 + R2) moves controller 1 to the other Gamate outside netplay,
  and Show Player Numbers marks each screen P1 or P2. Separate runs one Gamate per device over
  netplay's packets (both players pick it before the game starts), with Gamate Link Timing: Exact,
  the default, both running half a frame at a time, swapping what they sent and running it again with
  that, so the games play as on the cable and the network only slows them (full speed at a few
  milliseconds each way); or Standard, each at its own pace, where some two-player games may not start.
- TimeTop GameKing and GameKing 3 games (`.bin`, `.gk` or `.gk3`), with the console's BIOS in the system
  folder: MAME's `gm218.bin` (loose or in `gameking.zip`) and `gm220.bin` (loose or in `gamekin3.zip`).
  Its ST2204 (a 65C02 with banking, timers, DMA and an 8-bit DAC, which plays all of its sound), the GameKing's
  48x32 four-shade LCD, with LCD Palette and LCD Ghosting, and the GameKing 3's 160x160 color one, each
  pixel colored by the red, green and blue dots around it. The cartridge's header says which console it's
  for; GameKing Model plays the GameKing's on the GameKing 3. Loading a BIOS by itself plays the
  games built into it. No game saves.
- VTech CreatiVision games (`.bin` or `.rom`), with its BIOS in the system folder: MAME's
  `crvision.u20` (loose or in `crvision.zip`) or No-Intro's `[BIOS] CreatiVision - Dick Smith Wizzard
  (Europe, Asia).rom` (loose or zipped), or else the FunVision's (MAME's `funboot.rom` or No-Intro's).
  Its 6502, the TMS9929A (or Japan's TMS9918A, as CreatiVision Region says) with its 16 KiB of video
  RAM, the SN76489A's three tones and noise, the 6821 PIA that writes the sound chip and scans the
  joysticks and keyboard, and cartridges of 4 to 18 KiB in MAME's layouts: a whole image (as No-Intro
  has them), or a cartridge MAME's software list has as several chips, put together from its `.zip` (a
  merged set's clones from their folders).
- Apple II disks, on an enhanced IIe with 128 KB, a II Plus or a II (Apple II Model), with their ROMs in the
  system folder as MAME's sets: `apple2ee.zip` for the IIe, `apple2p.zip`, `apple2.zip` and
  `a2diskiing.zip` for the II Plus and II, and `diskii13.zip` for any to start 13-sector disks. The 6502 or 65C02, text in 40 and 80
  columns, low, high and double high resolution in a television's colors or a monochrome monitor's
  (Apple II Screen), the speaker, a Mockingboard in slot 4 for music in stereo, an AppleMouse II in slot 2, two
  joysticks or four paddles, and the Disk II with its own sequencer
  ROM reading the disk bit by bit, so copy-protected disks work from a `.woz`. A 3.5-inch disk goes in the
  first of two drives in slot 5. Several disks can be an `.m3u` playlist or together in an archive, or are found beside
  a "(Disk 1)" or "Side A", and are changed with the frontend's disk control. What's written on them is
  kept in the save folder as `<game>.disks`; the images are never changed.
- Apple IIGS 3.5-inch disks (`.woz`, `.po` or `.2mg`), for a game in a folder named `apple2gs`, a `.woz` that says
  it's only for the IIGS, or with Apple II Model set to it. Its ROMs are MAME's sets in the system folder:
  `apple2gs.zip` (ROM 03) and `apple2ee.zip` for the characters, and `apple2gsr1.zip` for ROM 01, which some of the
  oldest games need. The 65C816 at 2.8 MHz with 2 MB, Super Hi-Res and the Apple II's own screens, the Ensoniq
  sound chip in stereo and the speaker, the mouse, keyboard and joysticks, and the clock. The disk drives are read
  bit by bit, so copy-protected disks work from a `.woz`. The second disk of a playlist, archive or set starts in
  drive 2: a game with no system of its own can be second after a system disk. The frontend's disk control changes
  drive 1, and choosing the disk that's in drive 2 swaps them. The Control Panel's settings are the game's save file.
- BBC Micro disks and tapes, on a Model B with 32 KB, with its ROMs in the system folder as MAME's sets: `bbcb.zip`,
  `bbc_acorn8271.zip` and `saa5050.zip`. The 6502 at 2 MHz, slowed for the parts on its 1 MHz bus; every screen mode,
  with teletext and pictures that change mode partway down; the sound chip's three tones and noise; two joysticks; and
  the Intel 8271 reading the disk's own cells, so copy-protected disks work from an `.fsd`. A disk starts by itself, as
  with Shift held, and a tape by typing the command its first file needs (BBC Micro Auto-Start). BBC Micro Tape Speed
  loads tapes about eight times as fast as a real recorder, or as they were. Several disks or tapes are changed as the
  Apple II's are, and what's written on a disk is kept as theirs is; what's saved to tape is lost.
- BBC Master 128 disks, with its ROMs in the system folder as MAME's sets `bbcm.zip` and `saa5050.zip`. The Model B's
  parts with a 65C02, 128 KB of RAM and a WD1770 for DFS's and ADFS's disks. ADFS's (`.adf`, `.adm`, `.adl`) run on it
  unless they're the Electron's, and an `.ssd` or `.dsd` does when its folder or file has BBC Master or MAME's `bbcm_` or
  `bbcmc_` in its name, or as BBC Micro or Electron says. An `.fdi`, a disk as a drive read it with its copy protection, is
  taken for whichever of the two filing systems wrote it; one made for the Master Compact that stops at Access violation
  starts with `*RUN !BOOT`. The Master's clock starts at the time it is, and its settings
  (`*CONFIGURE`) are the game's save file. Tapes and ROMs run on the Model B.
- Acorn Electron disks and tapes, with its ROMs in the system folder as MAME's set `electron.zip`. The 6502 at 2 MHz,
  held back by the memory it shares with the picture; all seven screen modes and the sound. A tape, an `.ssd` or a `.dsd`
  runs on it when its folder or file has Electron in its name, or as BBC Micro or Electron says; the BBC Micro's other
  options are its too.
- The Electron's disks are in a Plus 3's drive, with its ROMs as `electron_plus3.zip`: ADFS's (`.adf`, `.adm`, `.adl`)
  and DFS's. Many DFS disks need the DFS of the Advanced Plus 4, which has memory of its own: with MAME's `ap34.zip` or
  `ap4.zip` in the system folder too, it's the one used. They start by themselves, as with Shift and Break.
- Acorn cartridges and ROMs (`.rom`), one or two of up to 16 KB: the Electron's, in the first slot of a Plus 1, when
  the folder or file has Electron in its name, the BBC Master's when it's named for that machine as its disks are, and
  otherwise the BBC Micro's. An archive's ROMs are one cartridge. The Master's with a button, paged RAM or a card
  reader don't run. The Plus 1's own ROM is MAME's set `electron_plus1.zip`; it's in for a cartridge, and for a disk
  or tape as Electron Joystick says.
- Games inside `.zip` and `.7z` archives. RetroArch unpacks them, so achievements recognize the game;
  a frontend that hands over the archive itself has it opened by the core.
- Save states, run-ahead and netplay; cheats that write RAM: `AAAA:VV` (or `AAAAVV`), several joined
  by `+`.

## Controls

| Button | What it does |
| --- | --- |
| A, B, Select, Start, D-pad | The console's own |
| X, Y | Turbo A, turbo B, once every Turbo Button Period |
| CreatiVision: B, A | Button 1 (Shift), button 2 (Cnt'l); the second pad's on controller 2 |
| CreatiVision: Start, Select, L, R | The RET'N, space, 1 and 2 keys; the frontend's keyboard has all the keys |
| CreatiVision: L3 | The Reset key (F10 on the keyboard) |
| CreatiVision: R3 | The keyboard on the screen, as the Apple II's (Select): X is its left arrow, which goes back a letter |
| Apple II: D-pad or left stick, B, A | The joystick, button 0 (Open Apple), button 1 (Solid Apple); controller 2 is the second joystick, its B button 2 |
| Apple II: Start, X, Y, L, R | Return, Space, Esc, 1 and 2, or the keys chosen in Input: Keys, which has every button but Select and R2 |
| Apple II: right stick, R3 | The mouse and its button, as a real mouse is |
| Apple II: Select | The keyboard on the screen: each stick moves over half of it and L2 and R2 type, or the D-pad and A. Y holds a key, X deletes and Start enters. Fingers type on a touch screen, and Two-Thumb Typing is for a controller without sticks |
| Apple II: keyboard | Its own keys; Backspace is the left arrow, Alt is Open and Solid Apple, F10 is Reset |
| BBC Micro: D-pad, B, A, Start | The Z, X, : and / keys, Return, Space and Space, or the keys chosen in Input: Keys, which has every button but Select and R2 |
| BBC Micro: X, Y, L, R | Shift, Escape, 1 and 2, chosen the same way |
| BBC Micro: left stick, A or B | The joystick and its button; controller 2's is the second. The Electron's too, with a Plus 1 |
| BBC Micro: Select | The keyboard on the screen, as the Apple II's |
| BBC Micro: keyboard | Its own keys; F10 is f0, End is Copy, left Alt is Shift Lock and F12 is Break |
| R2 | Fast-forward while held, except with the on-screen keyboard open; with two Gamates together, the next screen layout |
| L2 | With two Gamates together, fast-forward or the previous screen layout (L2 Button) |
| Left stick | The D-pad too, unless Left Stick as D-Pad is off |

## Options

The menu shows only the options that do something for the game loaded: the Apple II's and the BBC Micro's only for their disks,
CreatiVision Region, Sound Chip Clicks and On-Screen Keyboard only for the CreatiVision, the LCD options only for the handhelds, Multicart Game only for
a Supervision multicart, the link options only for the Gamate (Screen Layout and the rest only with
Link Mode Together, Gamate Link Timing only with Separate), and each console's channel switches only
with Channel Selection on. Each Supervision and Gamate option's key is arqNES's for it, with `arq_mos_`
for `arq_nes_`.

| Category | Option | Values (default first) |
| --- | --- | --- |
| System | Apple II Model (applies on Restart; Auto is the IIe, or a II Plus or II for a disk that says it's only for those, or the IIGS for a game in a folder named `apple2gs`; to or from the IIGS when the game is next loaded) | Auto, Apple IIe, Apple II Plus, Apple II, Apple IIGS (ROM 03), Apple IIGS (ROM 01) |
| | BBC Micro Disk System (applies on Restart) | DFS 0.90, DNFS 1.20 |
| | CreatiVision Region (restarts the console) | Europe and Australia (50 Hz), Japan (60 Hz) |
| Video | LCD Palette | Grey, Game Boy, Game Boy Pocket, Game Boy Light, Amber, Gamate |
| | LCD Ghosting | Off, 25%, 50%, 75%, 100% |
| | Apple II Screen | Color, White, Green, Amber |
| | BBC Micro Screen | Color, White, Green, Amber |
| Audio | CreatiVision Sound Chip Clicks (the sound chip as MAME has it: the keyboard scan clicks in quiet stretches, and the sound is quieter) | Off, On |
| | Mockingboard (Off applies on Restart) | Stereo, Mono, Off |
| Input | Turbo Button Period | 4 frames, Off, 2 to 120 frames |
| | Allow Opposing Directions | Off, On |
| | Left Stick as D-Pad | On, Off |
| | Apple II Mouse (applies on Restart) | On, Off |
| | On-Screen Keyboard (Apple II) | On, Off |
| | BBC Micro On-Screen Keyboard | On, Off |
| | CreatiVision On-Screen Keyboard | On, Off |
| | Two-Thumb Typing (on-screen keyboards) | Sticks, Buttons |
| | Keyboard Typing Buttons (on-screen keyboards; Auto is L2 and R2 with sticks, L and R for Two-Thumb Typing's Buttons) | Auto, L and R, L2 and R2 |
| | Keyboard Opacity (on-screen keyboards) | 50%, 10% to 100% in steps of 10 |
| | Keyboard Position (on-screen keyboards) | Bottom, Top |
| | Electron Joystick (applies on Restart) | Auto, On |
| Input: Keys | A key for each of twelve buttons (Apple II) | None, or any key, or the mouse's button |
| | A key for each of fourteen buttons (BBC Micro) | None, or any key |
| Link | Link Mode | Off, Together, Separate |
| | Gamate Link Timing | Exact, Standard |
| | Screen Layout | Side by Side, Top and Bottom, Player 1 Only, Player 2 Only |
| | L2 Button | Fast-Forward, Previous Layout |
| | Screen Layout Control | Auto, Player 1, Player 2 |
| | Switch Controller Combo | Start + L2 + R2, L + R + A + B, L3 + R3, Start + L3, Start + R3, Off |
| | Show Player Numbers | On, Off |
| Media and Saves | Multicart Game (restarts the console) | Game 1 to Game 8 |
| | BBC Micro Auto-Start (applies on Restart) | On, Off |
| | BBC Micro Tape Speed | Fast, Original |
| | BBC Micro Disk Write Protection (Auto protects an original, an `.fsd`) | Auto, On, Off |
| Advanced | Channel Selection | Off, On (shows a switch for each channel) |

## Building

    git submodule update --init
    cmake -S . -B build
    cmake --build build --target arq_mos_libretro

This makes `arq_mos_libretro.so`; `libretro/arq_mos_libretro.info` goes in RetroArch's info directory.
Each release carries the core for x86-64, 64-bit ARM and ARMv7 Linux and for Android, with the
AppImages and the APK.

For RetroArch on Android, build with the NDK. The core is then named `arq_mos_libretro_android.so`:

    cmake -S . -B build-android -DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake \
        -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24
    cmake --build build-android --target arq_mos_libretro

The test tools are the `mosrun` and `coretest` targets (see Diagnostics).

## Standalone app

`arq_mos` runs games in a window without RetroArch. It is Arqulators' app (the `arqulators`
submodule), which the arq emulators share; arqMOS gives it its names and systems (`app.cmake`) and its
achievement hook (`app/`):

    git submodule update --init
    cmake -S . -B build -DARQ_MOS_APP=ON
    cmake --build build --target arq_mos-app

`arqulators/package/appimage/build.sh`, then `package.sh` beside it, make AppImages for x86-64 and
64-bit ARM Linux in a Debian 11 container (Docker), with SDL2 built in.
`arqulators/package/android/build.sh` makes the Android APK.

Run `arq_mos game.sv` (or any other file it runs, or a `.zip` or `.7z`), or drop a game on the window. Esc,
a controller's Hotkey + X or a right-click opens the menu. The keyboard plays with the arrow keys
(D-pad), X and Z (A and B), S and A (turbo A and B), Enter and Backspace (Start and Select), and 1 and
2 (L2 and R2). With a CreatiVision game it types on the console's keyboard instead (Shift and Ctrl are
button 1 and button 2, F10 the Reset key, and Esc goes to the game too, so a right-click opens the
menu); Insert switches between typing and the buttons. The app's settings are in
`~/.config/arq_mos/frontend.cfg`, the core's options in `~/.config/arq_mos/arq_mos.cfg`; the Gamate and
CreatiVision BIOSes go in `~/.config/arq_mos/system`, and states, screenshots and cheats in
`~/.local/share/arq_mos`.

The app's netplay connects to another arq_mos, or to RetroArch running the same version of this core:
a host in the app takes either, though not both in one session, and Join a RetroArch Host joins one of
RetroArch's.

## Diagnostics

`gkrun <BIOS> <game or -> <frames>` runs a GameKing game headless (its variables are at the top of `tests/gkrun.c`).
`mosrun <game> [frames]` runs a game headless with no buttons pressed and prints a CRC of the last
frame's picture and of all the sound: `MOSRUN_BIOS=<file>` gives the Gamate or CreatiVision its BIOS,
`MOSRUN_NTSC=1` makes the CreatiVision Japan's, and `MOSRUN_PGM=<file>` writes the last frame. `coretest <core> <game>` drives any libretro core and checks
that a save state taken and loaded again replays the same picture and sound; its variables are listed
at the top of `tests/coretest.c`.

## Known gaps

- Supervision: how a multicart without a menu picks its game on the hardware isn't known, so the
  Multicart Game option and Reset pick it. There's no link cable.
- Gamate: Link Mode Separate can't stand in for the cable over Wi-Fi. The games expect each byte
  within about a frame, and the network takes about that long. With Standard, a game that gives the
  other Gamate about 3.6 frames to answer the start of a two-player game doesn't always start one, and
  seldom does past about 20 ms each way. With Exact it does, but every game slows down: between two
  handhelds over Wi-Fi, to about 56 fps at best, and well below on a busy network. Together, which
  runs both Gamates on each device and sends only the buttons through netplay's rollback, plays all of
  them at full speed.
- GameKing: the ST2204's tone channels aren't played (no game uses them), nor is the cable to a PC that wrote
  the GameKing 3's flash cartridges there. The LCD's speed isn't known, so it fades only as LCD Ghosting says.
- CreatiVision: no cassette, printer or expansion modules (a program can't save to or load from
  tape), and the VDP's colours are the TMS9918A's for both regions.
- BBC Micro: no saving to tape, second drive, add-on ROMs beside a disk or tape, or mouse. BBC Master: disks and
  cartridges only (its tapes run on the Model B), and none of the Master Compact's own hardware.

## Credits

Code taken from other projects, each under its own license (see License):

- **MAME's Supervision driver** (Peter Trauner, GPL-2.0-or-later): the Supervision's registers,
  screen and sound, in `src/supervision/supervision.c`.
- **MAME's Gamate driver** (Peter Trauner, GPL-2.0-or-later) and its video, cartridge and protection
  devices (David Haywood, Peter Wilhelmsen, Kevin Horton; BSD-3-Clause): the Gamate's memory map,
  timer, screen, banking and protection, in `src/gamate/gamate.c`. Its sound is arqNES's AY-3-8910
  (the Sunsoft 5B's, `src/gamate/ay8910.c`), with the AY's own levels and 16-step envelope.
- **MAME's ST2204 and GameKing drivers** (Peter Trauner, AJR; GPL-2.0-or-later and BSD-3-Clause): the GameKing's
  registers, timers, interrupts, DMA and color filter, in `src/gameking/gameking.c`.
- **ares** (ISC): the CreatiVision's SN76489 and TMS9918, ported in arqGEN and shared in Arqulators'
  `snd/sn76489` and `vdp/tms9918`. Its 6502 is arqATR's, in Arqulators' `cpu/m6502`.
- **RetroArch** (MIT, public domain): libretro-common, the LZMA SDK and rcheevos, in Arqulators'
  `deps/`.
- **stb_truetype** (Sean Barrett, public domain or MIT): the app's text, in Arqulators' `app/`.
- **Inter** (The Inter Project Authors) and **Chakra Petch** (The Chakra Petch Project Authors),
  OFL-1.1: the app's fonts.

Read for how the hardware behaves, without code taken: for the Supervision, Kevin Horton's reverse
engineering notes (the video DMA) and the **MiSTer SuperVision core** (how cartridges over 128 KB
bank); for the Gamate, Kevin Horton's "Gamate Inside" (open bus, the timer's acknowledge, the LCD's
passes, the AY's envelope and the link port's UART); for the CreatiVision, **MAME's driver** (its memory
map, the PIA's wiring, the keyboard matrix and the cartridges' layouts) and software list (CC0), from which
`tools/crvsets.py` makes the table of cartridges dumped as several chips (`src/creativision/crvchips.inc`).

Test ROMs: Klaus Dormann's 6502 functional and 65C02 extended opcodes tests, which the Supervision's
65C02 passes (and, as the Gamate's NMOS 6502, the functional test).

## License

Distributed under the GNU General Public License, version 2 or (at your option) any later version
(`LICENSE`). Each part keeps its own notice:

| Part | License |
| --- | --- |
| `src/`, `libretro/`, `tests/`, `tools/`, `app/`, `app.cmake` | GPL-2.0-or-later |
| `arqulators/` | its own notices: GPL-2.0-or-later (the chips ported from ares under its ISC license too), `libretro/libretro.h` MIT, with the fonts under the SIL Open Font License 1.1 and its `deps/` MIT and public domain |
