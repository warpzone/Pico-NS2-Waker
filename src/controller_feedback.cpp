#include "switch_bridge/controller_feedback.h"

#include "switch_bridge/classic_hid_bt.h"
#include "switch_bridge/dualsense_output.h"
#include "switch_bridge/switch_usb.h"

#include <cstddef>
#include <cstring>

namespace switchbridge {

namespace {

constexpr uint32_t kCueDurationMs = 96;
constexpr uint32_t kBackMappingCueDurationMs = kCueDurationMs * 2u;

bool g_start_pending = false;
bool g_stop_pending = false;
ControllerFeedbackCue g_pending_cue = ControllerFeedbackCue::Connected;
uint32_t g_stop_at_ms = 0;
uint8_t g_dualsense_sequence = 0;

HapticCommand haptics_for_cue(ControllerFeedbackCue cue)
{
    HapticCommand command{};
    command.active = true;
    switch (cue) {
    case ControllerFeedbackCue::Connected:
        command.left_motor = 18;
        command.right_motor = 18;
        command.left_pulse = 36;
        command.right_pulse = 36;
        break;
    case ControllerFeedbackCue::WakeDisconnect:
        command.left_motor = 22;
        command.right_motor = 22;
        command.left_pulse = 44;
        command.right_pulse = 44;
        break;
    case ControllerFeedbackCue::BackMapping:
        command.left_motor = 54;
        command.right_motor = 54;
        command.left_pulse = 108;
        command.right_pulse = 108;
        break;
    }
    return command;
}

uint32_t duration_for_cue(ControllerFeedbackCue cue)
{
    return cue == ControllerFeedbackCue::BackMapping ? kBackMappingCueDurationMs
                                                     : kCueDurationMs;
}

bool send_dualsense_feedback(const HapticCommand &command)
{
    DualSenseOutputState state{};
    state.reset();
    if (command.active) {
        state.apply_haptics(command);
    } else {
        state.clear_motors();
    }
    return classic_hid_send_dualsense_output_report(
        state.build_report(g_dualsense_sequence++));
}

bool send_feedback(ControllerFeedbackCue, const HapticCommand &command)
{
    return classic_hid_is_connected() &&
           classic_hid_controller_kind() == BtControllerKind::DualSense &&
           send_dualsense_feedback(command);
}

} // namespace

void controller_feedback_play(ControllerFeedbackCue cue)
{
    g_pending_cue = cue;
    g_start_pending = true;
}

void controller_feedback_service(uint32_t now_ms)
{
    if (g_start_pending) {
        g_start_pending = false;
        if (send_feedback(g_pending_cue, haptics_for_cue(g_pending_cue))) {
            g_stop_pending = true;
            g_stop_at_ms = now_ms + duration_for_cue(g_pending_cue);
        }
    }

    if (g_stop_pending &&
        static_cast<int32_t>(now_ms - g_stop_at_ms) >= 0) {
        HapticCommand stop{};
        (void)send_feedback(g_pending_cue, stop);
        g_stop_pending = false;
    }
}

} // namespace switchbridge
