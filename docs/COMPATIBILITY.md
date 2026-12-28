# Compatibility

Games and programs tested on AmiPi603, with what we saw. Each line is one test on one machine (Amiga 1200, PAL, Compute Module 4); another version of a program, other data files or other settings can behave differently. The game data came from our own copies; none of it is part of AmiPi603.

Tested in December 2026 with the development builds that became 0.2.7, where a line names no other version. Programs marked *SoftComposite* need it (0.2.7 or newer); *CLUT* means an 8-bit screen mode (0.2.7 or newer).

## Native AmigaOS 4 games

| Program | Result | Notes |
|---|---|---|
| Chocolate Doom (Doom) | Works | Own screen, demo plays. |
| D1X-Rebirth (Descent) | Works | Plays at about 27 frames per second in 640x480. |
| JFDuke3D (Duke Nukem 3D) | Works | Window 800x600; menu and title. |
| NBlood (Blood) | Works | Window; menu. Ctrl-C closes the window but the program keeps running. |
| Kobo Deluxe | Works | Window. |
| MiniSlug | Works | Window. |
| AmiSudoku | Works | Window. |
| Quake (software renderer) | Works | Start with `-cgfx -modeid` and an 8-bit board mode (*CLUT*), for example `-modeid 1342181376` for 640x480; without it the game could not open its screen mode requester in our test (before 8-bit modes existed). |
| GLQuake | Works | Warp3D on the GPU; demo1 at about 35 frames per second, 640x480x16 (earlier test, Raspberry Pi 4). |
| Quake II | Works | 0.4.1, new 3D driver: 141.5 frames per second at 1024x768 on a Compute Module 5, 63.6 on a Compute Module 4. |
| Quake III Arena (port of 2006) | Works | 0.4.1, new 3D driver: 124.2 frames per second at 640x480 on a Compute Module 5, 46.8 on a Compute Module 4. Needs your own game data. |
| Heart of Darkness (hode) | Works | *SoftComposite*; menu. |
| Death Rally (dRally) | Works | *SoftComposite*; menu. |
| Prehistorik 2 (blues engine) | Works | *SoftComposite*; game screen. |
| Blues Brothers: Jukebox Adventure (blues engine) | Works | *SoftComposite*; menu. |
| DevilutionX (Diablo, Hellfire) | Mostly | Menu and videos; hangs on a black screen when it quits. |
| Abuse | Partly tested | The starter window works; the game itself was not tried. |
| Alien Breed 3D (beta port) | No | The status bar draws, the 3D view stays black; the port expects OpenGL ES 2 / Warp3D Nova. |
| JFShadowWarrior (Shadow Warrior) | No | Black screen. |
| VanillaConquer Red Alert | No | Crashes within seconds. |
| CannonBall | No | Black window. |

## Programs

| Program | Result | Notes |
|---|---|---|
| Workbench and system tools | Works | 1920x1080 in 16 and 32 bits, 8-bit modes from 0.2.7. |
| Odyssey 4.1 (web browser) | Works over HTTP | HTTPS sites fail with a certificate error. |
| PiMon | Works | Included with AmiPi603. |

## Adding to this list

Tried something? Open an [issue](https://github.com/itk80/AmiPi603/issues) with the program, its version, what you saw and the PiMon report (*Save report*).
