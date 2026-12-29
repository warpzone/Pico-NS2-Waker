#include "switch_bridge/pro2_gamepad.h"
#include "switch_bridge/switch_haptics_input.h"
#include "switch_bridge/renhdrum_haptics.h"
#include "switch_bridge/mapper.h"
#include "switch_bridge/bootsel_button.h"
#include "switch_bridge/controller_feedback.h"
#include "switch_bridge/classic_hid_bt.h"
#include "switch_bridge/dualsense_output.h"
#include "switch_bridge/dualsense_report.h"
#include "switch_bridge/procon2_handshake.h"
#include "switch_bridge/procon2_report.h"
#include "switch_bridge/persona_combo_filter.h"
#include "switch_bridge/switch_identity.h"
#include "switch_bridge/switch_pro.h"
#include "switch_bridge/switch_usb.h"
#include "switch_bridge/switch2_wake.h"
#include "switch_bridge/switch2_wake_runtime.h"
#include "switch_bridge/usb_descriptors.h"

#include "bsp/board_api.h"
#include "cyw43.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "tusb.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

using namespace switchbridge;

namespace {

SwitchUsbEmulator g_switch_usb;
DualSenseOutputState g_ds_output;
std::array<SwitchReport, 3> g_pending_reports{};
uint8_t g_pending_count = 0;
uint8_t g_ds_output_sequence = 0;
uint32_t g_last_haptics_ms = 0;
uint32_t g_last_ds_output_ms = 0;
bool g_ds_output_dirty = false;
bool g_usb_reconnect_pending = false;
uint32_t g_usb_reconnect_at_ms = 0;
Switch2WakeUsbState g_wake_usb_state;
uint32_t g_last_ds_buttons = 0;
bool g_home_wake_pending = false;
uint32_t g_home_wake_pending_ms = 0;
bool g_force_wake_pending = false;
bool g_auto_wake_armed = false;
uint32_t g_controller_connected_since_ms = 0;
SwitchHapticsDecoder g_haptics_decoder;
DualSenseHaptics g_haptics;
Pro2Motion g_motion;
PersonaComboFilter g_persona_combo_filter;

constexpr uint32_t kUsbInactiveDebounceMs = 1000;
constexpr uint32_t kHomeWakePendingWindowMs = 3000;
constexpr uint32_t kDualSensePowerOffCombo = kPsButton | kPsTriangle;

void configure_switch_identity_from_radio()
{
    // The CYW43 BTstack transport sets the controller's public Bluetooth
    // address to (Wi-Fi MAC + 1) on the last byte (see the SDK's
    // btstack_hci_transport_cyw43.c, restored to stock by
    // tools/patch-pico-cyw43-bdaddr.ps1). Mirror that here so the USB Switch Pro
    // persona reports the controller's *real* radio address. Keeping the
    // reported identity equal to the radio address is what allows a
    // general-purpose Switch 2 wake (the console can register this controller's
    // own address into its BLE wake whitelist), instead of borrowing a hardcoded
    // anomalous Joy-Con address.
    SwitchControllerBdAddr identity{};
    std::memcpy(identity.data(), cyw43_state.mac, identity.size());
    bool any_nonzero = false;
    bool any_not_ff = false;
    for (uint8_t b : identity) {
        any_nonzero = any_nonzero || b != 0x00u;
        any_not_ff = any_not_ff || b != 0xffu;
    }
    if (!any_nonzero || !any_not_ff) {
        // cyw43_state.mac is still zero before HCI reaches WORKING on some
        // boots. Do not turn that into 00:00:00:00:00:01; classic_hid_bt.cpp
        // will set the identity from BTstack's real local BD_ADDR later.
        return;
    }
    if (identity[5] == 0xffu) {
        // Avoid wrapping the last byte into 0x00 (unusable address). Fall back
        // to the captured Pro Controller identity in that rare case.
        switch_identity_set_bd_addr(kSwitchProControllerBdAddrFallback);
        return;
    }
    ++identity[5];
    switch_identity_set_bd_addr(identity);
}

void controller_addr_wire(uint8_t out[6])
{
    const SwitchControllerBdAddr &bd_addr = switch_identity_bd_addr();
    for (std::size_t i = 0; i < bd_addr.size(); ++i) {
        out[i] = bd_addr[bd_addr.size() - 1u - i];
    }
}

bool valid_addr_wire(const uint8_t addr[6])
{
    if (addr == nullptr) {
        return false;
    }
    bool any_nonzero = false;
    bool any_not_ff = false;
    for (std::size_t i = 0; i < 6u; ++i) {
        any_nonzero = any_nonzero || addr[i] != 0x00u;
        any_not_ff = any_not_ff || addr[i] != 0xffu;
    }
    return any_nonzero && any_not_ff;
}

bool procon2_extract_console_addr_wire(const uint8_t *request,
                                       std::size_t size,
                                       uint8_t out_addr_wire[6])
{
    if (request == nullptr || out_addr_wire == nullptr || size < 16u) {
        return false;
    }
    // Captured 0x03 bulk request:
    //   03 91 00 0d 00 08 00 00 01 00 <console addr wire[6]>
    if (request[0] != kProcon2ReportMac ||
        request[1] != kProcon2DirHostRequest) {
        return false;
    }
    if (!valid_addr_wire(&request[10])) {
        return false;
    }
    std::memcpy(out_addr_wire, &request[10], 6);
    return true;
}

bool pro2_mode()
{
    return usb_descriptors_controller_persona() == UsbControllerPersona::Switch2Pro;
}

struct LightbarColor {
    uint8_t red;
    uint8_t green;
    uint8_t blue;
};

constexpr LightbarColor kProLightbarColor{0, 200, 80};
constexpr LightbarColor kPro2LightbarColor{0, 80, 255};
constexpr LightbarColor kChargingLightbarColor{0, 220, 255};
constexpr LightbarColor kBatteryHalfLightbarColor{255, 160, 0};
constexpr LightbarColor kBatteryLowLightbarColor{255, 0, 0};

void set_dualsense_lightbar_color(LightbarColor color)
{
    if (g_ds_output.set_lightbar_color(color.red, color.green, color.blue)) {
        g_ds_output_dirty = true;
    }
}

void set_mode_lightbar_color()
{
    set_dualsense_lightbar_color(pro2_mode() ? kPro2LightbarColor
                                              : kProLightbarColor);
}

void update_dualsense_lightbar(const PlayStationInput &input)
{
    if (input.battery.charging) {
        set_dualsense_lightbar_color(kChargingLightbarColor);
    } else if (input.battery.percent >= 0 && input.battery.percent <= 30) {
        set_dualsense_lightbar_color(kBatteryLowLightbarColor);
    } else if (input.battery.percent <= 60 && input.battery.percent >= 0) {
        set_dualsense_lightbar_color(kBatteryHalfLightbarColor);
    } else {
        set_mode_lightbar_color();
    }
}

SwitchReport pro2_input()
{
    return g_motion.input(g_switch_usb.state(), time_us_32(), procon2_features());
}

void reset_gamepad()
{
    g_motion = {};
    g_haptics = {};
    g_pending_count = 0;
    g_switch_usb.reset_rumble();
    g_ds_output.clear_motors();
    g_ds_output_dirty = true;
    procon2_handshake_reset();
}

void disconnect_usb()
{
    g_wake_usb_state.disconnected(board_millis());
    tud_disconnect();
}

void request_usb_reconnect(uint32_t delay_ms = 250u)
{
    disconnect_usb();
    g_usb_reconnect_pending = true;
    g_usb_reconnect_at_ms = board_millis() + delay_ms;
}

// Both USB controller personas expose HID only; USB audio is disabled.
void select_switch_pro_persona()
{
    if (!pro2_mode()) return;
    reset_gamepad();
    usb_descriptors_set_controller_persona(UsbControllerPersona::SwitchPro);
    set_mode_lightbar_color();
    request_usb_reconnect();
}

void select_switch2_pro_persona()
{
    reset_gamepad();
    usb_descriptors_set_controller_persona(UsbControllerPersona::Switch2Pro);
    set_mode_lightbar_color();
    request_usb_reconnect();
}

void handle_persona_combo_request(PersonaComboRequest request)
{
    switch (request) {
    case PersonaComboRequest::SwitchPro:
        select_switch_pro_persona();
        break;
    case PersonaComboRequest::Switch2Pro:
        select_switch2_pro_persona();
        break;
    case PersonaComboRequest::ForceWake:
        g_force_wake_pending = true;
        break;
    case PersonaComboRequest::None:
        break;
    }
}

void push_pending(const SwitchReport &report)
{
    if (g_pending_count >= g_pending_reports.size()) {
        return;
    }
    g_pending_reports[g_pending_count++] = report;
}

bool __not_in_flash_func(pop_pending)(SwitchReport &report)
{
    if (g_pending_count == 0) {
        return false;
    }

    report = g_pending_reports[0];
    for (uint8_t i = 1; i < g_pending_count; ++i) {
        g_pending_reports[i - 1] = g_pending_reports[i];
    }
    --g_pending_count;
    return true;
}

void __not_in_flash_func(send_report)(const SwitchReport &report)
{
    (void)tud_hid_report(report[0], report.data() + 1, report.size() - 1);
}

bool bt_controller_is_dualsense()
{
    return classic_hid_controller_kind() == BtControllerKind::DualSense;
}

bool bt_controller_connected()
{
    return classic_hid_is_connected() && bt_controller_is_dualsense();
}

void __not_in_flash_func(on_classic_hid_data)(ClassicHidChannel channel,
                                               const uint8_t *data,
                                               std::size_t size)
{
    if (channel != ClassicHidChannel::Interrupt) {
        return;
    }

    if (!bt_controller_is_dualsense()) return;

    if (size >= 4u && data[0] == 0xa1 && data[1] == 0x31 &&
        (data[2] & 0x02u) != 0) {
        return;
    }

    PlayStationInput input{};
    if (!parse_dualsense_bt_report(data, size, input)) {
        return;
    }

    const uint32_t now = board_millis();
    const PersonaComboFilterResult combo =
        g_persona_combo_filter.process(input.buttons, now);
    input.buttons = combo.buttons;
    handle_persona_combo_request(combo.request);

    const bool power_off_combo_down =
        (input.buttons & kDualSensePowerOffCombo) == kDualSensePowerOffCombo;
    if (power_off_combo_down &&
        (g_last_ds_buttons & kDualSensePowerOffCombo) !=
            kDualSensePowerOffCombo) {
        (void)classic_hid_power_off_active_controller();
    }

    const bool home_down = (input.buttons & kPsButton) != 0;
    const bool home_edge = home_down && (g_last_ds_buttons & kPsButton) == 0;
    g_last_ds_buttons = input.buttons;
    if (home_edge) {
        g_home_wake_pending = true;
        g_home_wake_pending_ms = now;
    }

    const bool mute_button_down = (input.buttons & kPsMute) != 0;
    update_dualsense_lightbar(input);
    auto mapped = map_playstation_to_switch(input);
    if (pro2_mode() && mute_button_down) mapped.buttons |= kNsC;
    g_switch_usb.set_state(mapped);
}

void __not_in_flash_func(apply_switch_feedback)(
    const SwitchUsbFeedback &feedback)
{
    if (!feedback.has_rumble) {
        return;
    }

    g_haptics.set_mode(DualSenseHapticsMode::Standard);
    std::array<HapticSample, 3> samples{};
    unsigned sample_count = 0;
    if (g_haptics_decoder.decode_hd_rumble(
            feedback.left_rumble.data(), feedback.right_rumble.data(),
            samples, sample_count)) {
        // Advance decoder state through the full packed report, then emit only
        // its first sample, matching the Switch 1 vibration processor cadence.
        if (sample_count) g_haptics.submit(samples[0]);
    }
    // Switch Pro HD Rumble now uses the same DualSense waveform path as Pro 2.
    g_ds_output.clear_motors();
    g_ds_output_dirty = true;
}

void __not_in_flash_func(service_classic_hid_connection)()
{
    static bool was_connected = false;
    const bool connected = bt_controller_connected();
    if (connected == was_connected) return;
    was_connected = connected;

    if (!connected) {
        g_ds_output.reset();
        g_haptics_decoder.reset();
        g_haptics.stop();
        reset_gamepad();
        g_ds_output_dirty = false;
        g_last_ds_buttons = 0;
        g_persona_combo_filter.reset();
        g_auto_wake_armed = false;
        g_usb_reconnect_pending = false;
        usb_descriptors_set_controller_persona(UsbControllerPersona::SwitchPro);
        disconnect_usb();

        PlayStationInput neutral{};
        neutral.has_imu = true;
        g_switch_usb.set_state(map_playstation_to_switch(neutral));
        return;
    }

    g_auto_wake_armed = true;
    g_controller_connected_since_ms = board_millis();
    select_switch2_pro_persona();
    g_ds_output.reset();
    set_mode_lightbar_color();
    g_ds_output_dirty = true;
    // No compatibility rumble cue while initializing native haptics.
}

void __not_in_flash_func(service_usb_wake_tracking)()
{
    g_wake_usb_state.update(tud_mounted(), tud_suspended(), board_millis());
}

bool __not_in_flash_func(usb_sleep_candidate)(uint32_t now)
{
    return g_wake_usb_state.sleep_candidate(now, g_usb_reconnect_pending,
                                            kUsbInactiveDebounceMs);
}

void __not_in_flash_func(service_switch2_wake_policy)()
{
    const uint32_t now = board_millis();
    const bool usb_active = g_wake_usb_state.active();

    if (g_force_wake_pending) {
        g_force_wake_pending = false;
        if (switch2_wake_request(true)) {
            g_home_wake_pending = false;
            g_auto_wake_armed = false;
        } else {
            std::printf("[S2WK] Forced wake unavailable: no target or attempt busy\n");
        }
    }

    if (usb_active) {
        g_home_wake_pending = false;
        g_auto_wake_armed = false;
    }

    if (g_home_wake_pending) {
        if (usb_active ||
            now - g_home_wake_pending_ms > kHomeWakePendingWindowMs) {
            g_home_wake_pending = false;
        } else if (usb_sleep_candidate(now) && switch2_wake_has_target() &&
                   switch2_wake_request()) {
            g_home_wake_pending = false;
            g_auto_wake_armed = false;
        }
    }

    if (g_auto_wake_armed && bt_controller_connected()) {
        if (usb_active) {
            g_auto_wake_armed = false;
        } else if (now - g_controller_connected_since_ms >= kUsbInactiveDebounceMs &&
                   usb_sleep_candidate(now) && switch2_wake_has_target() &&
                   switch2_wake_request()) {
            g_auto_wake_armed = false;
        }
    }

    switch2_wake_service(usb_active);
}

void __not_in_flash_func(service_dualsense_output)()
{
    if (!classic_hid_is_connected() || !bt_controller_is_dualsense()) {
        return;
    }

    const uint32_t now = board_millis();
    if (g_ds_output.motors_active() && now - g_last_haptics_ms > 96u) {
        g_ds_output.clear_motors();
        g_switch_usb.reset_rumble();
        g_ds_output_dirty = true;
    }

    if (!g_ds_output_dirty &&
        (!g_ds_output.motors_active() || now - g_last_ds_output_ms < 20u)) {
        return;
    }

    // Both Switch personas use the same DualSense waveform report path.
    // Disable compatibility rumble for both, or Pro mode can leave that
    // independent rumble path latched after the waveform stream goes silent.
    g_ds_output.select_waveform_haptics();
    const DualSenseBtOutputReport report =
        g_ds_output.build_report(g_ds_output_sequence++);
    if (classic_hid_send_dualsense_output_report(report)) {
        g_last_ds_output_ms = now;
        g_ds_output_dirty = false;
    }
}

void pro2_command(const uint8_t *p, std::size_t n)
{
    if (!(procon2_features() & 0x20)) {
        g_haptics.stop();
    } else if (n >= 9 && p[0] == 0x0a && p[1] == 0x91 && p[3] == 2) {
        g_haptics.preset(p[8]);
    }
}

void service_waveform_haptics()
{
    if (!bt_controller_connected()) return;
    if (!tud_mounted() || tud_suspended()) g_haptics.stop();
    HapticFrame frame;
    if (g_haptics.render(time_us_32(), g_ds_output_sequence, frame)) {
        if (classic_hid_send_raw_output_report(frame.data(), frame.size()))
            ++g_ds_output_sequence;
    }
}

void __not_in_flash_func(service_pro2_commands)()
{
    if (usb_descriptors_controller_persona() !=
        UsbControllerPersona::Switch2Pro) {
        return;
    }

    uint8_t request[64]{};
    while (tud_vendor_available() > 0 && tud_vendor_write_available() >= kProcon2ReplyMaxLen) {
        const uint32_t n = tud_vendor_read(request, sizeof(request));
        if (n == 0) {
            break;
        }

        uint8_t console_addr[6]{};
        if (procon2_extract_console_addr_wire(request, n, console_addr)) {
            switch2_wake_set_target_from_usb_pairing(console_addr);
        }

        uint8_t ctrl_addr_wire[6]{};
        controller_addr_wire(ctrl_addr_wire);
        const Procon2Reply reply =
            procon2_build_reply(request, n, ctrl_addr_wire);
        if (reply.valid) {
            pro2_command(request, n);
            (void)tud_vendor_write(reply.data.data(),
                                   static_cast<uint32_t>(reply.len));
            (void)tud_vendor_flush();
        }
    }
}

void __not_in_flash_func(service_usb_reports)()
{
    static uint32_t last_input_ms = 0;
    if (!tud_mounted() || !tud_hid_ready()) {
        return;
    }

    const uint32_t now = board_millis();
    SwitchReport report{};
    if (pop_pending(report)) {
        send_report(report);
        return;
    }

    if (now - last_input_ms < (pro2_mode() ? 4u : 8u)) {
        return;
    }

    last_input_ms = now;
    if (usb_descriptors_controller_persona() ==
        UsbControllerPersona::Switch2Pro) {
        send_report(pro2_input());
    } else {
        send_report(g_switch_usb.build_input_report());
    }
}

void __not_in_flash_func(service_usb_reconnect)()
{
    if (!g_usb_reconnect_pending) {
        return;
    }

    if (!bt_controller_connected()) {
        g_usb_reconnect_pending = false;
        return;
    }

    const uint32_t now = board_millis();
    if (static_cast<int32_t>(now - g_usb_reconnect_at_ms) < 0) {
        return;
    }

    tud_connect();
    g_usb_reconnect_pending = false;
}

void service_led()
{
    static uint32_t last_ms = 0;
    static bool led = false;
    const uint32_t now = board_millis();

    if (!bootsel_button_normal_led_enabled()) {
        led = false;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, false);
        return;
    }

    const bool mounted = tud_mounted();
    const bool connected = bt_controller_connected();
    if (!mounted || !connected) {
        const uint32_t interval = mounted ? 500u : 250u;
        if (now - last_ms < interval) {
            return;
        }

        last_ms = now;
        led = !led;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);
        return;
    }

    led = true;
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);
}

void __no_inline_not_in_flash_func(app_loop)()
{
    while (true) {
        bootsel_button_task();
        if (bootsel_button_interaction_active()) continue;
        cyw43_arch_poll();
        tud_task();
        service_usb_wake_tracking();
        service_classic_hid_connection();
        service_switch2_wake_policy();
        service_dualsense_output();
        controller_feedback_service(board_millis());
        service_pro2_commands();
        service_waveform_haptics();
        service_usb_reports();
        service_usb_reconnect();
        classic_hid_persist_blacklist_if_dirty();
        service_led();
    }
}

} // namespace

int main()
{
    board_init();
    tusb_rhport_init_t dev_init = {
        .role = TUSB_ROLE_DEVICE,
        .speed = TUSB_SPEED_FULL,
    };
    tusb_init(BOARD_TUD_RHPORT, &dev_init);
    disconnect_usb();
    board_init_after_tusb();

    if (cyw43_arch_init() != 0) {
        return 1;
    }
    configure_switch_identity_from_radio();
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, false);

    g_ds_output.reset();
    usb_descriptors_set_controller_persona(UsbControllerPersona::SwitchPro);
    switch2_wake_init();
    classic_hid_register_data_callback(on_classic_hid_data);

    PlayStationInput neutral{};
    neutral.has_imu = true;
    g_switch_usb.set_state(map_playstation_to_switch(neutral));

    if (!classic_hid_init()) {
        return 1;
    }

    app_loop();
    return 0;
}

extern "C" void tud_mount_cb()
{
    g_wake_usb_state.mounted();
}

extern "C" void tud_umount_cb()
{
    g_wake_usb_state.disconnected(board_millis());
}

extern "C" uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                                           hid_report_type_t report_type,
                                           uint8_t *buffer, uint16_t reqlen)
{
    (void)instance;
    if (buffer == nullptr) {
        return 0;
    }
    if (report_type != HID_REPORT_TYPE_INPUT) {
        return 0;
    }

    SwitchReport report{};
    bool ok = false;
    if (usb_descriptors_controller_persona() ==
        UsbControllerPersona::Switch2Pro) {
        if (report_id == 0 || report_id == 0x09u || report_id == 0x05u) {
            report = pro2_input();
            if (report_id == 5) report[0] = 5;
            ok = true;
        }
    } else if (report_id == kSwitchProFullInputReportId || report_id == 0) {
        report = g_switch_usb.build_input_report();
        ok = true;
    } else if (report_id == kSwitchProUsbResponseReportId) {
        ok = g_switch_usb.build_usb_response(kSwitchUsbCmdHandshake, report);
    } else if (report_id == kSwitchProSubcommandReplyReportId) {
        ok = g_switch_usb.build_subcommand_reply(kSwitchSubcmdRequestDeviceInfo,
                                                 nullptr, 0, report);
    }

    if (!ok) {
        return 0;
    }

    const uint16_t offset = report_id == 0 ? 0 : 1;
    const uint16_t available = static_cast<uint16_t>(report.size() - offset);
    const uint16_t out_len = std::min<uint16_t>(reqlen, available);
    std::memcpy(buffer, report.data() + offset, out_len);
    return out_len;
}

extern "C" void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
                                       hid_report_type_t report_type,
                                       uint8_t const *buffer, uint16_t bufsize)
{
    (void)instance;
    if (report_type != HID_REPORT_TYPE_OUTPUT || buffer == nullptr || bufsize == 0) {
        return;
    }

    SwitchReport report{};
    std::size_t size = 0;
    if (report_id != 0) {
        report[0] = report_id;
        size = std::min<std::size_t>(bufsize, report.size() - 1u);
        std::memcpy(report.data() + 1, buffer, size);
        ++size;
    } else {
        size = std::min<std::size_t>(bufsize, report.size());
        std::memcpy(report.data(), buffer, size);
    }

    if (usb_descriptors_controller_persona() ==
        UsbControllerPersona::Switch2Pro) {
        if (size && report[0] == 2 && (size < 2 || report[1] != 0x91)) {
            const bool enabled = procon2_features() & 0x20;
            g_haptics.set_mode(DualSenseHapticsMode::Switch2Mode2);
            std::array<HapticSample, 3> samples{};
            unsigned sample_count = 0;
            const bool accepted = enabled && g_haptics_decoder.decode_hd_rumble2(
                report.data(), size, samples, sample_count);
            if (accepted) {
                g_haptics.submit_sequence(samples.data(), sample_count);
            }
            return;
        }
        uint8_t console_addr[6]{};
        if (procon2_extract_console_addr_wire(report.data(), size,
                                              console_addr)) {
            switch2_wake_set_target_from_usb_pairing(console_addr);
        }
        uint8_t ctrl_addr_wire[6]{};
        controller_addr_wire(ctrl_addr_wire);
        const Procon2Reply reply =
            procon2_build_reply(report.data(), size, ctrl_addr_wire);
        if (reply.valid) {
            pro2_command(report.data(), size);
            SwitchReport hid_reply{};
            // HID output reports cap at the 64-byte SwitchReport. The few
            // larger ProCon2 replies (SPI flash reads) only arrive over the
            // vendor bulk path, so clamping here is safe.
            const std::size_t copy_len =
                std::min<std::size_t>(reply.len, hid_reply.size());
            std::copy(reply.data.begin(), reply.data.begin() + copy_len,
                      hid_reply.begin());
            push_pending(hid_reply);
        }
        return;
    }

    const SwitchUsbOutputResult result =
        g_switch_usb.handle_output_report(report.data(), size);
    if (result.has_switch2_console_addr) {
        switch2_wake_set_target_from_usb_pairing(
            result.switch2_console_addr_wire);
    }
    apply_switch_feedback(result.feedback);
    if (result.has_reply) {
        push_pending(result.reply);
    }
    if (result.queue_full_report) {
        push_pending(g_switch_usb.build_input_report());
    }
}

// Switch 2 Pro enumeration-time vendor control requests.
//
// A real Switch 2 console, after SET_CONFIGURATION, issues vendor control
// requests *to the device* before it will talk to the bulk endpoint:
//   * 0xC0 / bRequest 0x03 (wValue 0, wIndex 0) -> 64-byte device-info block
//     (serial + VID/PID + colour data)
//   * 0xC0 / bRequest 0x02 (wValue 0, wIndex 0) -> 16-byte block whose tail is
//     the controller's BD_ADDR
//   * 0x40 / bRequest 0x04 (wValue 0x0276, wLength 0) -> zero-length ACK
// This is captured in BLE-captures/procon2-usb-handshake.pcapng (frames 107,
// 111, 128, 137, 155) and matches the working nRF5340 reference
// (sc_switch2_vendor_to_host / sc_switch2_vendor_to_dev in app/src/sc_usb.c).
//
// TinyUSB routes *every* vendor-type control request to this callback (see
// process_control_request() in usbd.c). Without it the requests NAK then STALL,
// and the console aborts enumeration -> the ProCon2 persona is never
// recognised, which is exactly what BLE-captures/pro2-persona-notworking.pcapng
// shows (the host loops on 0xC0/0x03 forever).
extern "C" bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage,
                                           tusb_control_request_t const *request)
{
    if (request == nullptr) {
        return false;
    }
    if (usb_descriptors_controller_persona() !=
        UsbControllerPersona::Switch2Pro) {
        return false;
    }
    if (stage != CONTROL_STAGE_SETUP) {
        // Data / ACK stages need no further action.
        return true;
    }
    if (request->bmRequestType_bit.type != TUSB_REQ_TYPE_VENDOR ||
        request->bmRequestType_bit.recipient != TUSB_REQ_RCPT_DEVICE) {
        return false;
    }

    if (request->bmRequestType_bit.direction == TUSB_DIR_IN) {
        if (request->bRequest == 0x03u && request->wValue == 0u &&
            request->wIndex == 0u) {
            // 64-byte device-info block, identical to the genuine ProCon2.
            static const uint8_t kVendorInfo03[64] = {
                0x01u, 0x00u, 0x48u, 0x45u, 0x4bu, 0x31u, 0x30u, 0x30u,
                0x30u, 0x30u, 0x32u, 0x32u, 0x30u, 0x38u, 0x39u, 0x36u,
                0x00u, 0x00u, 0x7eu, 0x05u, 0x69u, 0x20u, 0x01u, 0x06u,
                0x01u, 0x23u, 0x23u, 0x23u, 0xa0u, 0xa0u, 0xa0u, 0xe6u,
                0xe6u, 0xe6u, 0x32u, 0x32u, 0x32u, 0xffu, 0xffu, 0xffu,
                0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
                0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
                0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
            };
            return tud_control_xfer(
                rhport, request,
                const_cast<uint8_t *>(kVendorInfo03), sizeof(kVendorInfo03));
        }
        if (request->bRequest == 0x02u && request->wValue == 0u &&
            request->wIndex == 0u) {
            // 16-byte block whose tail carries the controller's own BD_ADDR
            // (same byte order as the 0x15/0x01 bulk business card), so the
            // address the console whitelists is the Pico's real BLE address.
            static uint8_t s_vendor_info02[16] = {
                0x02u, 0x01u, 0x04u, 0x00u, 0x00u, 0x00u, 0x0cu, 0x00u,
                0x02u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
            };
            controller_addr_wire(&s_vendor_info02[10]);
            return tud_control_xfer(rhport, request, s_vendor_info02,
                                    sizeof(s_vendor_info02));
        }
        return false;
    }

    // Vendor OUT: the console issues 0x04 (wValue 0x0276) with no data payload.
    if (request->bRequest == 0x04u && request->wValue == 0x0276u &&
        request->wLength == 0u) {
        return tud_control_status(rhport, request);
    }
    return false;
}
