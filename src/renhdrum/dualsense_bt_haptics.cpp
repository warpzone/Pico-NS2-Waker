#include "switch_bridge/renhdrum_haptics.h"
#include "switch_bridge/dualsense_output.h"

namespace switchbridge {
namespace {

constexpr uint32_t kFirstReportBufferUs = 11000;
constexpr uint8_t kBluetoothBufferLength = 0xff;
constexpr unsigned kPcmOffset = 13;

} // namespace

bool DualSenseHaptics::render(uint32_t us, uint8_t sequence, HapticFrame &out)
{
    return output_.render(*this, us, sequence, out);
}

void DualSenseBtHapticsOutput::reset()
{
    due_us_ = 0;
    playing_ = false;
    buffering_ = false;
    first_us_ = 0;
    packet_ = 0;
    tick_ = 0;
}

bool DualSenseBtHapticsOutput::render(DualSenseHaptics &dsp, uint32_t us,
                                      uint8_t sequence, HapticFrame &out)
{
    if (!dsp.active() && !playing_) {
        buffering_ = false;
        return false;
    }
    if (playing_ && int32_t(us - due_us_) < 0) return false;

    if (!playing_) {
        if (!buffering_) {
            buffering_ = true;
            first_us_ = us;
        }
        if (us - first_us_ < kFirstReportBufferUs) return false;
    }
    buffering_ = false;

    if (!playing_ || us - due_us_ > 10667u) due_us_ = us;
    due_us_ += tick_ == 2 ? 10666u : 10667u;
    tick_ = uint8_t((tick_ + 1u) % 3u);

    HapticPcmFrame pcm{};
    const bool audible = dsp.render_pcm(pcm);
    const bool send = audible || playing_;
    playing_ = audible;
    if (!send) return false;

    out = {};
    out[0] = 0x32;
    out[1] = uint8_t((sequence & 0x0fu) << 4u);
    out[2] = 0x91;
    out[3] = 7;
    out[4] = 0xfe;
    out[9] = kBluetoothBufferLength;
    out[10] = packet_++;
    out[11] = 0x92;
    out[12] = 64;
    for (unsigned i = 0; i < pcm.size(); ++i)
        out[kPcmOffset + i] = static_cast<uint8_t>(pcm[i]);
    fill_dualsense_output_crc(out.data(), out.size());
    return true;
}

} // namespace switchbridge
