# MinUI Advance

A fork of [MinUI](https://github.com/shauninman/MinUI) for the **TRIMUI Smart** (`trimuismart`), adding arcade support, Wi-Fi, Bluetooth audio, cheats, clock sync, and updates over Wi-Fi. It boots straight from the SD card, with its own system on the card.

> [!NOTE]
> This fork only targets the original TRIMUI Smart (Allwinner S3, 320×240). If
> you have a different handheld, use [upstream MinUI](https://github.com/shauninman/MinUI).

<table><tr>
<td valign="middle"><img src="assets/trimui-smart.jpg" width=380 /></td>
<td valign="middle"><img src="assets/trimui-smart-internals.jpg" width=380 /></td>
</tr></table>

## What This Fork Adds

| Feature | Summary |
| --- | --- |
| **Arcade** | Neo Geo, CPS-1, and CPS-2 via split FB Alpha cores, with automatic BIOS handling |
| **Arcade Names** | Turns cryptic ROM filenames (`mslug.zip`) into real titles, on the device (**Tools → Arcade Names**) or on a computer |
| **Battery Graph** | See what the battery actually does over time, with a runtime estimate |
| **Bluetooth** | Scan, pair, connect, and route all audio to a speaker or headphones—including AirPods |
| **Cheats** | RetroArch-format `.cht` files, toggled per code from the in-game menu |
| **Sync Clock** | The Smart has no RTC—set the clock from NTP so it survives a power cycle |
| **Update MinUI** | Download and install the latest release over Wi-Fi |
| **USB Storage** | Use the SD card as a USB drive on a computer, without taking it out |
| **Wi-Fi** | Scan, pick a network, type the password on an on-screen keyboard, auto-connect on boot |
| **Ports** | A `Roms/Ports (PORTS)` folder for games ported to the TRIMUI Smart |
| **Screen Bezels** | A frame around the game, with the game scaled to fill its window |
| **Play Time** | The in-game menu shows how long you've played each game |
| **Emulator per game** | Run one NES or SNES game with the lighter core, without moving it to another folder |
| **Safe power-off** | The SD card goes read-only before the LEDs blink, and is checked and repaired after an unclean power cut |
| **Force quit** | Hold MENU + START + SELECT for 3 seconds to end a game or tool that has stopped responding |

Everything else behaves like upstream MinUI: no themes, no boxart, no settings to fiddle with.

## Supported Consoles

Chosen for what this single-core 320×240 handheld runs well and what fits its
D-pad, A/B/X/Y, and L/R buttons:

- Atari 7800
- Atari Lynx
- Famicom Disk System
- Game & Watch
- Game Boy
- Game Boy Advance
- Game Boy Color
- Neo Geo Pocket (and Color)
- Nintendo Entertainment System
- Pico-8 (FAKE-08; `.p8` and `.p8.png` carts)
- Pokémon mini
- Sega CD
- Sega Game Gear
- Sega Genesis
- Sega Master System
- Sega SG-1000
- Super Nintendo Entertainment System
- TurboGrafx-16
- TurboGrafx-CD
- WonderSwan
- WonderSwan Color

NES and SNES also have lighter cores for demanding games, QuickNES and Snes9x
2002. Pick one for a game in its menu: **Options → Frontend → Emulator**.

**Arcade** *(added by this fork)*

| System | Folder | Core |
| --- | --- | --- |
| CPS-1 | `Roms/CPS-1 (CPS1)` | `fbalpha2012_cps1` |
| CPS-2 | `Roms/CPS-2 (CPS2)` | `fbalpha2012_cps2` |
| Neo Geo | `Roms/Neo Geo (NEOGEO)` | `fbalpha2012_neogeo` |

> [!IMPORTANT]
> These are the **split** FB Alpha cores (roughly FBA 0.2.97.29). ROMs must match
> that vintage—a modern FBNeo set will not load. A single unified "Arcade"
> folder is **not** supported; put each system's ROMs in its own folder above.

---

## Arcade Setup

### Controls

**CPS-1 / CPS-2** use all six buttons, laid out like an arcade cabinet:

|  | Light | Medium | Heavy |
| --- | --- | --- | --- |
| **Punch** | `Y` | `X` | `L` |
| **Kick** | `B` | `A` | `R` |

**Neo Geo** uses its native four buttons: `A` `B` `X` `Y`.

No configuration needed—these are the cores' defaults.

### Game Names

Arcade ROMs are named things like `mslug.zip` and `ssf2t.zip`. MinUI reads a
`map.txt` in each ROM folder to display real titles instead. Run **Tools →
Arcade Names** on the device to write one for every CPS-1, CPS-2, and Neo Geo
folder, using a name list bundled in the tool.

Run the script once per arcade folder. It reads the `.zip` files already there, looks up
their titles in FB Alpha's gamelist (downloaded automatically), and writes
`map.txt`. It **only writes names**—it never moves, renames, or deletes a ROM.

### Neo Geo BIOS

Put `neogeo.zip` in **`Bios/NEOGEO/`** and forget about it.

The upstream core only looks in the ROM folder; this fork patches it to fall
back to the BIOS folder, which keeps `neogeo` out of your game list. A
`neogeo.zip` in the ROM folder still works and is used first.

---

## Cheats

Drop RetroArch-format `.cht` files in `Cheats/<SYSTEM>/`, named to match the ROM:

```
Cheats/GB/Super Example World.cht
```

In-game, open the menu and go to **Options → Cheats**. Each code is listed with
its description and toggles `OFF` / `ON`. Changes apply immediately, and your
choices are remembered per game.

> [!TIP]
> Filenames are matched flexibly—with or without the ROM extension, with or
> without region tags like `(USA)`, and honoring the display names in `map.txt`.
> Most cheat packs work as-is.

---

## Screen Bezels

In-game, open the menu and go to **Options → Frontend → Screen Bezel**. Game
Boy, Game Boy Color, Game Boy Advance, Game Gear, Atari Lynx, Neo Geo Pocket
(and Color), Pico-8, Pokémon mini, and WonderSwan (and Color) come with frames:
thin bars around a window with exactly the system's aspect ratio, as large as
fits. The option only appears for systems that have one, and lists them by
name.

To add your own, drop a 320×240 PNG in `Emus/Bezels/<SYSTEM>/`:

```
Emus/Bezels/GB/My frame.png
```

Make the area where the game goes fully transparent. MinUI finds that window on
its own and scales the game to fill it, so it can be any size. The frame sits on
its own display layer and the display hardware does the scaling, so a bezel
costs no emulation speed. While a bezel is on, **Screen Scaling** has no effect.

---

## Tools

### Battery Graph

**Tools → Battery**

The launcher samples the battery level in the background, and this shows it as a
graph over time—with a time axis and an estimate of how much runtime is left.
Useful for actually knowing what your battery does under load, rather than
guessing from a four-bar icon.

### Bluetooth

**Tools → Bluetooth**

Scan, pair, and connect a Bluetooth speaker or headphones, then flip **Audio to
Bluetooth** to send everything—games, menus, the lot—to it. Turn it off and
audio returns to the built-in speaker. The volume buttons control Bluetooth
playback as well as the built-in speaker.

> [!NOTE]
> **AirPods Pro work**, but need two steps the first time: choose **Connect a
> device** to pair (hold the case button until the light flashes white), then
> choose it again to connect. After that it connects in one step.
>
> This fork ships **BlueZ 5.66** and **bluez-alsa v4**, built from source and
> started at boot from the SD card, because the stock firmware's BlueZ 5.54
> cannot complete A2DP negotiation with AirPods. Nothing in the stock system is
> replaced—**delete `Tools/trimuismart/Bluetooth.pak` to go back to the
> factory Bluetooth driver** (takes effect on the next boot). Wi-Fi and
> Bluetooth audio work at the same time; the radio shares its one antenna
> between them. Every boot starts with sound on the speaker.

> [!WARNING]
> **Latency is roughly 200 ms.** That's inherent to A2DP plus the receiving
> device's own buffering, not something this fork can fix. Fine for menus, RPGs,
> and slower games; **not recommended for anything twitchy.**

> [!WARNING]
> **Audio may stutter on CPU-heavy systems.** The S3 has a single core doing both
> emulation and SBC encoding. Game Boy and Game Boy Color are clean; NES, SNES,
> and arcade can pop or stutter over Bluetooth.

### Sync Clock

**Tools → Sync Clock**

The TRIMUI Smart has **no real-time clock**—no battery-backed RTC—so it has
no idea what time it is when you power it on. Out of the box it starts at
January 1, 1970 and stays there.

This tool sets the clock from an NTP server over Wi-Fi and saves it, so the
correct time is restored on the next boot. Sync it once and you're set; sync
again whenever it drifts.

> [!NOTE]
> The clock runs in **UTC**—MinUI sets the system clock with `date -u`, so no
> timezone offset is applied.

> [!IMPORTANT]
> Connect to Wi-Fi first (**Tools → Wi-Fi**). This tool doesn't turn the radio on
> for you—if there's no connection it will say so and exit.

### Wi-Fi

**Tools → Wi-Fi**

Scan for networks, pick one, and type the password on an on-screen keyboard.
Credentials are saved, so it reconnects on its own next time. Turn on **Start on
boot** and Wi-Fi comes up automatically at every boot.

### Update MinUI

**Tools → Update MinUI**

Checks this repository's latest release over Wi-Fi. If it's newer than what's
installed, it downloads the release zip to the card, checks it against GitHub's
SHA-256, and offers to restart and install it. Games, saves, and BIOS files are
kept. An update waits until the battery is at 20% or the TRIMUI Smart is
plugged in, since the POWER switch cuts power at once.

### USB Storage

**Tools → USB Storage**

Restarts the TRIMUI Smart as a USB drive, so a computer can copy games and
files to the card without taking it out. Eject the drive on the computer (or
press `B`) and MinUI starts again.

### Other tools

- **Battery**: the battery graph described above.
- **Button Test**: checks that every button works.
- **File Browser**: a file manager for the card.
- **Hardware**: the chips in this TRIMUI Smart, read from the device itself.
- **Set Clock**: sets the date and time by hand.

---

## Other Improvements

- **Overclock**—in-game **Options → Frontend → Overclock**: Off (1200 MHz),
  Auto (the default; scales with load from a per-system floor up to 1440 MHz),
  Enhanced (1440 MHz), and Unleashed (1536 MHz). Unleashed runs the CPU at a
  higher voltage, so it uses the most battery; not every board is stable there.
  Use Enhanced if games crash on Unleashed.
- **Low-battery LED**—the red LED double-flashes at 10 percent battery, even while
  the screen is asleep.
- **Japanese and other CJK game names**—the UI font renders Chinese, Japanese, and
  Korean characters, so ROMs with native-script filenames display properly
  instead of as empty boxes.
- **Scrolling titles**—long game names scroll (marquee-style) when highlighted,
  instead of being cut off mid-word.
- **Safe power-off**—after two minutes asleep the TRIMUI Smart powers down:
  everything still writing to the SD card is stopped and the card is remounted
  read-only before the LEDs start blinking, so flipping the POWER switch can't
  cut a write in half. If the switch goes off while the card is in use, the
  next start checks and repairs it first (dosfstools' `fsck.fat`, usually a
  few seconds).
- **Force quit**—hold MENU + START + SELECT for 3 seconds to end a game or tool
  that has stopped responding and return to the menu (progress since the game
  last saved is lost).
- **Play time**—the in-game menu shows how long you've played the game (only
  time spent playing counts), kept in `.userdata/shared/.minui/playtime/`.
- **Emulator per game**—in a NES or SNES game's menu, **Options → Frontend →
  Emulator** switches that one game to QuickNES or Snes9x 2002 (or back), from
  the next launch. The game keeps its saves, so there are no separate ROM
  folders for these cores.

---

## Installing

Each release has two files:

- `MinUI-trimuismart-<date>-<n>.img`, an SD card image, for a new install.
- `MinUI-trimuismart-<date>-<n>.zip`, the same release as an update.

To install:

1. Write the `.img` to an SD card with an image writer such as balenaEtcher or
   Raspberry Pi Imager. This replaces everything on the card.
2. Put the card in the TRIMUI Smart and power on. MinUI starts from the card.
3. Copy your games into the matching `Roms` folders and any BIOS files into the
   matching `Bios` folders, with the card in a computer or with
   **Tools → USB Storage**.

**Nothing is installed on the device itself.** The TRIMUI Smart starts from
the SD card before its own storage, and MinUI never mounts or writes that
storage. MinUI's system runs from a read-only file on the card, with changes
kept in RAM; settings, saves, and Bluetooth pairings are saved on the card.
Take the card out and the TRIMUI Smart boots its stock menu, unchanged.

**Updating** keeps games, saves, and settings. Any one of these works:

- **Tools → Update MinUI** downloads the latest release over Wi-Fi and installs
  it when the TRIMUI Smart restarts.
- Copy the release zip's contents to the root of the card, replacing what's
  there. The new `MinUI.zip` installs at the next start.
- Copy just the zip's `MinUI.zip` to the root of the card. This updates the
  system without touching the `Bios`, `Roms`, `Emus`, or `Tools` folders.

The zip's `README.txt` covers BIOS file names, disc games, collections, and the
button shortcuts.

---

## Credits

Built on [**MinUI**](https://github.com/shauninman/MinUI) by Shaun Inman (GPL-3.0).

- Arcade emulation via the [**FB Alpha**](https://github.com/libretro/fbalpha) split cores.
- [**BlueZ**](http://www.bluez.org/) (GPL-2.0) and [**bluez-alsa**](https://github.com/arkq/bluez-alsa) by arkq (MIT), cross-compiled for this platform.
- The CJK font and the Wi-Fi engine (`generic_wifi.c`) are adapted from [**NextUI**](https://github.com/LoveRetro/NextUI) (GPL-3.0).
- The UI binaries (`minui-keyboard`, `minui-list`, `minui-presenter`) are josegonzalez's, cross-compiled for this platform (MIT).
- The screen bezels use logos and colours from [**Covarr's Bezel-Bezels**](https://github.com/Covarr/covarr-bezel-bezels), on the layout of the frames from [**Quark**](https://github.com/cobaltgit/Quark) by cobaltgit (GPL-3.0); the Pico-8 and Pokémon mini frames are Quark's.
- The SD card check uses `fsck.fat` from [**dosfstools**](https://github.com/dosfstools/dosfstools) (GPL-3.0).
- The safe power-off, card check, force quit, play time and per-game emulator
  ideas come from [**CrossMix-OS**](https://github.com/cizia64/CrossMix-OS) by cizia64 (GPL-3.0).
- `Wifi.pak` is adapted from [**minui-wifi-pak**](https://github.com/josegonzalez/minui-wifi-pak) by josegonzalez (MIT).
- `Cheat Downloader.pak` is [**nextui-cheat-downloader-alt**](https://github.com/nborodikhin/nextui-cheat-downloader-alt) by nborodikhin (MIT), patched for this platform.
