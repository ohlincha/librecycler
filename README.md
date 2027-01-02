# LibreCycler

Open software for battery cyclers: see all channels live, and get told what a test shows. For Neware (BTS).

![LibreCycler: eight channels (simulated)](docs/librecycler-live.png)

**[Download the latest release](https://github.com/ohlincha/librecycler/releases/latest)** for Windows 7, 10 and 11, macOS, Debian and
Ubuntu (or `sudo apt install librecycler` from the
[APT repository](https://ohlincha.github.io/apt)).

## Watch running tests

Install LibreCycler on the computer that runs BTS and press **Follow BTS live**. Nothing is sent to the cycler. Without a cycler: **Simulator** in the instrument menu.

- **Every channel on one page**: state, voltage, current, capacity and energy of the step.
- **Step remaining** (an estimate: "about") and **Step elapsed**, from the test's own last cycles.
- **Test remaining** and **Test elapsed**. If LibreCycler was running when the test began, it knows the number of cycles. Else type
  *Cycles in total* once: right-click the channel.
- The history from before is read from BTS's own files.
- Right-click a channel to give the cell a name. Double-click it to see its curves.

Windows needs [Npcap](https://npcap.com) for following BTS live. Channels are numbered as in BTS.

## Analyse a test

![LibreCycler: one test with its cycles (simulated)](docs/librecycler-test.png)

Open .ndax, .nda (BTS 7, 8, 9), .ndc, or the Excel or CSV export of BTS.

- Capacity, coulombic and energy efficiency, retention, fade per cycle with its uncertainty, cycles to 80 %
- Rate tests are found by themselves; retention is given at one current only
- Voltage profiles, dQ/dV, resistance, temperature
- A verdict in words: what is wrong, what is still valid
- The first cycle read for the cell it comes from: cathode or anode against lithium, or full cell; lithium missing at the start as a result
- Cells compared: twins in groups, mean and range at each current, differences against the scatter of the twins
- The error of the weighing in every mAh/g
- Excel export; *Open and join* combines the files of a test that was restarted

## Temperature

A USB thermometer (TEMPer and compatible) is found by itself. Temperature and humidity stand at the bottom right, are saved with the
records and shown against time or per cycle. Tried with a real sensor on Linux, not yet on Windows and macOS.

## From the command line

Without a window, for one file or many:

```
librecycler-cli --summary cell-1.ndax cell-2.ndax --compare
librecycler-cli --summary cell-1.ndax --json
librecycler-cli --help
```

`librecycler-cli` also does in the open window whatever a user can do there, for scripts and AI assistants. Answers are JSON.

```
librecycler-cli channels
librecycler-cli open test.ndax
librecycler-cli export test.xlsx
librecycler-cli help
```

More: [AGENTS.md](AGENTS.md).

## Tried and not yet

Tried: files of BTS, and following BTS live on one system with an earlier version. Version 0.8.0 was
tried on Windows 11 with the simulator, not yet beside BTS. Not possible: other makes, starting or stopping tests (LibreCycler never sends anything to the cycler).

## Build

`cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build` (C++17, Qt 6.2 or later).

Versions before 0.8.0 are among the [releases of LibreEchem](https://github.com/ohlincha/libreechem/releases); an update keeps settings and files.

## Thanks

The layout of Neware's files was worked out by the [NewareNDA](https://github.com/d-cogswell/NewareNDA) project (BSD-3-Clause).
LibreCycler's reader is its own code, checked against that project's sample files. Message format: [protocols/neware-bts.md](protocols/neware-bts.md).
