# Changes

## 0.8.8 (2 January 2027)

- Save as (LibreCycler record) keeps the weighing error, the kind of cell and the reference cycle; opening the record sets them again
  in the window. `librecycler-cli --summary` uses them unless `--mass-error`, `--cell` or the new `--reference formation|first|N` is given;
  its JSON says `reference_cycle`. "First cycle" comes back as the first complete cycle, the same in the window and the command line;
  every weighing error the window takes (up to 1000 mg) comes back. `state` (librecycler-cli) shows the weighing error, the kind of cell and the reference of the test shown.
- The LibreCycler record keeps the cycler's record numbers and each record's clock time, and the start with its UTC offset (a record
  without one is local time, as before; the start is read as that clock time at that offset, whatever the computer's own zone).
  The start is written as 0.8.6 wrote it (a "Z" or "+hh:mm" it had is kept). Damaged record-number lines are left out with a note. All of it stands in "# " lines that 0.8.6 and 0.8.7 pass over: they read the new record exactly
  as before (checked with the 0.8.6 reader, `tools/check-old-reader.sh` and a test).
- Neware BTS's CSV export opens (File ▸ Open, `open`, `--summary`): the record sheet's columns in a text file, with comma, semicolon
  or tab (counted outside quotes), read like the Excel export; a quoted cell may hold separators or line ends; it has no active mass. Layout as read by PyProBE
  (https://github.com/ImperialCollegeLondon/PyProBE/blob/main/pyprobe/cyclers/neware.py) and navani
  (https://github.com/be-smith/navani/blob/main/src/navani/neware.py). The date with two spaces before the time is read, in the
  Excel export, too.

## 0.8.7 (2 January 2027)

- Command line: `--mass` and `--mass-error` (librecycler-cli, cyclecheck) take a point or one comma as the decimal
  sign (`--mass 0,005`). A value that is not a number (`1,234.5`, `1,2,3`, a word) stops with a message naming the
  option (exit 2); cyclecheck read it as 0 and used the file's mass without a word. So does an option without its
  value (also before another option), `--mass`, `--mass-error` or `--cell` given twice, a mass so small it is 0 in
  grams, and an unknown option of cyclecheck, all before a file is read.

## 0.8.6

- LibreCycler's own Excel export opens again, with the cell, start, active mass, temperatures and every record; it was refused
  ("no capacity in Ah or mAh"); a pulse keeps its charge and its discharge apart. The workbook names LibreCycler as the program that wrote it (it said DTA Converter).
- Save as (LibreCycler record) keeps the active mass typed in the window; it was left out, so the reopened test had no mAh/g.
- A LibreCycler record cut short (no line end at the end) leaves its last row out, with a note; a cut value was read as it stood.
- A LibreCycler record whose columns were moved or removed by another program is refused, naming the column; rows whose
  cycle, step or step type cannot be read are left out with a note. Both were read in the wrong places.
- Excel export of the cycler: cycles counted from 0 are shown from 1 with a note; cycle 0 was joined to cycle 1. A cycle 0
  without charge or discharge is joined to cycle 1 as before.
- Excel export of the cycler: times as "d-hh:mm:ss" are read; the active mass with a decimal comma ("10,5 mg") or in µg, too.
  A mass or nominal capacity given but not read is named; it was passed over.
- Excel export of the cycler without a record-number column: the records are no longer all "record 0".

## 0.8.5

- dQ/dV leaves out the constant-voltage part of CCCV and CV steps: its charge piled up in the top bin as a false peak, about
  twenty times the true value.
- The fade models are compared with AICc counting the residual variance as a parameter (Banks & Joyner 2017); in close cases
  another model, and so another "cycles to 80 %", can be chosen.
- Student's t above 10 degrees of freedom from Abramowitz & Stegun 26.7.5 (it was up to 2 % too large).
- Calculations checked against published formulas and worked examples (new tests).

## 0.8.4

- Windows: the instrument menu no longer makes the header 1 px too high, so all 24 channels stay in view. (0.8.3 has no installers
  for this reason; its changes are below.)

## 0.8.3

- The instrument menu is back at the top left: **Neware BTS** or **Simulator**. Neware BTS is chosen at every start, also when the
  simulator was used last. Help > Practice run is gone. Files open always.
- Command line: `simulator on` and `simulator off` replace `practice`; `state` says `simulator`.
- Leaving the simulator, or Clear after it, brings back the real thermometer. Quit names what it stops: following BTS, the replay or the simulator.

## 0.8.2

- Commands from outside (librecycler-cli): on Linux and macOS the socket is in a folder only this user can open; on Windows a second
  window is refused while the first answers. A socket left by a crash is cleared only when it is certainly dead.
- `quit` no longer ends a run that was started after it was asked for.

## 0.8.1

- The first cycle is read for the kind of cell (cathode or anode against lithium, full cell): from the voltages, or chosen beside the verdict.
  A cathode's loss was explained by the anode's surface layer (SEI).
- Cathode against lithium: lithium that was not in the material at the start, in mAh/g and %. Activation is named, with what to do.
- An anode whose first discharge stands in a cycle of its own gets its first efficiency.
- **Compare open tests** (File): twins in groups, capacity at each current, differences against the scatter of the twins, plot, export.
- A rate test begins with the capacity at each current; retention is left out where it says nothing about ageing.
- The growth of the DC resistance compares the same current from the same voltage only; it mixed rates before.
  With a rest before both halves of the cycle, only the direction whose resistance is shown decides.
- A cell that comes partly charged and is discharged first gets no first efficiency from that discharge (it could be far above 100 %).
- Twins are grouped by the cell's number only: C-rates (C/10, 2C), temperatures, cycles and compositions in a name keep cells apart.
- Compared cathodes without missing lithium count as 0 mAh/g; they were left out.
- Weighing error: entered or assumed (0.1 mg), carried into every mAh/g. No "± 0".
- Share of the first charge at constant voltage and of the first discharge below the plateau.
- Said once: voltage window in the name (2.5-4.2 V or 4.2-2.5V, also after a cell's number) against the test, the same mass in several cells, an empty file, a file exported while the test ran.
- Command line without a window: `librecycler-cli --summary FILE... [--compare] [--json]`. `LibreCycler --help` prints and returns.
  New commands for the open window: `compare`, `texts`, `picture FILE WIDTHxHEIGHT`, `set masserror`, `set cell`.

## 0.8.0

- LibreCycler has its own repository; earlier versions: LibreEchem. An update keeps settings and files.
- The start says what was found on this computer. No instrument menu: **Follow BTS live** starts; the panel says *Following BTS live* or
  *Not following BTS*. The simulator is Help > Practice run.
- The first coulombic efficiency is named by its cycle when cycle 1 is incomplete; it was called "first-cycle" then, too.
- The Summary names the tabs that have warnings.
- Every number is named: "Step remaining: about 1 h 25 min", "cycle 3 of 10", charge and discharge each in a column of their own.
- The state of a channel says what happened: test ended, test stopped, stopped by limit, no test running.
- Command line: `follow` was `listen`; `practice on` and `practice off` replace `instrument`.
- `simulate` names the possible speeds. `channel`, `name` and `cycles` take the end of a channel's name where only one fits (1-3).
