# Honor WCN supply adapter

HesHonorWcnPower adapts the pinned Honor daily composition (8f78c3a0de1e1c803d7ae1dc0eb5a20ac06dc9f0, hes/daily/build.py power()) of Iceland's package/power/IcelandWcnPower.cpp (ed9dc17c91cfc994d755c8bc76c2de70aed3c20d). Values come from the composed rail tables, not the stale OnePlus introductory comment in that source. The existing third_party/honor-win-pad/LICENSE retains the BSD-2-Clause-Patent terms. Per-input and adapted-source hashes are recorded in source_manifest.json under derivations.

| Shared resource | Alias | mV |
| --- | --- | ---: |
| L2G_E0 | ldog2 | 1800 |
| L3G_E0 | ldog3 | 1200 |
| S1J_E1 | smpj1 | 1000 |
| S7G_E0 | smpg7 | 960 |
| S2J_E1 | smpj2 | 1012 |
| S7F_E0 | smpf7 | 1352 |
| S8F_E0 | smpf8 | 1960 |

Each rail preserves the reference's individually acknowledged mode (7), voltage and enable requests, then waits 5 ms. QPC0 receives 0x61000400; vrm.wcal and C1A_E0/rfclka1 receive enable requests. PCIe0 PHY separately uses L3I_E0/ldoi3 at 880 mV and L1D_E0/ldod1 at 1200 mV, mode 5, with 2 ms waits. Shared initialization adds the reference's 20 ms settling delay. No unknown resource address is substituted.

The complete requested resource plan is validated in an owned copy of the read-only command database before the first vote. Missing resources, conflicting canonical/alias addresses, malformed addresses and overlapping writes reject the plan without changing its output. QPC0, wcal and the explicit RF-clock names are required here; the reference treated some as optional and searched additional RF-clock names. This stricter adapter may refuse a stock database that the reference would accept. The live stock command database has not yet been validated against these requirements.

The runtime maps only the 128 KiB command database at 0x81c60000, reads it through the existing bounded non-writeback MMIO adapter, and releases the copy and mapping before issuing power requests. All requests use the retained shared hes_apps_rsc_vote owner also used by touch. It introduces no second RSC writer. A retained sleepable power mutex serializes WLAN, BT, PHY and reset state. Hardware-sequence failure quarantines later calls; shared rails are not unwound while touch or other consumers could still depend on them. Pre-write allocation/mapping/plan failures remain retryable.

BT reset uses only the existing production SPMI services on bus 1, PPID 0x98c. It requires EE0 ownership, GPIO type 0x10 and a nonempty subtype before configuring pull 5, VIN1 and drive 3. It sets the desired latch before selecting output mode and enable, with masked readback after every write. Raising reset requires shared supplies to be ready. BT initialization pulses low, waits 100 ms, raises reset and waits 100 ms; repeated acquisition does not repulse a live device. This replaces the reference's private SPMI map, scan and writer. The production writer additionally checks observer/RW channel identity.

Host GCC ASan/UBSan validation covers complete canonical/alias plans, every missing shared resource, unchanged output on rejection, conflicts and malformed addresses, PHY values, both reset levels, all 15 reset I/O failure positions and all six masked readback failures including EN_CTL bit 7. A second test links the actual C++ adapter and C planner, substituting only IOKit/SPMI/RSC. Its 73 process scenarios cover resource validation before votes, individually ordered requests, mapping/copy cleanup and retry, missing weak SPMI services, ownership/type rejection, all 24 shared and six PHY vote failures, all 30 BT low/high I/O failures, quarantine, repeated calls, and eight forced competing initializers with 8,000 serialized acquisition calls. These tests do not establish real IOKit, RSC, regulator, SPMI or timing semantics.

The wireless archive includes this adapter, but there are no startup callers. It enables no radio and has not been booted. Radio/PCIe clocks and PHY sequencing, exclusive SMMU routes, firmware download, interrupts, macOS network/HCI attachment, scan, association and pairing remain pending. Accepted #55 and its local EFI remain unchanged.
