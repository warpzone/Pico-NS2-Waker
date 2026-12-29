#pragma once
#include "switch_bridge/types.h"

namespace switchbridge {

class Pro2Motion {
public:
    SwitchReport input(const SwitchProState &state, uint32_t us, uint8_t features);
private:
    float q_[4]{0,0,0,1};
    uint32_t last_us_ = 0;
    uint32_t ticks_ = 0;
    uint32_t fraction_ = 0;
    uint8_t counter_ = 0;
    bool started_ = false;
};

} // namespace switchbridge
