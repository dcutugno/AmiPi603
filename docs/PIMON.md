# PiMon

PiMon is a monitor for AmigaOS 4.1 on AmiPi603. It shows the state of the Raspberry Pi behind the PiStorm, the AmigaOS tasks and the system, and writes a report file for problem reports. The card builder and the updater install it as `SYS:Utilities/PiMon`, with an icon on the Workbench, and as `C:PiMon` for the Shell.

PiMon reads the Pi's state from the firmware's monitor port; it does not need the network or the remote console.

## The window

**Raspberry Pi**

- Temperature with a gauge (warm at 65 °C, hot at 80 °C), the CPU clock as set and as measured, the core voltage, and the power state: under-voltage and throttling, now and since the start.
- The temperature over the last five minutes.
- What the four ARM cores do: core 0 the 68k emulation and the picture copy to HDMI, core 1 the SD card, USB, the wired network and the remote console, core 2 the Amiga bus, the watchdog, 3D jobs and sound, core 3 the PowerPC with all of AmigaOS. The PowerPC load is shown on core 3.
- Board, time since the start, wired network, accesses to the Amiga bus per second, firmware release and build (PAL or NTSC).

**Processes**

- PowerPC load and the share of each task, sampled 50 times a second.
- Filters (all, active, processes, tasks), a search field and sorting by any column.
- Columns: name, kind, priority, state, CPU share and stack use. The kind of a process is **PPC** when the code it runs now is native, **68k** when it is an old 68k program run by the emulation; tasks and processes that cannot be told are shown as *task* or *process*.
- Buttons for the selected task: priority −1 and +1, Break (Ctrl-C) and Kill. Kill asks first: AmigaOS cannot clean up after a removed task.

**System**

- AmigaOS, kernel (exec) and Workbench versions, processor and the clock as counted, Chip and Fast memory in use.
- AmiPi603 and the Pi: board, firmware, release, Paula clock.
- The loaded libraries and devices, and buttons to check for updates (runs AmiPi603Update) and to save a report.

## From the Shell

```
PiMon            the window
PiMon COMPACT    only a small window with the title bar: board, temperature, state
PiMon ONCE       one printout of the Raspberry Pi page
PiMon TASKS      one second of samples, the tasks printed busiest first
PiMon REPORT [file]   a report file, RAM:AmiPi603-report.txt by default
```

The report holds the Raspberry Pi page, the firmware log of this run (and of the run before, when the Pi restarted itself through its watchdog), and the versions of AmigaOS and the AmiPi603 drivers. **The firmware log is included: read the file before you post it.**
