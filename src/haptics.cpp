#include "switch_bridge/haptics.h"

#include <algorithm>

namespace switchbridge {

namespace {

constexpr uint32_t kQ15One = 32768u;

uint32_t q15_clamp(uint32_t value)
{
    return std::min(value, kQ15One);
}

uint32_t q15_weight(uint32_t value, uint32_t percent)
{
    return (value * percent + 50u) / 100u;
}

} // namespace

bool switch_rumble_packet_is_silent(const SwitchRumblePacket &packet)
{
    const bool all_zero =
        packet[0] == 0 && packet[1] == 0 && packet[2] == 0 && packet[3] == 0;
    // Frequency may vary even at zero amplitude. The low band uses a 0x40 bias.
    const bool neutral = (packet[1] & 0xfeu) == 0 &&
                         (packet[2] & 0x80u) == 0 && packet[3] == 0x40;
    return all_zero || neutral;
}

uint32_t switch_rumble_amplitude_q15(const SwitchRumblePacket &packet)
{
    if (switch_rumble_packet_is_silent(packet)) {
        return 0;
    }

    const uint32_t high = ((packet[1] & 0xfeu) * kQ15One + 127u) / 254u;
    const uint32_t low = (packet[3] * kQ15One + 127u) / 255u;
    return q15_clamp(q15_weight(high, 78u) + q15_weight(low, 22u));
}

uint32_t switch_rumble_texture_q15(const SwitchRumblePacket &packet)
{
    if (switch_rumble_packet_is_silent(packet)) {
        return 0;
    }

    const uint32_t high_freq = (static_cast<uint32_t>(packet[0]) << 1u) |
                               (packet[1] & 0x01u);
    const uint32_t low_freq = packet[2] & 0x7fu;
    const uint32_t high_unit = (high_freq * kQ15One + 255u) / 511u;
    const uint32_t low_unit = (low_freq * kQ15One + 63u) / 127u;
    return q15_clamp(q15_weight(high_unit, 65u) + q15_weight(low_unit, 35u));
}

namespace {

// The two most significant bits distinguish absolute and compressed samples.
// Track amplitude only: frequency commands must not inject motor energy.
constexpr int kSilent = -256;

int absolute_level(unsigned code)
{
    if (!code) return kSilent;
    if (code < 16) return 8 * int(code) - 248;
    if (code < 32) return 2 * int(code) - 158;
    return int(code) - 127;
}

void update_band(int &level, unsigned command)
{
    if (!command) {
        level = kSilent;
    } else if (command <= 11) {
        level = -16 * (int(command) - 1);
    } else if (command >= 17) {
        constexpr int deltas[] = {4, 1, 0, -1, -4};
        level = std::clamp(level + deltas[(command - 17) / 3], kSilent, 0);
    }
}

void decode_grip(const SwitchRumblePacket &p, int (&bands)[2], int (&peak)[2])
{
    const uint32_t word = uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
                          (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    const unsigned type = word >> 30;
    auto sample = [&]() {
        for (unsigned b = 0; b < 2; ++b) peak[b] = std::max(peak[b], bands[b]);
    };
    auto pair = [&](unsigned offset) {
        update_band(bands[0], (word >> (offset + 5)) & 31);
        update_band(bands[1], (word >> offset) & 31);
        sample();
    };
    if (type == 0) {
        bands[0] = bands[1] = kSilent;
    } else if (type == 3 || (type == 2 && !(word & 1023)) ||
               (type == 1 && !(word & 0xfffff))) {
        for (unsigned i = 0; i < type; ++i) pair(20 - 10 * i);
    } else if (type == 1 && !(word & 3)) {
        bands[0] = absolute_level((word >> 23) & 127);
        bands[1] = absolute_level((word >> 9) & 127);
        sample();
    } else {
        const unsigned band = word & 1;
        if (type == 2 || !(word & 4)) {
            bands[band] = absolute_level((word >> 23) & 127);
        }
        if (type == 2) update_band(bands[1 - band], (word >> 18) & 31);
        sample();
        if (type == 2) {
            pair(8);
        } else {
            pair(13);
            pair(3);
        }
    }
}

uint8_t motor_strength(int level)
{
    // Suppress the bottom 1/32 of linear amplitude. Use a small fixed
    // fractional octave table so the USB callback never calls exp2().
    if (level <= -160) return 0;
    constexpr uint16_t scale[] = {
        65535,64131,62756,61411,60096,58807,57547,56314,
        55108,53927,52771,51640,50535,49452,48392,47355,
        46341,45348,44376,43425,42495,41584,40693,39821,
        38968,38133,37316,36516,35734,34968,34219,33485
    };
    const unsigned attenuation = unsigned(-level);
    const unsigned shift = 16 + attenuation / 32;
    return uint8_t((255u * scale[attenuation % 32] + (1u << (shift - 1))) >> shift);
}

} // namespace

HapticCommand SwitchRumbleTranslator::translate(const SwitchRumblePacket &left,
                                                const SwitchRumblePacket &right)
{
    int peak[] = {kSilent, kSilent};
    decode_grip(left, levels_[0], peak);
    decode_grip(right, levels_[1], peak);
    HapticCommand out{};
    // DualSense compatibility rumble uses the left motor for bass and
    // the right motor for treble, irrespective of the source grip.
    out.left_motor = motor_strength(peak[0]);
    out.right_motor = motor_strength(peak[1]);
    out.active = out.left_motor || out.right_motor;
    return out;
}

void SwitchRumbleTranslator::reset()
{
    for (auto &grip : levels_) grip[0] = grip[1] = kSilent;
}

} // namespace switchbridge
