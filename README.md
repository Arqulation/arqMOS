# arqMOS

A libretro core, with its own standalone app, for consoles built on MOS Technology's 6502 family:
the Watara Supervision and the Bit Corporation Gamate. For ARM and x86 handhelds.

arqMOS began as a copy of arqNES, which ran these two consoles beside the NES. Their code moved here
unchanged, and arqMOS plays them as arqNES did, frame for frame and sample for sample.

## Legal

- **Your own games.** arqMOS comes with no games and doesn't download any. Play only games you own,
  dumped from your own cartridges or bought legally. arqMOS doesn't support or promote piracy.
- **Nothing is shared in netplay.** Each player needs their own copy of the game, and of the Gamate
  BIOS for Gamate games.
- **Independent.** arqMOS is not affiliated with or endorsed by Watara or Bit Corporation. Supervision
  and Gamate are their trademarks, and the Gamate BIOS is Bit Corporation's copyright.

## What it runs

The console is chosen by the game's file: `.sv` and `.ws` are the Supervision's, `.bin` the Gamate's.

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
  netplay's packets (both players pick it before the game starts), with Gamate Link Timing: Standard,
  each at its own pace, smooth for games that wait for each other; or Exact, the two kept within a
  frame of each other like a real cable, slower over Wi-Fi.
- Games inside `.zip` and `.7z` archives. RetroArch unpacks them, so achievements recognize the game;
  a frontend that hands over the archive itself has it opened by the core.
- Save states, run-ahead and netplay; cheats that write RAM: `AAAA:VV` (or `AAAAVV`), several joined
  by `+`.

## Controls

| Button | What it does |
| --- | --- |
| A, B, Select, Start, D-pad | The console's own |
| X, Y | Turbo A, turbo B, once every Turbo Button Period |
| R2 | Fast-forward while held; with two Gamates together, the next screen layout |
| L2 | With two Gamates together, fast-forward or the previous screen layout (L2 Button) |
| Left stick | The D-pad too, unless Left Stick as D-Pad is off |

## Options

The menu shows only the options that do something for the game loaded: Multicart Game only for a
Supervision multicart, the link options only for the Gamate (Screen Layout and the rest only with Link
Mode Together, Gamate Link Timing only with Separate), and each console's channel switches only with
Channel Selection on. Each option's key is arqNES's for it, with `arq_mos_` for `arq_nes_`.

| Category | Option | Values (default first) |
| --- | --- | --- |
| Video | LCD Palette | Grey, Game Boy, Game Boy Pocket, Game Boy Light, Amber, Gamate |
| | LCD Ghosting | Off, 25%, 50%, 75%, 100% |
| Input | Turbo Button Period | 4 frames, Off, 2 to 120 frames |
| | Allow Opposing Directions | Off, On |
| | Left Stick as D-Pad | On, Off |
| Link | Link Mode | Off, Together, Separate |
| | Gamate Link Timing | Standard, Exact |
| | Screen Layout | Side by Side, Top and Bottom, Player 1 Only, Player 2 Only |
| | L2 Button | Fast-Forward, Previous Layout |
| | Screen Layout Control | Auto, Player 1, Player 2 |
| | Switch Controller Combo | Start + L2 + R2, L + R + A + B, L3 + R3, Start + L3, Start + R3, Off |
| | Show Player Numbers | On, Off |
| Media and Saves | Multicart Game (restarts the console) | Game 1 to Game 8 |
| Advanced | Channel Selection | Off, On (shows a switch for each channel) |

## Building

    git submodule update --init
    cmake -S . -B build
    cmake --build build --target arq_mos_libretro

This makes `arq_mos_libretro.so`; `libretro/arq_mos_libretro.info` goes in RetroArch's info directory.
Each release carries the core for x86-64 and 64-bit ARM Linux, with the AppImages and the APK.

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

Run `arq_mos game.sv` (or a `.ws`, `.bin`, `.zip` or `.7z` file), or drop a game on the window. Esc,
a controller's Hotkey + X or a right-click opens the menu. The keyboard plays with the arrow keys
(D-pad), X and Z (A and B), S and A (turbo A and B), Enter and Backspace (Start and Select), and 1 and
2 (L2 and R2). The app's settings are in `~/.config/arq_mos/frontend.cfg`, the core's options in
`~/.config/arq_mos/arq_mos.cfg`; the Gamate BIOS goes in `~/.config/arq_mos/system`, and states,
screenshots and cheats in `~/.local/share/arq_mos`.

## Diagnostics

`mosrun <game> [frames]` runs a game headless with no buttons pressed and prints a CRC of the last
frame's picture and of all the sound: `MOSRUN_BIOS=<file>` gives the Gamate its BIOS, and
`MOSRUN_PGM=<file>` writes the last frame. `coretest <core> <game>` drives any libretro core and checks
that a save state taken and loaded again replays the same picture and sound; its variables are listed
at the top of `tests/coretest.c`.

## Known gaps

- Supervision: how a multicart without a menu picks its game on the hardware isn't known, so the
  Multicart Game option and Reset pick it. There's no link cable.
- Gamate: Link Mode Separate can't stand in for the cable over Wi-Fi. The games expect each byte
  within about a frame, and the network takes about that long. Between a Raspberry Pi 5 and a handheld
  (16-49 ms ping), a game that waits for every answer played at about 79% speed with Standard timing
  and 90% with Exact; one that trades bytes every frame lost its two Gamates' agreement mid-match with
  either; and one that gives the other Gamate about 3.6 frames to answer the start of a two-player
  game started two players 1 time in 3 with Exact, never with Standard. Together, which runs both
  Gamates on each device and sends only the buttons through netplay's rollback, played all of them at
  full speed.
- The app's netplay connects only to another arq_mos, not to RetroArch.

## Credits

Code taken from other projects, each under its own license (see License):

- **MAME's Supervision driver** (Peter Trauner, GPL-2.0-or-later): the Supervision's registers,
  screen and sound, in `src/supervision/supervision.c`.
- **MAME's Gamate driver** (Peter Trauner, GPL-2.0-or-later) and its video, cartridge and protection
  devices (David Haywood, Peter Wilhelmsen, Kevin Horton; BSD-3-Clause): the Gamate's memory map,
  timer, screen, banking and protection, in `src/gamate/gamate.c`. Its sound is arqNES's AY-3-8910
  (the Sunsoft 5B's, `src/gamate/ay8910.c`), with the AY's own levels and 16-step envelope.
- **RetroArch** (MIT, public domain): libretro-common, the LZMA SDK and rcheevos, in Arqulators'
  `deps/`.
- **stb_truetype** (Sean Barrett, public domain or MIT): the app's text, in Arqulators' `app/`.
- **Inter** (The Inter Project Authors) and **Chakra Petch** (The Chakra Petch Project Authors),
  OFL-1.1: the app's fonts.

Read for how the hardware behaves, without code taken: for the Supervision, Kevin Horton's reverse
engineering notes (the video DMA) and the **MiSTer SuperVision core** (how cartridges over 128 KB
bank); for the Gamate, Kevin Horton's "Gamate Inside" (open bus, the timer's acknowledge, the LCD's
passes, the AY's envelope and the link port's UART).

Test ROMs: Klaus Dormann's 6502 functional and 65C02 extended opcodes tests, which the Supervision's
65C02 passes (and, as the Gamate's NMOS 6502, the functional test).

## License

Distributed under the GNU General Public License, version 2 or (at your option) any later version
(`LICENSE`). Each part keeps its own notice:

| Part | License |
| --- | --- |
| `src/`, `libretro/`, `tests/`, `app/`, `app.cmake` | GPL-2.0-or-later |
| `arqulators/` | its own notices: GPL-2.0-or-later, `libretro/libretro.h` MIT, with the fonts under the SIL Open Font License 1.1 and its `deps/` MIT and public domain |
