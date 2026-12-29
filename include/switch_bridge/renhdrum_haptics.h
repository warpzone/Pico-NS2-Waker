#pragma once

#include <array>
#include <cstdint>

namespace switchbridge {

struct HapticTone {
    float hz = 0.0f;
    float amplitude = 0.0f;
};

struct HapticSample {
    HapticTone tone[2][2]{};
};

enum class DualSenseHapticsMode : uint8_t {
    Standard,
    Switch2Mode2,
};

using HapticPcmFrame = std::array<int8_t, 64>;
using HapticFrame = std::array<uint8_t, 142>;

struct DualSenseHapticsSide {
    float amp_low = 0.0f;
    float freq_low = 160.0f;
    float amp_high = 0.0f;
    float freq_high = 320.0f;
};

struct DualSenseHapticsVoice {
    double phase_low = 0.0;
    double phase_high = 0.0;
    float amp_low = 0.0f;
    float amp_high = 0.0f;
    float freq_low = 160.0f;
    float freq_high = 320.0f;
};

class DualSenseHaptics;

// Bluetooth cadence and 0x32 report serialization live outside the DSP. A
// future combined 0x36 composer can consume the same PCM block alongside
// optional speaker and trigger state without forking the haptic engine.
class DualSenseBtHapticsOutput {
public:
    void reset();
    bool render(DualSenseHaptics &dsp, uint32_t us, uint8_t sequence,
                HapticFrame &out);

private:
    uint32_t due_us_ = 0;
    bool playing_ = false;
    bool buffering_ = false;
    uint32_t first_us_ = 0;
    uint8_t packet_ = 0;
    uint8_t tick_ = 0;
};

// RenHDrum's DualSense DSP core, adapted to the Pico's report-paced Bluetooth
// output. Its public render method is a compatibility facade; the Bluetooth
// scheduler/serializer remains an independent member for future report types.
class DualSenseHaptics {
public:
    void set_mode(DualSenseHapticsMode mode);
    void submit(const HapticSample &sample);
    void submit_sequence(const HapticSample *samples, unsigned count);
    void preset(uint8_t id);
    void stop();
    bool render(uint32_t us, uint8_t sequence, HapticFrame &out);

private:
    friend class DualSenseBtHapticsOutput;
    bool active() const;
    bool render_pcm(HapticPcmFrame &out);
    void update_side(unsigned side, const HapticTone (&tones)[2]);
    void start_slot();
    void next_dsp_sample(float (&out)[2]);

    DualSenseHapticsMode mode_ = DualSenseHapticsMode::Standard;
    DualSenseHapticsSide target_[2]{};
    DualSenseHapticsSide latest_[2]{};
    DualSenseHapticsSide slot_[2]{};
    float raw_amp_sum_[2]{};
    float latest_raw_amp_sum_[2]{};
    bool slot_dirty_[2]{};
    std::array<HapticSample, 12> pending_samples_{};
    unsigned pending_head_ = 0;
    unsigned pending_count_ = 0;
    unsigned pending_frames_until_next_ = 0;
    DualSenseHapticsVoice voice_[2]{};
    uint32_t frames_since_set_ = 0;
    unsigned slot_frames_left_ = 0;

    unsigned preset_ticks_ = 0;
    DualSenseBtHapticsOutput output_{};
};

} // namespace switchbridge
