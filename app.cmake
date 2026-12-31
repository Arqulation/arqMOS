# What the standalone app (Arqulators' app/) is for this core: its names, Android package, look and the
# games it opens. CMake writes them into app-info.h for the C code.
set(APP_ID arq_mos)
set(APP_NAME arqMOS)
set(APP_WORDMARK ARQMOS)
set(APP_ACCENT "Hot Pink")
set(APP_JAVA_PACKAGE org.arq_mos.app)
set(APP_JAVA_CLASS Arq_mos)
# Its version, and how it's built: the CMake option that turns it on, and its target.
set(APP_VERSION 1.2.1)
set(APP_BUILD_OPTION ARQ_MOS_APP)
set(APP_BUILD_TARGET arq_mos-app)
# For the desktop: what it is, and the files it opens.
set(APP_COMMENT "Watara Supervision, Gamate, GameKing, CreatiVision, Apple II, BBC Micro and Acorn Electron emulator")
set(APP_MIME application/zip)
# The console's screen: the window is a multiple of it before a game says its own.
set(APP_WINDOW 160 160)
# The game list's files (archives too), and what's looked for inside an archive.
set(APP_EXTENSIONS sv ws bin rom gk gk3 dsk do po nib woz 2mg ssd dsd fsd adf adm adl fdi uef m3u zip 7z)
set(APP_ARCHIVED sv ws bin rom gk gk3 dsk do po nib woz 2mg ssd dsd fsd adf adm adl fdi uef)
# The systems: each one's key (its folder setting is <key>_folder), name, and the folder names it's
# found by in the Games folder (its key and these, any case).
set(APP_SYSTEMS supervision gamate gameking creativision apple2 apple2gs bbcmicro electron)
set(APP_SYSTEM_supervision "Watara Supervision" svision "watara supervision")
set(APP_SYSTEM_gamate "Gamate" gamate "bit corporation gamate")
set(APP_SYSTEM_gameking "GameKing" gameking3 "timetop gameking" "timetop gameking 3")
set(APP_SYSTEM_creativision "CreatiVision" crvision "vtech creativision")
set(APP_SYSTEM_apple2 "Apple II" appleii "apple ii" "apple iie" "apple - ii")
set(APP_SYSTEM_apple2gs "Apple IIGS" appleiigs "apple iigs" "apple - iigs")
set(APP_SYSTEM_bbcmicro "BBC Micro" bbc bbcmaster "bbc micro" "bbc master" "acorn bbc micro" "acorn - bbc")
set(APP_SYSTEM_electron "Acorn Electron" "acorn electron" "acorn - electron")
# The keyboard's default keys, as SDL names them (NONE for none), in libretro's order: B, Y, Select,
# Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3. APP_BUTTON_NAMES names them in the menus,
# - for one the core doesn't use, and APP_BUTTON_ORDER lists them by libretro's numbers.
# Z and X are B and A, A and S their turbo buttons, 1 and 2 L2 and R2. L, R, L3 and R3 are the
# CreatiVision's 1, 2 and Reset keys and its keyboard on the screen, with no keys of their own: its games type on the keyboard.
set(APP_KEYS Z A BACKSPACE RETURN UP DOWN LEFT RIGHT X S NONE NONE 1 2 NONE NONE)
set(APP_BUTTON_NAMES B "Turbo B" Select Start "D-Pad Up" "D-Pad Down" "D-Pad Left" "D-Pad Right" A "Turbo A"
	"CreatiVision Key 1" "CreatiVision Key 2" L2 R2 "CreatiVision Reset" "CreatiVision Keyboard")
# A, B, their turbo buttons, Select, Start, the D-pad, L2 and R2, then the CreatiVision's keys.
set(APP_BUTTON_ORDER 8 0 9 1 2 3 4 5 6 7 12 13 10 11 14 15)
# Help texts that name the console's buttons and what the app draws over its picture.
set(APP_HELP_SWAP "Off: A is the right button, as on the consoles. On: A and B swap, and X and Y.")
