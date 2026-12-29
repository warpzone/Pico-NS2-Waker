#pragma once
#include "switch_bridge/switch_usb.h"

namespace switchbridge {

// Only one Bluetooth subcommand may be outstanding. Some compatible pads
// stream input without acknowledging commands, or omit optional features.
class SwitchProInit {
    struct Command { uint8_t id, arg; };
    static constexpr Command steps[] = {
        {kSwitchSubcmdSetReportMode, kSwitchProFullInputReportId},
        {kSwitchSubcmdSetPlayerLights, 1},
        {kSwitchSubcmdEnableImu, 1},
        {kSwitchSubcmdEnableVibration, 1},
    };
    unsigned step = 0;
    unsigned attempts = 0;
    uint32_t last = 0;
    bool streaming = false;

    void advance() {
        ++step;
        attempts = 0;
    }

public:
    void receive(const uint8_t *p, std::size_t len) {
        if (len && *p == 0xa1) { ++p; --len; }
        if (len >= 13 && p[0] == kSwitchProFullInputReportId) {
            streaming = true;
            if (step == 0) advance();
        } else if (step > 0 && step < 4 && attempts && len >= 15 &&
                   p[0] == kSwitchProSubcommandReplyReportId &&
                   (p[13] & 0x80) && p[14] == steps[step].id) {
            advance();
        }
    }

    bool next(uint32_t now, uint8_t &id, uint8_t &arg) {
        if (attempts && now - last < 150u) return false;
        if (attempts >= 3) advance();
        if (step == 4) {
            if (streaming || now - last < 1500u) return false;
            step = 0;
        }
        id = steps[step].id;
        arg = steps[step].arg;
        return true;
    }

    void sent(uint32_t now) {
        ++attempts;
        last = now;
    }
};

} // namespace switchbridge
