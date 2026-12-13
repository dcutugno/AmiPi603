# Measured status

These are the hardware results recorded during development. All of them concern one Amiga 1200 with a PiStorm32-lite and a Raspberry Pi 4; individual runs used different development builds. Timing resolution, display state and background work affect results.

| Date (2026) | Test / conditions | Observed result | Qualification |
|---|---|---|---|
| Dec 13 | USB stick in AmigaOS (FAT32, 2 GB JetFlash), 32 MiB copies | Mounted with its label; read 9 s (~3.6 MB/s), write 64 s (~0.5 MB/s), read-back identical (SHA-256); removal and reinsertion while running | Individual runs; one stick. |
| Dec 13 | MMU benchmark, 0.2.0 TLB (128 MiB data, 16 MiB instruction) against 0.1.0 (16 MiB), same benchmark build, 10 trials per case | Pointer chase over 32 MiB 2147 → 178 ns per access; random page access 2162 → 41 ns; streaming +5–6% | One boot per firmware; memory allocation timing (alloc/free) varied between boots and is unresolved. |
| Dec 13 | GLQuake OS4 1.09b7, demo1, 640×480, 16-bit, no sound, 0.2.0 configuration | 969 frames / 27.8 s, 34.9 fps (0.1.0 configuration on the same day: 33.3 fps) | Two runs on 0.2.0, one on 0.1.0. |
| Dec 13 | Pi 4 USB stage A, network boot without SD | VL805 xHCI 1.0; internal USB2 hub; high-speed 1307:0165 stick, 4,014,080 × 512 bytes, FAT32 read and hot-plug | Owner-verified individual runs; guest device/writes/mounting not yet verified. |
| Dec 11 | Warp3D acceptance, V3D and software backends | 157/157 each | Hardware acceptance; not all applications or all render states. |
| Dec 11 | Texture exhaustion/reload | 300/300 uploads plus live texture reload; acceptance passes afterwards | Deliberately abandoned application contexts. |
| Dec 11 | GLQuake OS4 1.09b7, demo1, 640×480, 16-bit, no sound | 969 frames / 27.4 s, 35.3 fps | Recorded twice across cold boots; not a controlled cross-CPU comparison. |
| Dec 11 | Locally corrected BlitzQuake 68k 1.50, same demo/resolution, no sound | 969 frames / 40.6 s, 23.9 fps | One cold-boot run; third-party executable correction is not included. |
| Dec 11 | SD driver 1.5, 419,460-byte read | Chip RAM 1.75 MB/s; ordinary RAM 21.0 MB/s | One cold-boot run. A 27,598-byte read also passed. |
| Dec 12 | Paula copy on HDMI0, HippoPlayer four-channel module and ShellPlayer | Audio heard through the Pi's HDMI output | Listening observation, not a waveform-equivalence claim. |
| Dec 12 | V3D bench 200 frames, module playing | Copy off 138.8 fps; full copy 135.1 and 138.8 fps | Individual runs; zero underruns in that session. |
| Dec 12 | Autostart after bus and RTG readiness | System booted; copy started with DMA active | One machine; does not establish all boot-order cases. |
| Dec 12 | GLQuake with sound and Pi output | Worked; audio restarted after screen changes | One underrun with automatic recovery reported during a mode switch. |

The later Quake timing session was inconsistent with earlier measurements and was not considered reliable. No new throughput claim is made from it. Host checks validate models, formats and source invariants; they cannot establish hardware timing, audio fidelity, full OS compatibility, or Windows support.

Known limits include fixed framebuffer/texture/command capacities, shared 3D resources, partial direct-render coverage, listen-only Paula visibility, unmeasured long-run drift, and a single selected network backend. The old Ethernet prototype and modified third-party games are not release components.

USB storage was verified with one FAT32 stick; see [USB.md](USB.md) for what remains untested.
