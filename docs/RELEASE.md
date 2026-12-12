# Release notes

## 0.1.0 — first public release (preview)

Source and two sets of prebuilt artifacts: `AmiPi603-0.1.0-ntsc.zip` and `AmiPi603-0.1.0-pal.zip`. They differ only in the Paula clock used for the HDMI audio copy. Each archive holds the firmware image, the `emu68` overlay, the minirom, the AmigaOS 4.1 drivers and two test programs, with SHA-256 sums. No Raspberry Pi, Cypress, Kickstart or AmigaOS files are included; the card builder fetches the Raspberry Pi and Cypress files on your machine and takes AmigaOS and the Kickstart from your own copies.

### Verified on the reference machine (Amiga 1200, PiStorm32-lite, Raspberry Pi 4, NTSC)

- Firmware built from this source tree boots AmigaOS 4.1 Final Edition; RTG, SD, wired Ethernet, Warp3D on V3D and the Paula copy on HDMI work (see [STATUS.md](STATUS.md)).
- Drivers built from this source tree have the same machine code as the builds used for the measurements.
- Wi-Fi firmware loaded from the container appended to the ROM file: chip start and network scan.
- The PAL firmware boots on the same machine.
- A card written with an image from the card builder — made from the original AmigaOS 4.1 Final Edition Classic disc (53.71) with Update 1, 2 and 3 applied by the builder — boots straight into the installed Workbench on the HDMI screen; RTG, SD, the network device and the Paula copy start, and Media Toolbox accepts the card's RDB.
- The system the builder installs matches, file for file, a system installed with the official installer and update installers (8,907 identical files; every remaining difference is explained: rebuilt font indexes, soft links stored as copies, deliberately omitted optional extras).

### Not yet verified

- Joining a Wi-Fi network with the release firmware (earlier development builds did).
- The PAL firmware on a PAL Amiga.
- The card builder on Windows (tested on macOS; it uses only Python and needs no administrator rights).
- Any machine other than the reference one.

Reports on any of these are welcome in the issue tracker.
