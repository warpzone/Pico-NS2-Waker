#pragma once

#include <cstdint>

namespace switchbridge {

enum class UsbControllerPersona : uint8_t {
    SwitchPro = 0,
    Switch2Pro = 1,
};

void usb_descriptors_set_controller_persona(UsbControllerPersona persona);
UsbControllerPersona usb_descriptors_controller_persona();

} // namespace switchbridge
