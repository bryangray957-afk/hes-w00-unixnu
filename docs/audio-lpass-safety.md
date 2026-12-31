# HES-W00 audio and LPASS safety

**Both FS192x speaker amplifiers stay blocked.** The board census sends no
I2C commands to the PAs or codec and never drives SDZ. Only the dedicated
AW haptics engine at `0x01A8C000` can receive a writable mapping, exactly
`HES_AUDIO_SE_SIZE` bytes.

## Passive WCD939x census

The [board wiring](../package/HesAudioHaptics/HesAudioHapticsHw.h) places
WCD939x control on shared QUP1.SE3 at `0x00A8C000`, seven-bit address
`0x0E`. Its SoundWire masters are RX at `0x06AD0000` and TX at
`0x07630000`. The census checks the serial engine and samples existing
SoundWire enumeration. It leaves codec identity unknown. An I2C clock or
an enumerated device alone cannot establish stream readiness.

With `hes-audio-probe=1`, each master requires three running branches in order.

| Branch | Physical CBCR boot argument | Required by |
| --- | --- | --- |
| LPASS AON | `hes-lpass-aon-cbcr` | RX and TX |
| LPASS core | `hes-lpass-core-cbcr` | RX and TX |
| SWR RX | `hes-swr-rx-cbcr` | RX only |
| SWR TX | `hes-swr-tx-cbcr` | TX only |

All four addresses default to **zero**. Clock votes in the device tree do
not establish readable status offsets. Leave the arguments unset until
the live FDT controller ranges, branch offsets, read safety and bit
polarity have been verified on this board. The board accepts absolute
addresses only in `[0x00100000, 0x00200000)` as a conservative GCC bound.
Range membership alone cannot identify a CBCR. A controller outside that
window requires separate review.

An unknown master or a missing, unaligned or repeated required address
stops the check before any CBCR load. RX and TX cannot share a CBCR.
A failed map/read, `0xFFFFFFFF` or `CLK_OFF` (bit 31) stops the check
at that branch. The board rechecks before
mapping the master and before **each** SoundWire read. It never requests
a clock vote or writes a CBCR. A clock can still drop after sampling.

## Routes in increasing order of risk

1. `USB_AUDIO` and `BT_A2DP` require their respective external transport.
2. `WCD939X_HEADPHONE` requires both a qualified headphone path and a ready
   RX link. Passive enumeration cannot establish analog mute or safe gain.
3. `FS192X_SPEAKER` always returns `HES_AUDIO_ROUTE_BLOCKED_SAFETY`, even
   with no state or all readiness flags set. There is no override.

A safety block vetoes every route. Policy checks only evaluate plans.
PCM accepts 48 kHz, 16 or 24 bits, mono or stereo. Each logical channel
appears exactly once across distinct [SoundWire data ports DP1–DP14](https://static.linaro.org/event-resources/elc-openiot-2018/elc-openiot-2018-introduction-to-soundwire.pdf#page=16).
The caller must still verify the actual codec port map. Ring operations
count frames and reject overruns or underruns without moving either cursor.

## Missing evidence for both speaker channels

HUB0.SE4 at `0x00990000` serves CH2 at `0x50` and CH1 at `0x51`.
They share SDZ GPIO 173 and INTZ GPIO 175. Even sending an I2C register
selector would transmit to a PA. The offline decoder cannot establish
fault polarity, protection state or a safe operating limit.

Any future review needs the following evidence for **each** installed
speaker, enclosure and PA revision, including simultaneous two-channel load.

| Evidence | Measurements and acceptance criteria still needed |
| --- | --- |
| Identity and impedance calibration | Confirm part, revision and channel wiring. Record cold coil resistance in ohms at a known temperature, lead resistance, impedance versus frequency, resonance and production tolerance. Verify voltage/current sense gain, offset and polarity against instruments. |
| Thermal and excursion limits | Obtain rated coil temperature and peak travel. Measure temperature rise, heating and cooling time constants, continuous and transient power, and peak displacement in mm versus frequency and level. Establish derated limits at worst ambient temperature. |
| DSP protection | Identify the protection processor and version. Validate per-channel calibration, thermal and displacement models, high-pass cutoff, limiter thresholds, attack, release and maximum gain. Prove protection remains active and loss of feedback or DSP service forces mute. |
| Boost and supply | Establish the lowest applicable PA, rail, component and speaker limit. Measure peak boost voltage including overshoot, battery sag, peak current and fault trips under both loads. Document a voltage ceiling with margin and verify enforcement. |
| Muted bring-up and shutdown | Require independent bench traces on dummy loads showing reset, shared SDZ, clocks, mute, gain and protection sequencing. Bound DC offset, startup transients and fault-to-mute time on both outputs. Verify safe shutdown on clock loss, brownout, overtemperature, overcurrent and watchdog expiry. |

[FourSemi’s FS1925U overview](https://en.foursemi.com/article_171.html)
describes one variant. It cannot identify either fitted PA or set this
board's boost ceiling. TI's [speaker characterization guide](https://www.ti.com/document-viewer/lit/html/SLAA952/GUID-877B64D7-876E-4A92-9526-51106D837F36)
and [protection discussion](https://www.ti.com/document-viewer/lit/html/SSZT848/GUID-27E3C581-A61B-4BFE-AB84-CE29D404C047)
provide measurement background only. No measured HES-W00 limits are
available here. Collecting evidence cannot unlock this implementation.
