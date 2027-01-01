# Roadmap

An emulator of the small game systems built on Atmel's 8-bit AVR chips: the Arduboy (ATmega32U4) and
the Uzebox (ATmega644).

## Where it stands

Games of both systems run, as measured on 2026-12-26. The CPU matches the instruction set manual in every
result, flag and cycle count (avrtest), and binutils in every opcode (tests/decode.sh).

- **Arduboy:** the 547 files of the library ran 1000 frames each. Those that stayed blank or still are
  explained: level packs that ask for the earlier levels, a program that waits for a USB terminal, a sound
  demo without a picture, a build that stops itself in an endless loop, and one for the development kit,
  which is now supported. Its display's select and reset are swapped, and the first byte sent tells.
- **Arduboy FX:** the flash chip works (src/arduboy/w25q.c), and what a game writes there is saved after
  the EEPROM. The library's five files that need it all run. The chip starts with its select pin (PD1)
  driven high, as the FX's bootloader leaves it: one game never makes the pin an output itself.
- **Uzebox:** the 43 games of the RetroAchievements set ran 500 frames each, and all draw their picture.
  Three say they miss the SD card or a file on it, which the set doesn't have.
  The added SPI RAM (23LC1024) works, checked by a program of our own (tests/avr/spiram.c).
- Pictures and sound are the same on x86-64 and 64-bit ARM where both were run, and save states replay
  exactly in both RetroAchievements sets.

- The Arduboy's timers match the data sheet in 33 checks of a program of our own (tests/avr/timers.c), and
  its display's scan, scrolling, contrast and blending in 40 (tests/ssdtest.c).

- The Arduboy's RGB light shows as a glow along the picture's edge, a dot in its corner, or not at all. Its PWM and
  the program's own switching are averaged over each frame, checked in 9 steps by tests/avr/light.c.
- The Uzebox's colours are what its official schematic's resistors make (V5.0; another board of 2008 has the same):
  806, 1580 and 3160 ohms for red and green, 806 and 1580 for blue, into 75. Blue's most is 87% of red's, so white
  is slightly warm. The one FPGA core looked at gives blue its full strength, which is an option here.

Left in milestone 1: the sound listened to; and the half-clock bit of timer 4, which no game of the
RetroAchievements set was seen to use.

The display's refresh rate is 135 a second at the Arduboy library's settings. Its data sheet gives the oscillator
only for setting 8 (370 kHz). For 15, which the library uses, 570 kHz is taken from what owners measured and wrote on
the Arduboy forum: three displays at 134.7, 135.9 and 138.3 refreshes a second, and another owner's at 165 to 170
with a shorter precharge. Both come to about 570, if the first was at the library's precharge, which isn't said.
It is an RC oscillator, so real ones differ by some percent. One owner's notes have a pause of about 8 rows between
refreshes; the data sheet doesn't, so it isn't done.

The Uzebox's SD card is a standard capacity one, from the SD Association's Physical Layer Simplified Specification
9.10 (src/uzebox/sdcard.c), because the kernel's drivers address it by the byte. Its answers match in 34 checks
(tests/sdtest.c), and the kernel's four drivers read it, two of them writing too, in 25 checks of our own programs around them.
Its contents are the files zipped with the game, made into a FAT16 partition that fsck.fat finds no fault in
(src/cart/card.c), or an image beside the game. The game's own file is on that card too, and a game with files packed
into its .uze after the program gets a card for it alone, since it opens itself by name. One game was played with its
author's real files in both forms, loose and packed: it reads its levels, and a room changed in its editor is still
changed after a restart. What the specification leaves open and is chosen here: a command's
answer comes on the second byte, since one driver never looks at the first; a block follows after 4 bytes and a write
takes 64, where real cards take longer; CMD0 also turns the CRCs off. A 7z is read as a zip is.

A second plays from its author's own zip, which has the program as a .hex: one with 28 interrupt vectors
or more than 32 KiB is the Uzebox's. All 104 Arduboy games have 43, and all the Uzebox's but one 28, by their data sheets.

The SNES mouse follows the fullsnes document's wire format and the kernel's own use of it (src/uzebox/snesmouse.c), in 8 checks and
397 frames of movement by a program of our own (tests/avr/mouse.c). The kernel's two demos that use it, built from its source,
find it, move by it and take its clicks. Its two faster sensitivities speed the ball up by curves nobody published, so here
all three count the same. It is moved by the frontend's mouse, the left stick or the D-pad, in the app's netplay too.

A pad's line stays low once its 16 bits are sent, as the kernel and fullsnes both say, which tells a program that one is there.
Until after 0.1 it went high, so programs that ask were told no pad was plugged in.
Against 0.1, 400 frames of each game of both sets are the same but for 16 of the Uzebox's, which note the pads or run a few cycles
apart; six of those, two that differed oddly among them, look the same after 1500 frames.

A .uze's header can ask for a mouse and for the screen to be turned or mirrored, and all are done by default. The picture is
mirrored first and turned after; the format's makers don't say which, and no game here asks for both.
Turned pictures have the right shape in the app and in RetroArch, and the Arduboy's D-pad turns with its picture.

The Uzebox's keyboard adapter follows the notes, firmware description and schematic its makers published (src/uzebox/keyboard.c). A
program of our own takes 27 scan codes from it as they were typed (tests/avr/keyboard.c), and the kernel's own keyboard driver
reads the right characters. Left out: what the keyboard says as it is switched on, and the adapter's answer to being asked what
it is, which its published firmware doesn't give either.

The Uzebox's states are version 3 since the keyboard; older ones load, with the mouse and keyboard at rest. The Arduboy's are
still version 1, and a linked pair's hold both machines and the bus.

Two Arduboys can be linked by I2C (src/arduboy/twi.c), run turn by turn in steps shorter than a byte takes. The status codes both
sides see match the data sheet's tables in a program of our own (tests/avr/link.c). The one game of the RetroAchievements set
that uses the link connects, agrees on who starts, and gives one side the turn. Bytes go whole. Two that start
at once are arbitrated, in 6 contests by the same program; what counts as at once, half a bit, is a choice, as the data sheet gives no time. The second's save is a file of its own in the frontend's save folder, "GAME (Arduboy 2).srm", and
starts as a copy of the first's.

The SSD1309 and SH1106 screens follow their data sheets, in 10 checks (tests/ssdtest.c). No game here is built for either, so
neither has been seen with one. The SSD1309's oscillator is given for one setting only, and its other steps are taken to be the SSD1306's.

GDB was tried with a small program on each machine: breakpoints, stepping, the call stack, arguments, registers, a changed variable
and a watchpoint. Reading an I/O register shows what is stored there, and not what the program would read. Watchpoints are for
writes only, and a write of the same value isn't seen.

Left in milestone 2: the sound listened to.

The Uzebox's window was measured over the 43 games of the RetroAchievements set: 224 lines from line 27, and
1464 cycles from cycle 289, which holds every game's picture but the last 3 or 4 lines of two that sit lower.

RetroAchievements: all 147 games of both sets hash to entries of its public list, the two .arduboy packages by the
.hex and .bin files in them (app/hooks.c, on Arqulators' cheevosHash hook). The Uzebox's RAM starts at the chip's
100h, as the libretro core before this one gives it.

The Uzebox's lines are 1820 cycles in every game but five, over the 43 of the set. Four of those (two of them with frames of
another length than 262 lines) draw lines of 1818: they were linked with -mrelax, which turned the kernel's two CALLs a
line into RCALLs, a cycle shorter each. None of the four has a CALL that an RCALL could reach, all 39 others do, and the
kernel's own notes say that -mrelax breaks its timing. A real console would run them so too. The fifth is under Timing
questions. A few games also move the sync within a line, by whole steps that cancel out. The core gives the frontend as many
sound samples as each frame really made, so a frame of another length keeps its pitch.

Run-ahead, rewind and netplay were tried with the app and the core. Two frames of run-ahead leave the RAM, the save and
the sound of all 147 games as a plain run has them, 400 frames of each with buttons pressed. In the app, rewinding
goes back through exactly the frames that were played, and two copies playing one game over the network agree at
all 439 checks of their state, on both systems. That was on one machine.
Netplay compares states byte by byte, so a state must be the same bytes after a load as after a run: about 1 check in
40 failed until the CPU's next event was worked out at a frame's end too. All 147 games now save the same bytes again
after a load, at each of 250 frames.

Over a relay that delays the connection, an Arduboy and a Uzebox game agreed at all of 920 checks between them: direct, 20 to 30 ms
each way, 60 to 80 ms, 80 to 120 ms with one message in 50 held 250 ms more, and one cut after 15 seconds. All ran at full
speed but the worst, which waited for the other player often enough to lose about 15% of its frames. After the cut both
players' games ran on, each told that the other had left.

The app's netplay carries the keyboard and the mouse, and the host's port devices with them. Typing and mouse moves at random
gave the same states on both sides at every check: two copies on one computer, an x86-64 computer with an ARM handheld over
Wi-Fi, and the app joining RetroArch. A network that goes silent without closing is noticed after about 15 seconds.

The keyboard's state once broke the rule above: loading it made a resting counter 1, and netplay found every Uzebox game out of
step. tests/coretest.c now looks at the bytes of a state after it is loaded, and again 120 frames on.

Each night that main has changed, GitHub builds the cores, AppImages and APK (.github/workflows/nightly.yml).

0.1, the first release, came out on 2026-12-30. A release's files are built the same way when it is published (release.yml). A trial build's AppImages and cores show both
systems' pictures on an x86-64 mini PC and a Retroid Pocket 5, in the app and in RetroArch. On an RK3566 the core runs in
RetroArch and the app runs, both without a screen: its graphics driver crashes on a hidden desktop, with RetroArch's own menu
too. The app, drawing in software, makes 66 frames a second there with a Uzebox game and 102 with an Arduboy one. The APK
hasn't been tried. A changed save is
written in the background, looked for every 300 frames: that frame took 86 ms on the RK3566 before, once 20 seconds with other
programs using the device, and now 15 ms even when the card takes 3 seconds.

An achievement was earned in a real session: on a Retroid Pocket 5, the app signed in, the server knew the Uzebox game by its hash, and
ordinary button presses earned its first achievement in softcore. The server doesn't know this emulator yet, so it gives no hardcore unlocks.

As its sibling emulators do, it has cheats, soft patches, screen colors and the
left stick as the D-pad.

Speed: the program runs in blocks, straight lines of instructions worked out when the game loads. A block that ends before anything
else can happen runs with nothing looked at in between, and flags that are set again before anything can see them aren't worked
out. The results are the same to the cycle: 3,000 random programs end the same as one instruction at a time does (avrtest). On
an RK3566 it made four Arduboy games 8 to 51% faster and six Uzebox games 24 to 33%. The figures below are from before it.

The game's flash is taken apart into instructions once, when it loads, and the port the Uzebox's
picture goes out of has a path of its own; on an RK3566 that made seven Uzebox games 43 to 55% faster. They
run there at 129 to 157 frames a second and three Arduboy games at 204 to 882, so no recompiler is needed.
Frames that run-ahead and online play hide aren't drawn, which also keeps them out of the Arduboy's
automatic blend: two of 104 games had wrong greys with run-ahead before. With one frame of run-ahead, 42 of 43
Uzebox games make 64 to 88 frames a second there and the slowest 59.9.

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

- **Writing a counter takes the place of its count, settled.** Both data sheets say a write "has priority over all counter
  clear or count operations", and an Arduino Uno reads back 0 in the cycle after 0 is written, by a report to another
  emulator's authors. The kernel's video mode that restarts timer 1 while it runs agrees: five games had one line of 1819
  a frame before and have none now. One game with a video mode of its own now has one line of 1821,
  and a real console would too: its path from one sync to the next, added up from the manual, is 2 + 241 cycles to a write of 346 and
  1578 more to the count of 104 that the kernel's notes have at the sync. The kernel's own modes write 101 three cycles before that 104,
  which fits only if a written count is there as the write ends. 347 would have made it 1820.
- **Calls and returns: 4 cycles, settled.** The data sheets of both chips count the cycle of a third
  return address byte (CALL 5, RET 5, RCALL and ICALL 4, an interrupt 5), which only chips with more than
  128K of flash have. The instruction set manual gives 4, 4 and 3 for a 16-bit program counter. The
  Uzebox's games decide it: their code times the sync itself while it draws, and with the manual's
  figures its pulses are 68 and 136 cycles and its lines 1820, as the kernel says they are on the real
  machine. With the data sheets' the pulses are 137 and the lines 1826. (uzerun -s; AVR_PC_EXTRA has the
  other figures.).

## 1. The AVR core and the Arduboy

1. Every instruction of the ATmega32U4 and ATmega644, with exact cycles, from Atmel's instruction set
   manual. A test program checks each result, each flag and each count against the manual.
2. Interrupts and their entry time, timers 0, 1, 3 and 4, SPI, EEPROM, the ADC (games seed their random
   numbers from it), the PLL and enough of USB for programs that wait on it, sleep and the watchdog.
3. The SSD1306: commands, addressing modes, contrast, inversion, scrolling, and its own scan rate.
4. Buttons, the speaker's two pins, the RGB LED.
5. EEPROM saves, and EEPROM's write time.
6. Blending of frames for games that flicker to make greys: an option. Of the library's 547 files 7 do it
   strongly, and 4 refreshes suits nearly all of them, so by default it is 4 while a game flickers, else none.
   Its greys, and the contrast, are light as the eye adds it up, made a screen's levels by gamma 2.2.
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

- States exact in run-ahead, rewind and netplay. A damaged one is made safe: thousands with bytes changed at
  random ran on under the memory and undefined behaviour checkers (tests/statefuzz.c).
- RetroAchievements: rcheevos' map of the Arduboy (registers and RAM at 0, EEPROM at 0x80000000) is what
  the core gives. For the Uzebox it says 4K of "System RAM" at 0; the core gives the RAM without the
  registers, to be checked against a real set.
- How rcheevos hashes a package and a .hex, checked against what the app and RetroArch hand over.

## 5. Speed

Done for the RK3566 with the block interpreter alone, run-ahead included (Speed, above). A recompiler only if a
slower machine needs one, laid out as arqGBA's.

## Sources

Kept outside the repository, in arqAVR-refs: the instruction set manual (DS40002198B), the data sheets
of the ATmega32U4 (7766J), ATmega644 (2593), SSD1306, W25Q128JV and 23LC1024, the Uzebox's schematics,
and the Arduboy2 library and Uzebox kernel (GPL-3.0-or-later), which are read and never copied. Missing:
the AD725's data sheet, whose sites refuse the download.

Each point above from general knowledge is checked against a document before it is relied on. Other
emulators show where to look and are never copied.

## The Uzebox's Wi-Fi adapter

An ESP8266 on USART0 with its reset at PD3 (src/uzebox/esp8266.c), by Espressif's ESP8266 Non-OS AT Instruction Set 3.0.4 and its
AT Command Examples; the serial port is the ATmega644 data sheet's section 17 (usart.c), and runs for every game. It starts at 115200,
the manual's default. Out of scope, and refused with ERROR: UDP, SSL, being a server or an access point.

- The manual gives no times, so these are chosen: ready 0.3 s after a reset, its network's address 3.5 s after, an answer after 1 ms.
  The boot ROM's own message, at 74880 baud, is left out.
- A state has each connection's place in its two streams, and net.c keeps the last 64K of both. So rewinding and run-ahead go through
  the same bytes again and nothing is sent twice. A state from another session finds its connections closed.
- It is out in netplay, where each device runs the console and the network would answer each differently.
- One published game has code for it, for a score server. It asks for a bare `AT+CWJAP` to answer OK, and gives a link number with
  CIPMUX=0; by the manual both are errors, so it never connects. Its server didn't answer on 2026-12-31 either.
- Tested by tests/wifitest.c, and by the console makers' own telnet, setup and computer programs, built from their sources, against a
  server on the same machine.
