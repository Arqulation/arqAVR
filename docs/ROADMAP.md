# Roadmap

An emulator of the small game systems built on Atmel's 8-bit AVR chips: the Arduboy (ATmega32U4) and
the Uzebox (ATmega644).

## Where it stands

Arduboy games run. The CPU matches the instruction set manual in every result, flag and cycle count
(avrtest), and binutils in every opcode (tests/decode.sh). On 2026-12-26 the 104 games of the
RetroAchievements set each ran 1200 frames with buttons pressed: 102 draw changing pictures, the pictures
and sound are the same on x86-64 and 64-bit ARM, and every save state replays exactly. The other two are a
game for the FX, which waits for its flash chip, and one whose picture was blank when the run ended.
The Uzebox has no machine around its CPU yet: its picture is black.

Left in milestone 1:

- the rest of the library (about 440 games) run and looked at;
- the sound listened to, and its timers tested by programs of our own (gcc-avr);
- the display's scan rate, then the blending option for games that flicker to make greys;
- the display's scrolling commands, the RGB LED, and the half-clock bit of timer 4;
- the watchdog's and USB's finer points, if a game needs them.

## Decisions

- **One AVR core, both chips.** Instructions and their cycles in `src/avr`, included once for each
  machine with its bus and its chip's differences as macros (arqulators' docs/STRUCTURE.md). It stays
  here until a second emulator has an AVR, then moves to Arqulators.
- **On-chip parts are caught up, not stepped.** Timers, SPI, USART, EEPROM and the display work out their
  state from the cycle count when the program looks or when an interrupt is due. The result is what
  stepping each cycle gives.
- **One emulated clock.** Nothing takes the host's time. A state is one flat struct for each machine.
- **The Arduboy's frame** is 266,667 cycles (59.99993 a second), since the machine has none of its own.
- **The Uzebox's frame** is meant to follow the sync the program makes; 262 lines of 1820 cycles is the
  start.
- **An .arduboy package** holds a build for each board. The FX's is taken, then the first Arduboy's,
  then whatever is first.

## Timing questions

- **Calls and returns.** The data sheets of both chips count the cycle of a third return address byte
  (CALL 5, RET 5, RCALL and ICALL 4, an interrupt 5), which only chips with more than 128K of flash have.
  The instruction set manual gives 4, 4, 3 for a 16-bit program counter, and the Uzebox's kernel, timed
  by hand for the real machine, counts a call as 4 and its return as 4. The core follows the manual;
  AVR_PC_EXTRA has the other. An interrupt's 4 cycles follow from the same reasoning and are to be
  checked against the Uzebox's sync, whose lines must come to 1820 cycles.

## 1. The AVR core and the Arduboy

1. Every instruction of the ATmega32U4 and ATmega644, with exact cycles, from Atmel's instruction set
   manual. A test program checks each result, each flag and each count against the manual.
2. Interrupts and their entry time, timers 0, 1, 3 and 4, SPI, EEPROM, the ADC (games seed their random
   numbers from it), the PLL and enough of USB for programs that wait on it, sleep and the watchdog.
3. The SSD1306: commands, addressing modes, contrast, inversion, scrolling, and its own scan rate.
4. Buttons, the speaker's two pins, the RGB LED.
5. EEPROM saves, and EEPROM's write time.
6. Blending of frames for games that flicker to make greys: an option. Its default is decided once the
   scan rate is right and the games that do it are counted.
7. The library run in full: which games start, which don't and why.

## 2. The Uzebox

1. The ATmega644's parts: timers 1 and 2, SPI, USART, EEPROM, watchdog.
2. The picture, from the port writes at their exact cycles, and sync found in the signal.
3. The resistors' colours and the AD725's part in them.
4. Sound from the timer's PWM; the SNES pads.
5. The SD card and SPI RAM, for the programs that use them.

## 3. Arduboy FX

The serial flash, with its data and its save block. The library has games that need it, both loose
(fxdata.bin beside the program) and in packages, and the RetroAchievements set has both packages.

## 4. States and achievements

- States exact in run-ahead, rewind and netplay, and a damaged one refused or made safe.
- RetroAchievements: rcheevos' map of the Arduboy (registers and RAM at 0, EEPROM at 0x80000000) is what
  the core gives. For the Uzebox it says 4K of "System RAM" at 0; the core gives the RAM without the
  registers, to be checked against a real set.
- How rcheevos hashes a package and a .hex, checked against what the app and RetroArch hand over.

## 5. Speed

The interpreter measured on an RK3566, the Uzebox first: it runs 28.6 million cycles a second and
rarely sleeps. A recompiler only if that isn't enough, laid out as arqGBA's.

## Sources

Kept outside the repository, in arqAVR-refs: the instruction set manual (DS40002198B), the data sheets
of the ATmega32U4 (7766J), ATmega644 (2593), SSD1306, W25Q128JV and 23LC1024, the Uzebox's schematics,
and the Arduboy2 library and Uzebox kernel (GPL-3.0-or-later), which are read and never copied. Missing:
the AD725's data sheet, whose sites refuse the download.

Each point above from general knowledge is checked against a document before it is relied on. Other
emulators show where to look and are never copied.
