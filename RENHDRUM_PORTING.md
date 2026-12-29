# RenHDrum port map

The firmware is C++20 on the Pico 2 W and RenHDrum is a Rust host-side core.
The exact upstream files are pinned under `third_party/renhdrum/src/` and are
kept unmodified for direct comparison. The firmware C++ port follows their
state layout and algorithm steps closely. CMake does not compile the Rust
snapshot: the full host crate depends on `std`, host audio, and controller
modules, while this firmware uses the Pico C++ SDK and a dedicated Bluetooth
transport.

Reference snapshot: RenHDrum `main`, commit
[`546460844ae0c29d702849a2982ef76ad7a3afb0`](https://github.com/trzz1214/RenHDrum/commit/546460844ae0c29d702849a2982ef76ad7a3afb0),
dated 2026-12-26.

## Port map

| RenHDrum source | Firmware location | Ported behavior |
|---|---|---|
| `src/dualsense/haptics.rs` | `src/renhdrum/dualsense_haptics.cpp` | Standard and Switch 2 Mode 2 amplitude curves; finite/range handling; default and clamped frequencies; per-side band normalization; Mode 2 strongest-sample selection within a DSP slot; 48 kHz voice smoothing and synthesis; 0.8 output ceiling; 256-frame slots and one-second silence watchdog |
| `src/dualsense/bt_haptics.rs` | `src/renhdrum/dualsense_bt_haptics.cpp` | 48 kHz to 3 kHz, 16:1 block-mean conversion; 32 stereo frames per Bluetooth report; `0x32` report layout, cadence, PCM placement, counter, and CRC |
| `src/encoding/amfm.rs` | `src/switch_haptics_input.cpp` | The packed AM/FM field layouts and token forms are followed using upstream encoder validation and round-trip vectors. The upstream file is an encoder, not a Switch-input decoder; persistent state application remains a firmware adapter. |
| `src/nintendo2/pro2.rs` | `src/switch_haptics_input.cpp` | The upstream file is an encoder, not a receiver decoder. Its packed field layout and amplitude scaling are used as the reverse-format reference; the firmware decoder keeps each sample's two bands and passes them to the DSP in low/high order. |

The Bluetooth packet scheduler and the `0x32` report envelope are separated
from the DSP in `DualSenseBtHapticsOutput`; they use the existing Pico
Bluetooth transport. The DSP-to-output boundary is a standalone 32-frame
stereo PCM block. A later `0x36` combined-report composer can add speaker audio
and trigger state at this boundary without changing rumble decoding or
synthesis.

## Updating from RenHDrum

When updating the pinned snapshot, compare each mapped upstream file with the
corresponding port section above. The 48 kHz DSP and Bluetooth output adapter
are in separate files to keep those comparisons scoped. Keep the firmware-only
Switch report adapters separate, then review changes to curve selection, target
normalization, slot policy, sample smoothing, output ceiling, downsampling, and
report timing.
Update the snapshot commit here, in `README.md`, and in `THIRD_PARTY_NOTICES.md`
in the same change.

HD Haptics+, speaker audio, adaptive triggers, crisp-note shaping, and RenHDrum's
other output controllers are not activated by this port. Their upstream modules
remain available as clear extension points at the DSP input/output boundary.

## Switch 1 report decoding

The Switch 1 input adapter in `src/switch_haptics_input.cpp` is an independent
implementation of the packed report interpretation and state transitions. Its
behavior was compared with MissionControl's public `SwitchHdRumbleDecoder`
implementation ([source](https://github.com/ndeadly/MissionControl/blob/master/mc_mitm/source/controllers/switch_hd_rumble_decoder.cpp),
reviewed 2026-12-29). No MissionControl source file or code block is included
or copied into this repository. MissionControl is GPL-2.0; it is a behavioral
comparison reference, not a linked or vendored dependency.

The comparison covers packet-type selection, field order, per-band persistent
state, all 32 five-bit commands, both 7-bit lookup curves, output defaults,
and decoded sample counts (including two samples for the mixed 7-bit/two-sample
format). `apply_switch_feedback` advances that state through the complete
report and submits only its first decoded sample, matching MissionControl's
Switch vibration processor behavior.

## Switch 2 report decoding

The Pro 2 report adapter reads output report `0x02` as two 16-byte actuator
blocks, each with a header and up to three 5-byte samples. RenHDrum's
`encode_sample(hf, ha, lf, la)` stores the high-band pair in bits 0..19 and the
low-band pair in bits 20..39. The decoder maps those fields to the DSP's
low/high `HapticSample` order. The report samples are queued and submitted at
240-frame intervals (5 ms at 48 kHz); the RenHDrum 256-frame peak-selection
slots are preserved. Submitting all three immediately would make Switch 2
Mode 2 choose a single peak for the entire block.

Frequency decoding in `src/switch_haptics_input.cpp` now inverts the pinned
RenHDrum `freq_code` mapping: `10 * 2^(code / 96)` (code 384 = 160 Hz; code
480 = 320 Hz). Only codes 0..511 are accepted, matching the range emitted by
the pinned encoder. RenHDrum notes that the meaning of bit 9 above this range
has not been measured; reports containing such a frequency code are rejected
instead of treating the flag or unknown value as frequency. Amplitude is
preserved as the full 10-bit normalized value. RenHDrum's Mode 2 curve applies
its own near-zero threshold and output shaping.
