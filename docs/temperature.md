# Where the temperature is stored

1. A USB thermometer (0c45:7401, 7402, 7403) is read every 5 s by a thread of its own (`src/core/thermometer.*`).
   A thermocouple reader (7403) sends the temperature of its own box and the values of two probe inputs. The box's is
   shown and logged, never as the cell's. Each input with a probe is a sensor of its own ("Thermocouple"; "Thermocouple,
   input 2"; key of the reader with `#1`, `#2`), at the cell unless set otherwise. A probe that is not connected is no sensor.
   Scale and correction are in `probeCelsius` and `probeCorrection` (thermometer.cpp): value x 0.25 °C + a correction, which the
   reader keeps and which is asked for once after opening (no usual reply: 0). Range: above 0 °C to below 1023 °C; 4095: no
   probe. For input 2 the scale is an assumption. Not yet checked against known temperatures.
   The values are also kept as sent (temperature.csv: the last two columns, in the
   lines of the reader's own temperature).
2. The readings go with their times (computer's clock, UTC) into `temperature.csv` in the recording folder:
   time, °C, place, the sensor's name, its key, the probes' values as sent.
3. A record takes the reading nearest in time, at most 60 s away; the cycler's clock is moved to the computer's by the
   smallest delay (arrival minus the cycler's time) heard around that hour (`BtsListener::data`).
   A jump between the cycler's time and the test time (a clock set, summer time, a pause) ends that: records beyond it
   have no temperature unless one of them was heard without delay (`BtsListener::madeAt`). The same for a file whose clock
   is neither the cycler's nor the computer's, and for times that came twice because the computer's clock was set back.
   After a restart the records from the cycler's files have their times from there (`CyclerData::atMs`), and the readings
   come back from `temperature.csv`: a running test keeps its temperatures.
   One sensor for a whole test, never two mixed (`TemperatureLog::best`): one at the cell before one in the room, of
   several the one with readings for most of the records. Its place is that of the last
   reading, so a corrected place counts for all of a running test.
4. They are saved in the column `Temperature (°C)` of LibreCycler's record, with the place and the sensor's name in the
   lines above the table. A test with temperatures of its own keeps them.
