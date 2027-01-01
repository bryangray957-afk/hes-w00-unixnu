# Wi-Fi startup isolation and opt-in trace

An attended #59 RAM-only trial at source 88b99befa683e4a6af7e4f3527efb60bed7dd15c
did not reach desktop and returned to MagicOS. CDC stopped at 8.994 seconds,
before any Wi-Fi completion diagnostic. Android boot-completed was verified;
its boot reason was bootloader and pstore was empty. A final display swap or
GPU timeout line does not identify the cause of the return.

A separately authorized control changed only honorwifi=1 to honorwifi=0 in
the same verified package; its menu title described that control. Every
kernel/addon/ADT/root/trustcache/scratch payload was independently compared
after decoding and remained identical. The user confirmed desktop and normal
touch. The 110.049-second CDC capture completed without disconnect. This
paired observation implicates new Wi-Fi initialization, while leaving the
exact failing operation and timing interactions unknown.

This source adds honorwifi=2 as an explicit diagnostic mode. Normal mode 1
retains quiet operation. Both modes remain one-shot and exclude legacy Stage.
The diagnostic logs worker/display readiness, each mapping, supply adapter
entry/exit, command-DB copy boundaries, plan validation, each acknowledged
RSC request and bounded link MMIO before/after. It prints register addresses
and operation indices, never register values, database contents, firmware,
device identity or private digests. Consecutive reads of the same address
emit their first pair only to avoid flooding bounded polls. A final trace
still does not prove which asynchronous hardware fault caused a reset.

The supply trace callback is weak and optional, so the power owner works
without the trace implementation. Trace enable publication uses atomics;
all lifecycle ownership, request counts, reset ordering and MMIO bounds stay
the same. Logging adds execution time, so diagnostic timing is not a
measurement of normal startup performance. Both DMA and network attachment
remain disabled. This source has not been built into a full kernel or booted.

Local validation used the actual changed production C++ with GCC ASan/UBSan:
29 link-owner processes include explicit diagnostic output and quiet normal
mode. The power-owner tests cover 145 processes, including absent optional
symbols, each request failure/quarantine, resource cleanup and concurrent
callers, with and without the trace callback. Trace assertions verify RSC
before/after pairing and bounded copy indices. These are host substitutes,
not hardware acceptance. Accepted #54 fan and #55 USB3 evidence is unchanged.
