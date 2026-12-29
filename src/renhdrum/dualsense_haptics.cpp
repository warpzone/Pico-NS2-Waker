#include "switch_bridge/renhdrum_haptics.h"
#include "switch_bridge/dualsense_output.h"
#include <algorithm>
#include <cmath>

namespace switchbridge {
namespace {

constexpr float kOutputCeiling = 0.8f;
constexpr float kSampleRate = 48000.0f;
constexpr unsigned kBufferFrames = 256;
constexpr unsigned kDownsample = 16;
constexpr unsigned kPcmFrames = 32;
constexpr float kSmoothing = 0.0051947935f; // 1 - exp(-1000 / (48000 * 4))
constexpr float kDefaultLowFrequency = 160.0f;
constexpr float kDefaultHighFrequency = 320.0f;
constexpr float kMinFrequency = 20.0f;
constexpr float kMaxFrequency = 1000.0f;
constexpr uint32_t kSilenceWatchdogFrames = 48000;

float shaped_amplitude(float amplitude, DualSenseHapticsMode mode)
{
    if (!std::isfinite(amplitude)) return 0.0f;
    amplitude = std::clamp(amplitude, 0.0f, 1.0f);
    if (mode == DualSenseHapticsMode::Switch2Mode2) {
        if (amplitude <= 0.001f) return 0.0f;
        const double shaped = 3.5 * std::pow(double(amplitude), 0.75);
        return float(std::min(1.0, shaped));
    }
    return amplitude > 0.0f ? float(std::sqrt(double(amplitude))) : 0.0f;
}

float safe_frequency(float frequency, float fallback)
{
    if (!std::isfinite(frequency) || frequency <= 0.0f) return fallback;
    return std::clamp(frequency, kMinFrequency, kMaxFrequency);
}

DualSenseHapticsSide make_side(const HapticTone (&tones)[2],
                               DualSenseHapticsMode mode)
{
    DualSenseHapticsSide side{};
    side.amp_low = shaped_amplitude(tones[0].amplitude, mode);
    side.freq_low = safe_frequency(tones[0].hz, kDefaultLowFrequency);
    side.amp_high = shaped_amplitude(tones[1].amplitude, mode);
    side.freq_high = safe_frequency(tones[1].hz, kDefaultHighFrequency);
    const float total = side.amp_low + side.amp_high;
    if (total > 1.0f) {
        const float scale = 1.0f / total;
        side.amp_low *= scale;
        side.amp_high *= scale;
    }
    return side;
}

float raw_amplitude_sum(const HapticTone (&tones)[2])
{
    float total = 0.0f;
    for (const auto &tone : tones) {
        if (std::isfinite(tone.amplitude))
            total += std::clamp(tone.amplitude, 0.0f, 1.0f);
    }
    return total;
}

bool side_active(const DualSenseHapticsSide &side)
{
    return side.amp_low > 0.0001f || side.amp_high > 0.0001f;
}

} // namespace

void DualSenseHaptics::set_mode(DualSenseHapticsMode mode)
{
    mode_ = mode;
}

void DualSenseHaptics::update_side(unsigned side, const HapticTone (&tones)[2])
{
    const DualSenseHapticsSide converted = make_side(tones, mode_);
    const float raw_sum = raw_amplitude_sum(tones);
    latest_[side] = converted;
    latest_raw_amp_sum_[side] = raw_sum;

    // RenHDrum Mode 2 keeps the strongest input that arrives during a DSP slot.
    // Standard mode follows each input update immediately.
    if (!slot_dirty_[side] || mode_ != DualSenseHapticsMode::Switch2Mode2 ||
        raw_sum >= raw_amp_sum_[side]) {
        target_[side] = converted;
        raw_amp_sum_[side] = raw_sum;
    }
    slot_dirty_[side] = true;
    frames_since_set_ = 0;
}

void DualSenseHaptics::submit(const HapticSample &sample)
{
    update_side(0, sample.tone[0]);
    update_side(1, sample.tone[1]);
    preset_ticks_ = 0;
}

void DualSenseHaptics::submit_sequence(const HapticSample *samples,
                                       unsigned count)
{
    if (!samples) return;
    constexpr unsigned capacity = 12;
    count = std::min(count, 3u);
    if (!pending_count_) pending_frames_until_next_ = 0;
    // New input reports are chronological blocks. If an unusually long delay
    // left old entries queued, discard the oldest entries to keep latency low.
    while (pending_count_ + count > capacity) {
        pending_head_ = (pending_head_ + 1u) % capacity;
        --pending_count_;
    }
    for (unsigned i = 0; i < count; ++i) {
        const unsigned tail = (pending_head_ + pending_count_) % capacity;
        pending_samples_[tail] = samples[i];
        ++pending_count_;
    }
}

void DualSenseHaptics::start_slot()
{
    frames_since_set_ = std::min<uint32_t>(
        frames_since_set_ + kBufferFrames, kSilenceWatchdogFrames);
    if (frames_since_set_ >= kSilenceWatchdogFrames) {
        target_[0] = target_[1] = {};
        latest_[0] = latest_[1] = {};
        raw_amp_sum_[0] = raw_amp_sum_[1] = 0.0f;
        latest_raw_amp_sum_[0] = latest_raw_amp_sum_[1] = 0.0f;
    }

    slot_[0] = target_[0];
    slot_[1] = target_[1];
    target_[0] = latest_[0];
    target_[1] = latest_[1];
    raw_amp_sum_[0] = latest_raw_amp_sum_[0];
    raw_amp_sum_[1] = latest_raw_amp_sum_[1];
    slot_dirty_[0] = slot_dirty_[1] = false;

    if (preset_ticks_) {
        --preset_ticks_;
        for (auto &side : slot_) {
            side = {};
            side.amp_low = 0.32f;
            side.freq_low = kDefaultLowFrequency;
        }
    }
    slot_frames_left_ = kBufferFrames;
}

void DualSenseHaptics::next_dsp_sample(float (&out)[2])
{
    if (pending_count_) {
        if (pending_frames_until_next_) {
            --pending_frames_until_next_;
        } else {
            constexpr unsigned capacity = 12;
            const HapticSample &sample = pending_samples_[pending_head_];
            update_side(0, sample.tone[0]);
            update_side(1, sample.tone[1]);
            preset_ticks_ = 0;
            pending_head_ = (pending_head_ + 1u) % capacity;
            --pending_count_;
            // Switch 2 report samples describe consecutive 5 ms slots.
            // The RenHDrum DSP runs at 48 kHz, so schedule the next input at
            // exactly 240 generated frames; its own 256-frame peak-selection
            // slots remain unchanged.
            if (pending_count_) pending_frames_until_next_ = 239;
        }
    }

    if (!slot_frames_left_) start_slot();
    --slot_frames_left_;

    for (unsigned side = 0; side < 2; ++side) {
        auto &voice = voice_[side];
        const auto &target = slot_[side];
        voice.amp_low += (target.amp_low - voice.amp_low) * kSmoothing;
        voice.amp_high += (target.amp_high - voice.amp_high) * kSmoothing;
        voice.freq_low += (target.freq_low - voice.freq_low) * kSmoothing;
        voice.freq_high += (target.freq_high - voice.freq_high) * kSmoothing;

        voice.phase_low += double(voice.freq_low) / kSampleRate;
        voice.phase_high += double(voice.freq_high) / kSampleRate;
        if (voice.phase_low >= 1.0) voice.phase_low -= 1.0;
        if (voice.phase_high >= 1.0) voice.phase_high -= 1.0;

        const double low = double(voice.amp_low) *
            std::sin(2.0 * 3.14159265358979323846 * voice.phase_low);
        const double high = double(voice.amp_high) *
            std::sin(2.0 * 3.14159265358979323846 * voice.phase_high);
        const double combined = std::clamp(low + high, -1.0, 1.0);
        out[side] = float(combined * double(kOutputCeiling));
    }
}

bool DualSenseHaptics::render_pcm(HapticPcmFrame &out)
{
    out.fill(0);
    bool audible = false;
    for (unsigned frame = 0; frame < kPcmFrames; ++frame) {
        float sum[2]{};
        for (unsigned decimation = 0; decimation < kDownsample; ++decimation) {
            float sample[2]{};
            next_dsp_sample(sample);
            sum[0] += sample[0];
            sum[1] += sample[1];
        }
        for (unsigned side = 0; side < 2; ++side) {
            const float mean = sum[side] / float(kDownsample);
            const int value = std::clamp(
                int(std::lround(mean * 127.0f)), -128, 127);
            out[frame * 2 + side] = static_cast<int8_t>(value);
            audible |= value != 0;
        }
    }
    return audible;
}

void DualSenseHaptics::stop()
{
    target_[0] = target_[1] = {};
    latest_[0] = latest_[1] = {};
    slot_[0] = slot_[1] = {};
    raw_amp_sum_[0] = raw_amp_sum_[1] = 0.0f;
    latest_raw_amp_sum_[0] = latest_raw_amp_sum_[1] = 0.0f;
    slot_dirty_[0] = slot_dirty_[1] = false;
    pending_head_ = 0;
    pending_count_ = 0;
    pending_frames_until_next_ = 0;
    voice_[0] = {};
    voice_[1] = {};
    frames_since_set_ = 0;
    slot_frames_left_ = 0;
    preset_ticks_ = 0;
}

void DualSenseHaptics::preset(uint8_t id)
{
    constexpr unsigned lengths[] = {40, 160, 16, 24, 30};
    if (id > 5) return;
    stop();
    if (id) preset_ticks_ = lengths[id - 1];
}

bool DualSenseHaptics::active() const
{
    return pending_count_ != 0 ||
        side_active(target_[0]) || side_active(target_[1]) ||
        side_active(latest_[0]) || side_active(latest_[1]) ||
        side_active(slot_[0]) || side_active(slot_[1]) ||
        voice_[0].amp_low > 0.0001f || voice_[0].amp_high > 0.0001f ||
        voice_[1].amp_low > 0.0001f || voice_[1].amp_high > 0.0001f ||
        preset_ticks_ != 0;
}

} // namespace switchbridge
