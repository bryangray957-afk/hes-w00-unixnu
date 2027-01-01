# Automatic thermal fan owner: offline candidate

The previous daily path did not connect the pinned Honor demand policy to the
Board worker. This candidate adds a separate hes-fan=4 owner. The default
profiles stay unchanged; --fan-auto adds xnu-fauto explicitly, with CDC2,
Host0, power1, touch3 and no fixed duty floor. No device test has run.

HesFanAutomatic uses the byte-identical pinned HesFan.h demand bands and
GPIO/LPG operations through HesUpstreamFanPort. It does not invoke the
upstream retry policy or lamp route. Entry requires the observed identity
and EE0 owner, a safe inherited snapshot and a complete stationary
INT_RT_STS capture before any output write. A moving inherited fan is
refused without attempting shutdown.

The hottest of all 55 TSENS sensors must be valid and no older than 1500 ms.
Three one-second readings at or above 54.5 C, or one at or above 65 C,
request output. Targets are 7000/9800/12400 RPM with feedback trim in steps
of 2 percentage points, limited to +/-12 and an overall 20..100 percent.
Startup allows four seconds for low speed, then two low samples stop it.
A failed tach read or overspeed stops immediately. Twelve cool readings
below 48.5 C, or display dark, request normal shutdown. A new start requires
the complete entry preflight again. Invalid samples before ownership reset
the warm count; faults after ownership terminate this boot's automatic use.

One IOLock covers gate updates, transfer-time deadlines and each SPMI
transaction. The adapter persists for the entire worker lifetime, including
its validated subtype cache. Fresh thermal samples refresh the gate even
between policy decisions, avoiding false expiry when tach capture shifts
the two schedules. After expiry only canonical shutdown values are allowed.

A separate worker checks the gate every 20 ms. It claims a single backup
shutdown after stale data, clock regression, a closed active gate, a primary
shutdown whose four readbacks did not all confirm, or a primary shutdown
stalled for 250 ms after disarming. Closing pending state remains visible
after active is cleared. Either backup result leaves the gate closed for the
rest of the boot; no infinite retry or automatic restart follows uncertainty.
Confirmed normal shutdown can rearm only through a new preflight.

Offline validation uses actual hardware shutdown C, controller and complete
HesPowerBoard.cpp. The Board harness supplies only RAM peripherals, clock,
IOKit and thread substitutes; it runs boot parsing, worker scheduling, all
55 sensors, RT tach and the independent watchdog. Thirteen scenarios cover
thermal bands and feedback, cooling/dark restart, missing/failed watchdog
handshake, bad thermal data, failed primary readback, failed backup readback,
stalled worker, moving inherited rotor, inherited PWM, wrong owner, invalid
mode, stalled primary shutdown and RT read failure. The controller test also
injects every startup transfer failure and gate closure, stale/invalid
thermal data, clock regression, stall and overspeed. Reference fan/tach,
RAM menu, battery publication and shared SOCCP regressions pass with
ASan/UBSan. These checks do not establish physical RPM, thermal calibration,
long-term stability, real sleep or unattended hardware safety.

This change is isolated from frozen #63 and the SOCCP #64 candidate. It has
not been merged into production, enabled in the default daily profile or
used on the tablet. All hardware and networking goals remain active.
