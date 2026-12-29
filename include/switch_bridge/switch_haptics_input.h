#pragma once

#include "switch_bridge/renhdrum_haptics.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace switchbridge {

// Switch 1 and Switch 2 report adapters. RenHDrum's pinned sources provide
// encoders, not decoders for these console-to-controller input reports.
class SwitchHapticsDecoder {
public:
    bool decode_hd_rumble(const uint8_t *left, const uint8_t *right,
                          std::array<HapticSample, 3> &samples,
                          unsigned &sample_count);
    bool decode_hd_rumble2(const uint8_t *data, std::size_t size,
                           std::array<HapticSample, 3> &samples,
                           unsigned &sample_count) const;
    void reset();
private:
    struct RumbleBandState {
        float amplitude_log = -8.0f;
        float frequency_log = 0.0f;
    };
    RumbleBandState hd_rumble_state_[2][2]{};
};

} // namespace switchbridge
