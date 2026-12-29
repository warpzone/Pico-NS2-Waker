#include "switch_bridge/pro2_gamepad.h"
#include "switch_bridge/switch_pro.h"
#include <algorithm>
#include <cmath>

namespace switchbridge {

SwitchReport Pro2Motion::input(const SwitchProState &s, uint32_t us, uint8_t features)
{
    SwitchReport r{};
    r[0] = 9;
    r[1] = counter_++;
    r[2] = (s.battery_connection >> 5) * 8 |
           ((s.battery_connection & 0x10) ? 2 : 0) | (s.battery_connection & 1);
    switch2_pro_button_bytes(s.buttons, &r[3]);
    pack_switch_stick12(&r[6], s.left_x, s.left_y);
    pack_switch_stick12(&r[9], s.right_x, s.right_y);
    r[12] = features & 0x20 ? 0x38 : 0x30;

    const uint32_t dt = started_ ? std::min<uint32_t>(us - last_us_, 15000u) : 0;
    last_us_ = us;
    started_ = true;
    if (!(features & 4) || !s.has_imu) return r;

    // Rotate the existing Switch 1 axes back into the Pro 2 frame.
    // DualSense gyro units are 1024 counts per 60 degrees per second.
    const float k = dt * (3.14159265f / (6.f * 1024.f * 1000000.f));
    const float x = -s.gyro_y * k, y = s.gyro_x * k, z = s.gyro_z * k;
    const auto [a,b,c,d] = q_;
    q_[0] += d*x + b*z - c*y;
    q_[1] += d*y + c*x - a*z;
    q_[2] += d*z + a*y - b*x;
    q_[3] -= a*x + b*y + c*z;
    float norm = 0;
    unsigned largest = 3;
    for (unsigned i = 0; i < 4; ++i) {
        norm += q_[i] * q_[i];
        if (std::fabs(q_[i]) > std::fabs(q_[largest])) largest = i;
    }
    const float inv = 1.f / std::sqrt(norm);
    for (float &v : q_) v *= inv;

    // Compact USB motion block. 960 Hz clock, 12-bit timestamp, 4-bit delta.
    fraction_ += dt * 960;
    const unsigned delta = fraction_ / 1000000;
    fraction_ %= 1000000;
    ticks_ += delta;
    r[15] = 30;
    r[16] = uint8_t(ticks_);
    r[17] = ((ticks_ >> 8) & 15) | (delta << 4);
    r[19] = 12;
    r[20] = (largest + 1) % 4;
    const int accel[] = {-s.accel_y, s.accel_x, s.accel_z};
    for (unsigned i = 0; i < 3; ++i) {
        const float ratio = q_[(largest + 1 + i) % 4] / q_[largest];
        const uint32_t bits = std::min<uint32_t>(0x1ffffffu, uint32_t((ratio + 1.f) * 16777216.f));
        for (unsigned j = 0; j < 25; ++j) {
            const unsigned pos = 169 + 31*i + j;
            r[pos/8] |= ((bits >> j) & 1) << (pos%8);
        }
        const uint16_t value = uint16_t(std::clamp(accel[i], -8192, 8191));
        r[34+i*4] = uint8_t(value);
        r[35+i*4] = uint8_t(value >> 8);
    }
    return r;
}

} // namespace switchbridge
