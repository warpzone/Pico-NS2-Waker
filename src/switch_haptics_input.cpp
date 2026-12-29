#include "switch_bridge/switch_haptics_input.h"

#include <algorithm>
#include <cmath>

namespace switchbridge {

namespace {

constexpr unsigned kPro2MaxFrequencyCode = 511;

struct DecodedRumbleSide {
    uint16_t low[3]{};
    uint16_t high[3]{};
    unsigned count = 0;
};

// Expands the packed AM/FM layouts documented by RenHDrum's encoder and
// round-trip tests. The upstream module is an encoder; applying the decoded
// tokens to persistent input state is the Switch-facing adapter here.
unsigned bit_field(uint32_t word, unsigned shift, unsigned width)
{
    return (word >> shift) & ((1u << width) - 1u);
}

uint16_t both_token(unsigned frequency, unsigned amplitude)
{
    return static_cast<uint16_t>(0x8080u | (frequency << 8u) | amplitude);
}

uint16_t frequency_token(unsigned frequency)
{
    return static_cast<uint16_t>(0x8000u | (frequency << 8u));
}

uint16_t amplitude_token(unsigned amplitude)
{
    return static_cast<uint16_t>(0x0080u | amplitude);
}

void append_pair(DecodedRumbleSide &out, uint16_t low, uint16_t high)
{
    if (out.count >= 3) return;
    out.low[out.count] = low;
    out.high[out.count] = high;
    ++out.count;
}

void append_five_bit_pair(DecodedRumbleSide &out, uint32_t word,
                          unsigned shift)
{
    append_pair(out, static_cast<uint16_t>(bit_field(word, shift + 5u, 5u)),
                static_cast<uint16_t>(bit_field(word, shift, 5u)));
}

DecodedRumbleSide decode_amfm_side(const uint8_t *bytes)
{
    DecodedRumbleSide out{};
    const uint32_t word = uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8u) |
                          (uint32_t(bytes[2]) << 16u) |
                          (uint32_t(bytes[3]) << 24u);
    const unsigned format = word >> 30u;
    switch (format) {
    case 0:
        // No samples are present; keep the motor's prior decoded state.
        break;
    case 1:
        if (bit_field(word, 0, 20) == 0) {
            append_five_bit_pair(out, word, 20);
        } else if (bit_field(word, 0, 2) == 0) {
            append_pair(out,
                        both_token(bit_field(word, 16, 7),
                                   bit_field(word, 23, 7)),
                        both_token(bit_field(word, 2, 7),
                                   bit_field(word, 9, 7)));
        } else {
            const unsigned value = bit_field(word, 23, 7);
            const uint16_t selected = bit_field(word, 2, 1)
                ? frequency_token(value) : amplitude_token(value);
            if (bit_field(word, 0, 1)) append_pair(out, 24, selected);
            else append_pair(out, selected, 24);
            append_five_bit_pair(out, word, 13);
            append_five_bit_pair(out, word, 3);
        }
        break;
    case 2:
        if (bit_field(word, 0, 10) == 0) {
            append_five_bit_pair(out, word, 20);
            append_five_bit_pair(out, word, 10);
        } else {
            const uint16_t channel = both_token(bit_field(word, 1, 7),
                                                bit_field(word, 23, 7));
            const uint16_t other = static_cast<uint16_t>(bit_field(word, 18, 5));
            if (bit_field(word, 0, 1)) append_pair(out, other, channel);
            else append_pair(out, channel, other);
            append_five_bit_pair(out, word, 8);
        }
        break;
    case 3:
        append_five_bit_pair(out, word, 20);
        append_five_bit_pair(out, word, 10);
        append_five_bit_pair(out, word, 0);
        break;
    }
    return out;
}

float amplitude7_log(unsigned code)
{
    if (code == 0) return -8.0f;
    if (code < 16) return 0.25f * float(code) - 7.75f;
    if (code < 32) return 0.0625f * float(code) - 4.9375f;
    return 0.03125f * float(code) - 3.96875f;
}

float frequency7_log(unsigned code)
{
    return 0.03125f * float(code) - 2.0f;
}

template <typename BandState>
void apply_five_bit_command(BandState &state, unsigned code)
{
    if (code == 0) {
        state.amplitude_log = -8.0f;
        state.frequency_log = 0.0f;
    } else if (code <= 11) {
        state.amplitude_log = -0.5f * float(code - 1u);
    } else if (code <= 16) {
        state.frequency_log = 0.1875f * float(int(code) - 14);
    } else {
        const unsigned command = code - 17u;
        const unsigned amplitude_group = command / 3u;
        const unsigned frequency_step = command % 3u;
        constexpr float kAmplitudeGroupDeltas[] = {
            0.125f, 0.03125f, 0.0f, -0.03125f, -0.125f
        };
        constexpr float kFrequencyDeltas[] = {0.03125f, 0.0f, -0.03125f};
        state.amplitude_log = std::clamp(
            state.amplitude_log + kAmplitudeGroupDeltas[amplitude_group],
            -8.0f, 0.0f);
        state.frequency_log = std::clamp(
            state.frequency_log + kFrequencyDeltas[frequency_step],
            -2.0f, 2.0f);
    }
}

template <typename BandState>
void apply_token(BandState &state, uint16_t token)
{
    if (token <= 31u) {
        apply_five_bit_command(state, token);
        return;
    }
    if (token & 0x8000u) {
        state.frequency_log = frequency7_log((token >> 8u) & 0x7fu);
        if (token & 0x80u) state.amplitude_log = amplitude7_log(token & 0x7fu);
    } else if (token & 0x80u) {
        state.amplitude_log = amplitude7_log(token & 0x7fu);
    }
}

template <typename BandState>
HapticTone output_tone(const BandState &state, bool high)
{
    const float amplitude = state.amplitude_log < -7.9375f
        ? 0.0f : std::exp2f(state.amplitude_log);
    const float center_frequency = high ? 320.0f : 160.0f;
    return {center_frequency * std::exp2f(state.frequency_log), amplitude};
}

template <typename BandState>
void apply_decoded_sample(const DecodedRumbleSide &decoded, unsigned index,
                          BandState (&state)[2],
                          HapticSample &out,
                          unsigned side)
{
    if (index < decoded.count) {
        apply_token(state[0], decoded.low[index]);
        apply_token(state[1], decoded.high[index]);
    }
    out.tone[side][0] = output_tone(state[0], false);
    out.tone[side][1] = output_tone(state[1], true);
}

} // namespace

bool SwitchHapticsDecoder::decode_hd_rumble(
    const uint8_t *left, const uint8_t *right,
    std::array<HapticSample, 3> &samples, unsigned &sample_count)
{
    sample_count = 0;
    if (!left || !right) return false;
    const DecodedRumbleSide decoded[2] = {
        decode_amfm_side(left), decode_amfm_side(right)
    };
    sample_count = std::max(decoded[0].count, decoded[1].count);
    for (unsigned i = 0; i < sample_count; ++i) {
        samples[i] = {};
        apply_decoded_sample(decoded[0], i, hd_rumble_state_[0], samples[i], 0);
        apply_decoded_sample(decoded[1], i, hd_rumble_state_[1], samples[i], 1);
    }
    return sample_count != 0;
}

void SwitchHapticsDecoder::reset()
{
    for (auto &side : hd_rumble_state_) {
        for (auto &tone : side) tone = {};
    }
}

bool SwitchHapticsDecoder::decode_hd_rumble2(
    const uint8_t *data, std::size_t size,
    std::array<HapticSample, 3> &samples, unsigned &sample_count) const
{
    sample_count = 0;
    if (!data || size < 33 || data[0] != 2) return false;
    unsigned n[2]{};
    for (unsigned side = 0; side < 2; ++side) {
        const uint8_t header = data[1+16*side];
        if (header && (header & 0xc0) != 0x40) return false;
        n[side] = (header >> 4) & 3;
    }
    const unsigned slices = std::max(n[0], n[1]);
    if (!slices) return false;
    sample_count = slices;
    for (unsigned t = 0; t < slices; ++t) {
        HapticSample &next = samples[t];
        next = {};
        for (unsigned side = 0; side < 2; ++side) {
            if (t >= n[side]) continue;
            const auto *p = data + 2 + 16*side + 5*t;
            uint64_t word = 0;
            for (int i = 4; i >= 0; --i) word = (word << 8) | p[i];
            // The 40-bit word is high frequency/amplitude first, then low.
            // HapticSample and RenHDrum's DualSense DSP use low then high.
            const unsigned high_code = word & 1023u;
            const unsigned high_amplitude = (word >> 10u) & 1023u;
            const unsigned low_code = (word >> 20u) & 1023u;
            const unsigned low_amplitude = (word >> 30u) & 1023u;

            // The pinned RenHDrum Pro 2 encoder emits frequency codes 0..511.
            // The meaning of bit 9 above that range is not established, so do
            // not interpret those values as ordinary frequencies.
            if (high_code > kPro2MaxFrequencyCode ||
                low_code > kPro2MaxFrequencyCode) {
                sample_count = 0;
                return false;
            }

            // Invert RenHDrum's freq_code: round(96*log2(hz/10)).
            // Keep the full encoded amplitude; the DSP applies its own Mode 2
            // threshold and output limits.
            next.tone[side][0] = {
                10.f * std::exp2(low_code / 96.f),
                low_amplitude / 1023.f};
            next.tone[side][1] = {
                10.f * std::exp2(high_code / 96.f),
                high_amplitude / 1023.f};
        }
    }
    return true;
}


} // namespace switchbridge
