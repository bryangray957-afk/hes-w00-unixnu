# Shared SOCCP intent recovery

The real transport could permanently suppress a 544-byte USB/UCSI intent
request after a missing ACK or missing advertised buffer. Its scalar
BATTMGR path had a separate outstanding-request flag, so both clients could
also issue unnumbered INTENT_REQ frames concurrently. A regression using
the actual public transport API and RAM FIFOs reproduced the permanent
wait before the fix; it failed at the first 1000 ms retry boundary.

This adapts the request-latch timeout/backoff idea from the user's specified
Honor reference, fixed at 4b012c0a75a9c35283357d10c84422cf20bbc0b3,
hes/daily/HesSoccpGrant.h. It uses one shared request slot for scalar, OEM
gauge and auxiliary senders, with 1000/4000/15000/60000 ms intervals. The
single polling worker supplies the clock. Expiry retires only the request
latch, retaining all busy buffers and submitted DATA. Subtraction avoids
overflow in this request timer; a clock regression fails the transport.

An ACK has no request ID and grants no buffer. Neither ACK acceptance nor
denial can clear a later request; both recover at the timeout boundary if
no usable buffer arrives. Only a usable INTENT or DONE_REUSE resets this
request's backoff. A small buffer or successful smaller payload does not
silently satisfy an outstanding larger request. Re-advertising a busy ID
cannot resize or free it, including when the advertisement arrives late.
The transport never retries submitted DATA, shortens a 544-byte payload,
or reassigns an occupied buffer to produce progress.

Tests compile the actual production C sources under GCC ASan/UBSan and
Clang O2. They cover ACK loss/acceptance/denial/late duplicates, exact
timeout boundaries and escalating bounds, small and busy buffers, byte
preservation, a full 48-slot table, control/DATA FIFO backpressure, no
duplicate DATA, real CLOSE/OPEN recovery and clock regression/near-limit
request expiry. Existing real gauge/scalar, battery publication, menu and
Wi-Fi/GCC owner regression tests also pass. These are host tests, not
hardware, PD, charging-speed, battery-accuracy or networking acceptance.

The isolated branch includes the #63 clock diagnostic source unchanged;
its already verified package and source commit remain frozen. Production
88b99be, stable #55 and attended #62 are preserved. No tablet action,
runtime read/write, partition write or fan experiment occurred. Full
kernel construction and independent package verification are separate
steps. All original integration and daily-use goals remain active.
