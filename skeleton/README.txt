MinUI Advance (MinUI-trimuismart) is a custom firmware for the TRIMUI Smart, built on MinUI by Shaun Inman. It adds Wi-Fi, Bluetooth audio (including AirPods), clock sync, arcade systems, updates over Wi-Fi, and more.

Source:
https://github.com/rockyseltzer/MinUI-trimuismart

Based on MinUI:
https://github.com/shauninman/minui

----------------------------------------
Installing

Use a reputable SD card. Write the release's SD card image (the .img file) to it with an image writer such as balenaEtcher or Raspberry Pi Imager; this replaces everything on the card. Put the card in the TRIMUI Smart and power on, and MinUI starts from the card. Put your games in the matching Roms folders and any BIOS files in the matching Bios folders.

Nothing is installed on the device itself: the TRIMUI Smart starts from the SD card, and MinUI never writes to the device's internal storage. Take the card out and the TRIMUI Smart boots its stock menu, unchanged.

----------------------------------------
Updating

Use Tools → Update MinUI, or copy everything from the new release zip to the root of the SD card, replacing what is there. Copying just its "MinUI.zip" also works, and updates the system only. Your games, saves, and settings are kept. MinUI installs the new "MinUI.zip" on the next boot.

----------------------------------------
Shortcuts

  Volume: SELECT + L or R
  Brightness: START + L or R
  Sleep: MENU (twice)
  Wake: MENU
  Force quit: hold MENU + START + SELECT for 3 seconds (ends a game or tool that has stopped responding; progress since the game last saved is lost)

----------------------------------------
Quicksave and auto-resume

MinUI creates a quicksave when powering off in-game, and the next time you power on it resumes from where you left off. The TRIMUI Smart has no POWER button: press MENU twice to put it to sleep before flipping the POWER switch.

After two minutes asleep, the TRIMUI Smart powers down: the LEDs blink, and MinUI has made the SD card read-only, so the POWER switch is safe to flip. If the switch goes off while the card is still in use, MinUI checks and repairs the card the next time it starts ("Checking the SD card", usually a few seconds).

----------------------------------------
Play time

The in-game menu shows how long you've played the game, at the bottom right. Only time spent playing counts, not menus or sleep. It's kept in "/.userdata/shared/.minui/playtime/".

----------------------------------------
Roms

The "Roms" folder has a folder for each system. You can rename these folders, but you must keep the uppercase tag in parentheses, which picks the emulator (for example, "Nintendo Entertainment System (FC)" could be renamed "NES (FC)").

When folders share the same display name (for example, "Game Boy (GB)" and "Game Boy (GBC)") they are combined into one menu item containing the ROMs from both.

Faster emulators for demanding games: Nintendo Entertainment System and Super Nintendo games can run on QuickNES or Snes9x 2002 instead. Both are lighter than the default cores and can help when a game slows down or crackles (especially with Bluetooth audio), at some cost in accuracy. Pick one for a game in its menu: Options → Frontend → Emulator. The change takes effect the next time the game starts, and the game keeps its saves; save states are kept per emulator.

Pico-8 carts (.p8 or .p8.png) go in "Pico-8 (P8)" and run on FAKE-08, a free reimplementation; the official Pico-8 is not needed.

Ports (games ported to the TRIMUI Smart) go in "Ports (PORTS)", which shows on the main menu once it has something in it. A port is either a start script (a .sh file) or a .pak folder with its own launch.sh. A start script runs from its own folder (also in $PORT_DIR) and draws to /dev/fb0 itself; keep its data in a folder starting with a "." (for example, ".mygame") so the menu hides it. Its output goes to "/.userdata/trimuismart/logs/PORTS.txt".

Arcade (CPS1, CPS2, NEOGEO) uses the split FB Alpha 2012 cores: ROMs must match the FB Alpha 0.2.97.29 era sets, not modern FBNeo sets. Run Tools → Arcade Names once after adding arcade games to show their full titles instead of zip names.

----------------------------------------
BIOS

MinUI is strictly BYOB (bring your own BIOS). Put each BIOS in the folder that matches the tag of its Roms folder (for example, "/Bios/GBA/" for "Game Boy Advance (GBA)"). File names are case-sensitive:

   A7800: 7800 BIOS (U).rom (optional)
     FDS: disksys.rom
      GB: gb_bios.bin (optional, plays the boot logo)
     GBA: gba_bios.bin
     GBC: gbc_bios.bin (optional, plays the boot logo)
    LYNX: lynxboot.img
  NEOGEO: neogeo.zip
   PCECD: syscard3.pce
     PKM: bios.min
  SEGACD: bios_CD_E.bin
          bios_CD_J.bin
          bios_CD_U.bin

----------------------------------------
Disc-based games

Sega CD games go in the "Sega CD (SEGACD)" folder and TurboGrafx-CD (PC Engine CD) games in the "TurboGrafx-CD (PCECD)" folder, each with its BIOS in the matching Bios folder. A single CHD file is the simplest. To launch a multi-file disc game directly, put its BIN and CUE files in a folder with the same name as the CUE file. MinUI launches the CUE file instead of opening the folder, for example:

  Lunar - The Silver Star (USA)/
    Lunar - The Silver Star (USA).cue
    Lunar - The Silver Star (USA) (Track 01).bin
    Lunar - The Silver Star (USA) (Track 02).bin

For multi-disc games, put all the discs' files in one folder with an M3U file of the same name as the folder, listing each disc's file on its own line, for example:

  Snatcher (USA)/
    Snatcher (USA).m3u
    Snatcher (USA) (Disc 1).chd
    Snatcher (USA) (Disc 2).chd

where the M3U file contains:

  Snatcher (USA) (Disc 1).chd
  Snatcher (USA) (Disc 2).chd

The in-game menu's Continue item then shows the current disc; press left or right to switch discs. All discs of a game share one set of save state slots.

----------------------------------------
Collections

A collection is a text file in the "Collections" folder at the root of the SD card, listing full paths to ROM, CUE, or M3U files in order, for example, "/Collections/Metroid series.txt":

  /Roms/Game Boy Advance (GBA)/Metroid Zero Mission.gba
  /Roms/Game Boy (GB)/Metroid II.gb
  /Roms/Super Nintendo Entertainment System (SFC)/Super Metroid.sfc
  /Roms/Game Boy Advance (GBA)/Metroid Fusion.gba

----------------------------------------
Display names

To override the name MinUI shows for a file, create a map.txt in the same folder: one line per file, `rom.ext`, a single tab, then `Display Name`. Start a display name with `.` to hide the file, for example:

  neogeo.zip	.Neo Geo BIOS
  mslug.zip	Metal Slug
  sf2.zip	Street Fighter II

----------------------------------------
Screen bezels

A bezel is a frame around the game. In the in-game menu, choose Options → Frontend → Screen Bezel. The option shows only for systems that have bezels, listed by name. Game Boy, Game Boy Color, Game Boy Advance, Game Gear, Atari Lynx, Neo Geo Pocket (and Color), Pico-8, Pokémon mini and WonderSwan (and Color) come with frames, each keeping the system's exact aspect ratio. While a bezel is on, Screen Scaling has no effect.

To add your own, put a 320x240 PNG in "/Emus/Bezels/<tag>/" (for example, "/Emus/Bezels/GB/My frame.png"). Make the area where the game goes fully see-through: MinUI finds the game's window from it, and scales the game to fill it.

----------------------------------------
Tools

  Arcade Names: give CPS-1, CPS-2, and Neo Geo games their full titles
  Battery: battery level graph
  Bluetooth: pair, connect, and play audio over Bluetooth
  Button Test: check that every button works
  File Browser: file manager
  Hardware: the chips in this TRIMUI Smart
  Set Clock: set the date and time
  Sync Clock: set the clock over Wi-Fi
  Update MinUI: download the latest MinUI Advance over Wi-Fi
  USB Storage: use the SD card as a USB drive on a computer
  Wi-Fi: connect to a Wi-Fi network

USB Storage: the TRIMUI Smart restarts and the SD card shows up on the computer as a drive. Eject the drive on the computer when you're done (or press B) and MinUI starts. A MinUI.zip copied to the card meanwhile installs straight away.

Update MinUI: needs Wi-Fi. If a newer release is out, it downloads it to the card as MinUI-update.zip, which installs the next time MinUI starts (it offers to restart right away). Your games, saves and BIOS files are kept. Updates wait until the battery is at 20% or the TRIMUI Smart is plugged in.

Bluetooth: pair a device with "Connect a device", then choose it again to connect. "Audio to Bluetooth" sends all sound to it. Wi-Fi keeps working alongside it. Expect about 200 ms of audio delay. Every boot starts with sound on the speaker. Deleting "/Tools/trimuismart/Bluetooth.pak" returns to the factory Bluetooth driver on the next boot.

----------------------------------------
Simple mode

MinUI has a simple mode that hides the Tools folder and replaces Options in the in-game menu with Reset. Create an empty file named "enable-simple-mode" (no extension) in "/.userdata/shared/".

----------------------------------------
Advanced

MinUI runs a user-authored shell script on boot if you place a file named "auto.sh" in "/.userdata/trimuismart/". Use Unix line endings (`\n`); Windows line endings (`\r\n`) will not work.

----------------------------------------
Thanks

To Shaun Inman, for MinUI.

To eggs, for his NEON scalers, years of top-notch example code, and patience in the face of endless questions.

To neonloop, for the original TRIMUI toolchain on which every MinUI toolchain is based, and for picoarch, the inspiration for minarch.

  https://git.crowdedwood.com

To Steward, for maintaining exhaustive documentation on a plethora of devices:

  https://steward-fu.github.io/website/

To the BlueZ and bluez-alsa projects, and to josegonzalez for minui-keyboard, minui-list, and minui-presenter.
