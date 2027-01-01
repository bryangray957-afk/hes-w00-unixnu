# Shared AP clock votes before wireless startup

Review of the physical-link integration found shared read-modify-write
registers: Adreno uses GCC+0x52000 bits15/16; touch uses GCC+0x52008
bits18..21/24; WLAN uses bits in both words and GCC+0x52018 bit31.
Even disjoint bits can be lost if two threads echo stale dwords.

HesAppsGcc now owns OR-only updates to these three words through one retained
sleepable mutex and one retained bounded device mapping. The permitted masks
contain only the participating clients' votes. All-ones reads fail; failed
write readback quarantines subsequent votes. There is no unvote API.
Allocation/map failure before a write can retry. No interrupt context caller
or nested RSC/SMMU lock is introduced.

Touch initial clock setup and clock-loss recovery use the owner. Adreno's
single GPLL0 vote uses it through a weak C binding (other-board fallback
remains only when the HES archive is absent). The opt-in WLAN adapter passes
only WLAN vote bits to the owner, not the stale unowned bits from its earlier
register read. The GPU diagnostic before/after read is observational only.
Final HES kernel symbol checks must require the strong shared-owner function.

Actual C++ owner tests passed GCC ASan/UBSan in seven processes, including
lock/descriptor/map/short/null failures and all-ones reads, retry before writes,
reserved-bit preservation and ten competing GPU/touch/WLAN threads executing
10,000 acquisitions per process. The physical-link runtime tests still pass.
This is host concurrency evidence, not a hardware acceptance result.
Touch and GPU runtime changes require full kernel compilation and attended
regression before replacing the accepted #55 package.
