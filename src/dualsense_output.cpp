#include "switch_bridge/dualsense_output.h"

#if __has_include("pico.h")
#include "pico.h"
#else
#define __not_in_flash_func(name) name
#endif

#include <algorithm>

namespace switchbridge {

namespace {

constexpr uint8_t kDefaultMicVolume = 0x25;
constexpr uint8_t kDefaultHeadphoneVolume = 0x78;

constexpr std::array<uint8_t, kDualSenseOutputStateSize> kInitialState = {
    0xfd, 0xf7, 0x00, 0x00, kDefaultHeadphoneVolume, 0x64, kDefaultMicVolume,
    0x09,
    0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x07, 0x00,
    0x00, 0x02, 0x01, 0x00, 0xff, 0xd7, 0x00,
};

constexpr std::size_t kRumbleRightOffset = 2;
constexpr std::size_t kRumbleLeftOffset = 3;
constexpr std::size_t kFlags0Offset = 0;
constexpr std::size_t kFlags1Offset = 1;
constexpr std::size_t kFlags38Offset = 38;
constexpr std::size_t kLightbarRedOffset = 44;
constexpr std::size_t kLightbarGreenOffset = 45;
constexpr std::size_t kLightbarBlueOffset = 46;
constexpr uint8_t kLightbarControlBit = 2;
constexpr uint8_t kLightbarSetupControlBit = 1;

constexpr uint32_t crc32_table_entry(uint32_t index)
{
    for (unsigned bit = 0; bit < 8; ++bit) {
        index = (index >> 1u) ^ (0xedb88320u & (0u - (index & 1u)));
    }
    return index;
}

constexpr auto make_crc32_table()
{
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < table.size(); ++i) {
        table[i] = crc32_table_entry(i);
    }
    return table;
}

constexpr auto kCrc32Lookup = make_crc32_table();

uint8_t __not_in_flash_func(mix_motor)(uint8_t body, uint8_t pulse)
{
    const uint16_t boosted_pulse = static_cast<uint16_t>(pulse) * 3u / 4u;
    return static_cast<uint8_t>(
        std::min<uint16_t>(255u, std::max<uint16_t>(body, boosted_pulse)));
}

void __not_in_flash_func(set_bit)(uint8_t &value, uint8_t bit, bool enabled)
{
    const uint8_t mask = static_cast<uint8_t>(1u << bit);
    if (enabled) {
        value = static_cast<uint8_t>(value | mask);
    } else {
        value = static_cast<uint8_t>(value & ~mask);
    }
}

} // namespace

void __not_in_flash_func(DualSenseOutputState::reset)()
{
    state_ = kInitialState;
}

void __not_in_flash_func(DualSenseOutputState::apply_haptics)(
    const HapticCommand &command)
{
    state_[kRumbleLeftOffset] = mix_motor(command.left_motor, command.left_pulse);
    state_[kRumbleRightOffset] = mix_motor(command.right_motor, command.right_pulse);

    const bool active = motors_active();
    set_bit(state_[kFlags0Offset], 0, true);
    set_bit(state_[kFlags0Offset], 1, active);
    set_bit(state_[kFlags38Offset], 2, true);
}

void __not_in_flash_func(DualSenseOutputState::clear_motors)()
{
    state_[kRumbleLeftOffset] = 0;
    state_[kRumbleRightOffset] = 0;
    set_bit(state_[kFlags0Offset], 0, true);
    set_bit(state_[kFlags0Offset], 1, false);
    set_bit(state_[kFlags38Offset], 2, true);
}

void DualSenseOutputState::select_waveform_haptics()
{
    clear_motors();
    // Clear both the original and enhanced compatibility rumble enables.
    set_bit(state_[kFlags0Offset], 0, false);
    set_bit(state_[kFlags38Offset], 2, false);
}

bool __not_in_flash_func(DualSenseOutputState::set_lightbar_color)(
    uint8_t red, uint8_t green, uint8_t blue)
{
    if (state_[kLightbarRedOffset] == red &&
        state_[kLightbarGreenOffset] == green &&
        state_[kLightbarBlueOffset] == blue &&
        (state_[kFlags1Offset] & (1u << kLightbarControlBit)) != 0 &&
        (state_[kFlags38Offset] & (1u << kLightbarSetupControlBit)) == 0) {
        return false;
    }

    state_[kLightbarRedOffset] = red;
    state_[kLightbarGreenOffset] = green;
    state_[kLightbarBlueOffset] = blue;
    set_bit(state_[kFlags1Offset], kLightbarControlBit, true);
    // The setup flag's LIGHT_OUT value is for initialization and would
    // otherwise keep overriding the explicitly selected RGB color.
    set_bit(state_[kFlags38Offset], kLightbarSetupControlBit, false);
    return true;
}

bool __not_in_flash_func(DualSenseOutputState::motors_active)() const
{
    return state_[kRumbleLeftOffset] != 0 || state_[kRumbleRightOffset] != 0;
}

void __not_in_flash_func(DualSenseOutputState::copy_state_block)(
    uint8_t *out, std::size_t size) const
{
    if (out == nullptr) {
        return;
    }

    std::fill(out, out + size, 0);
    const std::size_t copy_size = std::min<std::size_t>(state_.size(), size);
    std::copy(state_.begin(), state_.begin() + copy_size, out);
}

DualSenseBtOutputReport __not_in_flash_func(DualSenseOutputState::build_report)(
    uint8_t sequence) const
{
    DualSenseBtOutputReport report{};
    report[0] = 0x31;
    report[1] = static_cast<uint8_t>((sequence & 0x0fu) << 4u);
    report[2] = 0x10;
    std::copy(state_.begin(), state_.end(), report.begin() + 3);
    fill_dualsense_output_crc(report);
    return report;
}

uint32_t __not_in_flash_func(dualsense_crc32_seeded)(uint8_t seed,
                                                     const uint8_t *data,
                                                     std::size_t size)
{
    uint32_t crc = 0xffffffffu;
    crc = (crc >> 8u) ^ kCrc32Lookup[(crc ^ seed) & 0xffu];

    while (size-- > 0) {
        crc = (crc >> 8u) ^ kCrc32Lookup[(crc ^ *data++) & 0xffu];
    }

    return ~crc;
}

uint32_t __not_in_flash_func(dualsense_output_crc32)(const uint8_t *data,
                                                     std::size_t size)
{
    return dualsense_crc32_seeded(0xa2u, data, size);
}

void __not_in_flash_func(fill_dualsense_output_crc)(
    DualSenseBtOutputReport &report)
{
    fill_dualsense_output_crc(report.data(), report.size());
}

void __not_in_flash_func(fill_dualsense_output_crc)(uint8_t *report,
                                                    std::size_t size)
{
    if (report == nullptr || size < 4u) {
        return;
    }

    const uint32_t crc =
        dualsense_output_crc32(report, size - 4u);
    report[size - 4u] = static_cast<uint8_t>(crc);
    report[size - 3u] = static_cast<uint8_t>(crc >> 8u);
    report[size - 2u] = static_cast<uint8_t>(crc >> 16u);
    report[size - 1u] = static_cast<uint8_t>(crc >> 24u);
}

} // namespace switchbridge
