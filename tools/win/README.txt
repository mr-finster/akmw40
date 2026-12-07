ALEX KIDD IN MIRACLE WORLD RECOMP for Windows
=============================================

An unofficial fan project, not made, approved or supported by Sega. Run it at your own risk.

Alex Kidd in Miracle World (Sega Master System, 1986) as a native program for your computer: the game's own Z80
program, recompiled to native code, with widescreen, smooth motion at your screen's rate, shaders, 3D shadows,
Miracle Run (new levels every run) and the Arena (up to four players). No game files are included: you need your
own ROM of the game.


WHAT YOU NEED
- Windows 10 (1903 or later) or 11, 64-bit, with a graphics driver for Vulkan or OpenGL 3.3 (any recent one).
- Your own ROM of Alex Kidd in Miracle World (USA, Europe) (Rev 1), a .sms file
  (SHA-1 6d052e0cca3f2712434efd856f733c03011be41c). This build plays that one only: the first release (no Rev)
  and the Japanese one are refused, with a message saying which ROM it is.


FIRST LAUNCH
1. Unzip the AlexKidd folder anywhere (not inside Program Files).
2. Run AlexKidd.exe. It isn't signed, so Windows SmartScreen may warn the first time:
   click "More info", then "Run anyway".
3. It asks for your ROM: choose your .sms file. It remembers where it is, so you only do this once
   (move the file and it asks again).

Other ways to give it the ROM:
- put the .sms file in a folder named "roms" next to AlexKidd.exe (make the folder): it's found at the start;
- drop the .sms file on the game's window, or on AlexKidd.exe;
- cancelled the question? Press Enter in the window to be asked again.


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
far it's got (about half a minute, once). It's kept in the game's folder (below) as alexkidd16.pack. Picture > Art
(or F9) switches between it and the original art.


YOUR FILES
Everything stays in the AlexKidd folder: settings (settings.ini), the save state, the 40 Year art and a copy of the
ROM you chose (in roms). That's the portable.txt there. Delete portable.txt to keep them in
%APPDATA%\mr-finster\alexkidd-recomp instead.


IF THE PICTURE DOESN'T SHOW
The game draws with Vulkan, and with OpenGL 3.3 if Vulkan can't start. To try OpenGL anyway, open a Command
Prompt in the game's folder (type cmd in File Explorer's address bar there) and type these two lines:
  set AK_GFX=opengl
  AlexKidd.exe


CREDITS
The game's code is recompiled from lhsazevedo's akmw disassembly; built with SDL, emu2413 (the FM music), the
Fusion Pixel font (the menus' Chinese, Japanese and Korean letters) and the MinGW-w64 runtime: see LICENSES.txt.
