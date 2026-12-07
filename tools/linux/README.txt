ALEX KIDD IN MIRACLE WORLD RECOMP for Linux (x86-64)
====================================================

An unofficial fan project, not made, approved or supported by Sega. Run it at your own risk.

Alex Kidd in Miracle World (Sega Master System, 1986) as a native program for your computer: the game's own Z80
program, recompiled to native code, with widescreen, smooth motion at your screen's rate, shaders, 3D shadows,
Miracle Run (new levels every run) and the Arena (up to four players). No game files are included: you need your
own ROM of the game.


WHAT YOU NEED
- 64-bit x86 Linux with glibc 2.35 or later (Ubuntu 22.04 or later, Debian 12 or later, Fedora 36 or later,
  SteamOS 3 on the Steam Deck, Arch...), and graphics drivers for Vulkan or OpenGL 3.3.
- Your own ROM of Alex Kidd in Miracle World (USA, Europe) (Rev 1), a .sms file
  (SHA-1 6d052e0cca3f2712434efd856f733c03011be41c). This build plays that one only: the first release (no Rev)
  and the Japanese one are refused, with a message saying which ROM it is.


FIRST LAUNCH
1. Unpack the download anywhere you can write to (your home folder): tar xzf AlexKidd-linux-x86_64.tar.gz
   (Unpacking it on Windows, or copying the folder through a USB stick, can lose the files' permissions, and then
   nothing launches: unpack it on the Linux machine itself.)
2. Put your .sms file in the AlexKidd/roms folder.
3. Run AlexKidd.sh (or alexkidd) in the AlexKidd folder.

Other ways to give it the ROM: with no ROM in roms, it asks for one with a file dialog (where the desktop has one);
you can drop the .sms file on its window, or give it on the command line: ./AlexKidd.sh ~/path/to/rom.sms
It remembers the ROM it played last.

STEAM DECK
In Desktop Mode, unpack it (right-click the download in Dolphin > Extract > Extract archive here) and put your ROM
in AlexKidd/roms. Then Steam > Games > Add a Non-Steam Game to My Library > Browse, set the file type filter to
"All files", pick AlexKidd.sh in the AlexKidd folder, Add Selected Programs. Under its Properties > Compatibility,
"Force the use of a specific Steam Play compatibility tool" stays off (it's a native Linux game: Proton stops it
launching). Back in Game Mode, launch it from your Library with the default Gamepad layout.


CONTROLS
                    Keyboard                  Gamepad
  Move              arrow keys or WASD        d-pad or left stick
  Punch (button 1)  Z or J                    X or B (Xbox layout)
  Jump (button 2)   X, K or Space             A or Y
  Pause (items)     Enter or P                Start
  Rewind (hold)     C, L or R                 either trigger
  Menu              Esc                       View (Back) or Guide

F2 next shader, F3 3D shadows on or off, F4 widescreen, F5 smooth motion, F6 enhanced or original picture,
F7 save state, F8 load state, F9 or ` (the key under Esc) the 40 Year art or the original (a shoulder button too),
F10 frame rate, Tab (held) fast forward, F11, F or Alt+Enter fullscreen.


THE 40 YEAR ART (made on the first start)
The 16-bit remaster of the art, the 40 Year art, is made from the game's own art, so it can't come with the
program: the first time the game starts with your ROM, it makes it from your ROM, with a screen showing how
far it's got (about half a minute, once). It's kept in the AlexKidd folder as alexkidd16.pack. Picture > Art
(or F9) switches between it and the original art.


YOUR FILES
Settings (settings.ini), the save state, the 40 Year art and the rest are kept in the AlexKidd folder, because of
the portable.txt there. Delete portable.txt to keep them in ~/.local/share/mr-finster/alexkidd-recomp instead.


IF THE PICTURE DOESN'T SHOW
The game draws with Vulkan, and with OpenGL 3.3 if Vulkan can't start. To try OpenGL anyway:
  AK_GFX=opengl ./AlexKidd.sh


CREDITS
The game's code is recompiled from lhsazevedo's akmw disassembly; built with SDL, emu2413 (the FM music) and the
Fusion Pixel font (the menus' Chinese, Japanese and Korean letters): see LICENSES.txt.
