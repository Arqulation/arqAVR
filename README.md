# arqAVR

An emulator of the Arduboy and the Uzebox, as a libretro core and a standalone app. Games of
both run. docs/ROADMAP.md says where it stands.

- The Arduboy with its display's own refresh, scrolling, contrast and RGB light, and the FX's flash chip
- The Uzebox with two SNES pads or mice, the 128K SPI RAM and an SD card. A game whose file asks for a mouse gets one in port 1;
  for others, choose Uzebox Mouse as the port's device. Your own mouse moves it, and so do the left stick and the D-pad, with
  B and A as its buttons
- The picture turned a quarter, a half or three quarters, for games played with the screen on its side
- Greys that games make by flickering held still, screen colors, the left stick as the D-pad
- Saves, exact save states, RetroAchievements, soft patches
- Cheats: `0123:63`, an address in RAM and what to put there (2, 4 or 8 digits, the lowest byte first in memory);
  several are joined by `+`. The addresses are those RetroAchievements uses.

A Uzebox game that wants files on its SD card gets them from its `.zip`: whatever is zipped with the `.uze` (or `.hex`) is
on the card, under 8.3 names. A game that keeps its files inside its own `.uze` is on the card too, so leave the name its
author gave it. Or put an image of a whole card (256 KiB to 1 GiB) beside the game, `game.img` for `game.uze`.
Neither is ever written to: what a game writes is kept in its save, up to 128 KiB.

It comes with no games. The [releases](https://github.com/Arqulation/arqAVR/releases) have the core and the app for x86-64 and
64-bit ARM Linux, and the app for Android.

Known gaps:

- The colors, the display's rate and the sound follow the data sheets and schematics; none was compared with a real console.
- Files beside a game in a `.7z` aren't put on the Uzebox's SD card. Those in a `.zip` are.
- RetroAchievements' Hardcore mode isn't open to arqAVR yet, so achievements are earned in softcore.

To build it:

    git submodule update --init
    cmake -B build && make -C build -j2

Licensed under GPL-2.0-or-later (LICENSE).
