ALEX KIDD IN MIRACLE WORLD RECOMP for Mac
=========================================

An unofficial fan project, not made, approved or supported by Sega. Run it at your own risk.

Alex Kidd in Miracle World (Sega Master System, 1986) as a native program for your computer: the game's own Z80
program, recompiled to native code, with widescreen, smooth motion at your screen's rate, shaders, 3D shadows,
Miracle Run (new levels every run) and the Arena (up to four players). No game files are included: you need your
own ROM of the game.


WHAT YOU NEED
- macOS 10.13 (High Sierra) or later, on Apple silicon or Intel. It draws with Metal.
- Your own ROM of Alex Kidd in Miracle World (USA, Europe) (Rev 1), a .sms file
  (SHA-1 6d052e0cca3f2712434efd856f733c03011be41c). This build plays that one only: the first release (no Rev)
  and the Japanese one are refused, with a message saying which ROM it is.


FIRST LAUNCH
1. Unzip the download. You get a folder named AlexKidd, with Alex Kidd.app, portable.txt and roms in it.
2. MOVE THE AlexKidd FOLDER OUT OF DOWNLOADS FIRST, with Finder, before you open the app the first time: drag it
   to your Applications folder, your Documents, the Desktop, anywhere but Downloads. A downloaded app that is opened
   where it was unzipped is run by macOS from a hidden, read-only copy (App Translocation), and then it can't see
   the roms folder or portable.txt beside it: your settings and the 40 Year art go to your Library instead, and a ROM
   put in roms isn't found. Moving the folder with Finder once is all it takes.
3. Open Alex Kidd.app. It isn't notarised, so the first time, right-click (or Control-click) it and choose Open, then
   Open again. On macOS 15 or later: open it once, then go to System Settings > Privacy & Security and choose
   Open Anyway.
4. It asks for your ROM: choose your .sms file. It remembers where it is, so you only do this once
   (move the file and it asks again).

Other ways to give it the ROM:
- put the .sms file in the roms folder next to Alex Kidd.app: it's found at the start;
- drop the .sms file on the game's window, or on Alex Kidd.app;
- cancelled the question? Press Return in the window to be asked again.

If macOS says the app is damaged and can't be opened, open Terminal and type this line (here for the folder in
Applications: give the folder's own place if you put it elsewhere), then open it again:
  xattr -dr com.apple.quarantine /Applications/AlexKidd


CONTROLS
                    Keyboard                  Gamepad
  Move              arrow keys or WASD        d-pad or left stick
  Punch (button 1)  Z or J                    X or B (Xbox layout)
  Jump (button 2)   X, K or Space             A or Y
  Pause (items)     Return or P               Start
  Rewind (hold)     C, L or R                 either trigger
  Menu              Esc                       View (Back) or Guide

F2 next shader, F3 3D shadows on or off, F4 widescreen, F5 smooth motion, F6 enhanced or original picture,
F7 save state, F8 load state, F9 or ` (the key under Esc) the 40 Year art or the original (a shoulder button too),
F10 frame rate, Tab (held) fast forward, F11, F or Option+Return fullscreen. On a Mac keyboard, hold fn for the
F keys (or turn on "Use F1, F2, etc. keys as standard function keys" in System Settings > Keyboard).


THE 40 YEAR ART (made on the first start)
The 16-bit remaster of the art, the 40 Year art, is made from the game's own art, so it can't come with the
program: the first time the game starts with your ROM, it makes it from your ROM, with a screen showing how
far it's got (about half a minute, once). It's kept in the AlexKidd folder as alexkidd16.pack. Picture > Art
(or F9) switches between it and the original art.


YOUR FILES
Everything stays in the AlexKidd folder, beside the app: settings (settings.ini), the save state, the 40 Year art
and a copy of the ROM you chose (in roms). That's the portable.txt there. Delete portable.txt to keep them in
~/Library/Application Support/mr-finster/alexkidd-recomp instead.


CREDITS
The game's code is recompiled from lhsazevedo's akmw disassembly; built with SDL, emu2413 (the FM music) and the
Fusion Pixel font (the menus' Chinese, Japanese and Korean letters): see LICENSES.txt.
