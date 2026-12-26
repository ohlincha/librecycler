# Changes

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
