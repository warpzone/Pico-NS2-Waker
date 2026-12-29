#include "switch_bridge/usb_descriptors.h"

#include "bsp/board_api.h"
#include "tusb.h"

#include <cstddef>
#include <cstring>

namespace switchbridge {
namespace {

enum {
    kItfHid = 0,
    kItfSwitch2Vendor = 1,
    kItfTotalHidOnly = 1,
    kItfTotalSwitch2Registration = 2,
};

enum {
    kStrLangId = 0,
    kStrManufacturer,
    kStrProduct,
};

constexpr uint8_t kEndpointHid = 0x01;
constexpr uint8_t kEndpointSwitch2Vendor = 0x02;

constexpr uint16_t kConfigLenHidOnly =
    TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN;
constexpr uint16_t kConfigLenSwitch2Registration =
    TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN + TUD_VENDOR_DESC_LEN;

UsbControllerPersona g_controller_persona = UsbControllerPersona::SwitchPro;

uint8_t const kSwitchProHidReportDescriptor[] = {
    0x05,0x01,0x15,0x00,0x09,0x04,0xa1,0x01,0x85,0x30,0x05,0x01,0x05,0x09,0x19,0x01,
    0x29,0x0a,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x0a,0x55,0x00,0x65,0x00,0x81,0x02,
    0x05,0x09,0x19,0x0b,0x29,0x0e,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x04,0x81,0x02,
    0x75,0x01,0x95,0x02,0x81,0x03,0x0b,0x01,0x00,0x01,0x00,0xa1,0x00,0x0b,0x30,0x00,
    0x01,0x00,0x0b,0x31,0x00,0x01,0x00,0x0b,0x32,0x00,0x01,0x00,0x0b,0x35,0x00,0x01,
    0x00,0x15,0x00,0x27,0xff,0xff,0x00,0x00,0x75,0x10,0x95,0x04,0x81,0x02,0xc0,0x0b,
    0x39,0x00,0x01,0x00,0x15,0x00,0x25,0x07,0x35,0x00,0x46,0x3b,0x01,0x65,0x14,0x75,
    0x04,0x95,0x01,0x81,0x02,0x05,0x09,0x19,0x0f,0x29,0x12,0x15,0x00,0x25,0x01,0x75,
    0x01,0x95,0x04,0x81,0x02,0x75,0x08,0x95,0x34,0x81,0x03,0x06,0x00,0xff,0x85,0x21,
    0x09,0x01,0x75,0x08,0x95,0x3f,0x81,0x03,0x85,0x81,0x09,0x02,0x75,0x08,0x95,0x3f,
    0x81,0x03,0x85,0x01,0x09,0x03,0x75,0x08,0x95,0x3f,0x91,0x83,0x85,0x10,0x09,0x04,
    0x75,0x08,0x95,0x3f,0x91,0x83,0x85,0x80,0x09,0x05,0x75,0x08,0x95,0x3f,0x91,0x83,
    0x85,0x82,0x09,0x06,0x75,0x08,0x95,0x3f,0x91,0x83,
    0xc0,
};

uint8_t const kSwitch2ProHidReportDescriptor[] = {
    // Switch 2 Pro Controller HID descriptor captured from a real ProCon2 USB
    // enumeration and mirrored by the local nRF5340 reference.  The Switch 2
    // registration path needs report 0x09 streaming plus report 0x02 output.
    0x05,0x01,0x09,0x05,0xa1,0x01,0x85,0x05,0x05,0xff,0x09,0x01,
    0x15,0x00,0x26,0xff,0x00,0x95,0x3f,0x75,0x08,0x81,0x02,
    0x85,0x09,0x09,0x01,0x95,0x02,0x81,0x02,0x05,0x09,0x19,0x01,
    0x29,0x15,0x25,0x01,0x95,0x15,0x75,0x01,0x81,0x02,0x95,0x01,
    0x75,0x03,0x81,0x03,0x05,0x01,0x09,0x01,0xa1,0x00,0x09,0x30,
    0x09,0x31,0x09,0x33,0x09,0x35,0x26,0xff,0x0f,0x95,0x04,0x75,
    0x0c,0x81,0x02,0xc0,0x05,0xff,0x09,0x02,0x26,0xff,0x00,0x95,
    0x34,0x75,0x08,0x81,0x02,0x85,0x02,0x09,0x01,0x95,0x3f,0x91,
    0x02,0xc0,
};

tusb_desc_device_t const kSwitchProDeviceDescriptor = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0x00,
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x057e,
    .idProduct = 0x2009,
    .bcdDevice = 0x0100,
    .iManufacturer = kStrManufacturer,
    .iProduct = kStrProduct,
    .iSerialNumber = 0x00,
    .bNumConfigurations = 0x01,
};

tusb_desc_device_t const kSwitch2ProDeviceDescriptor = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0xef,
    .bDeviceSubClass = 0x02,
    .bDeviceProtocol = 0x01,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x057e,
    .idProduct = 0x2069,
    .bcdDevice = 0x0001,
    .iManufacturer = kStrManufacturer,
    .iProduct = kStrProduct,
    .iSerialNumber = 0x03,
    .bNumConfigurations = 0x01,
};

uint8_t const kHidOnlyConfigurationDescriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, kItfTotalHidOnly, 0, kConfigLenHidOnly,
                          TUSB_DESC_CONFIG_ATT_SELF_POWERED, 500),
    TUD_HID_INOUT_DESCRIPTOR(kItfHid, 0, HID_ITF_PROTOCOL_NONE,
                             sizeof(kSwitchProHidReportDescriptor),
                             kEndpointHid, 0x80 | kEndpointHid, 64, 8),
};

uint8_t const kSwitch2RegistrationConfigurationDescriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, kItfTotalSwitch2Registration, 0,
                          kConfigLenSwitch2Registration,
                          TUSB_DESC_CONFIG_ATT_SELF_POWERED, 500),
    TUD_HID_INOUT_DESCRIPTOR(kItfHid, 0, HID_ITF_PROTOCOL_NONE,
                             sizeof(kSwitch2ProHidReportDescriptor),
                             kEndpointHid, 0x80 | kEndpointHid, 64, 4),
    TUD_VENDOR_DESCRIPTOR(kItfSwitch2Vendor, 0, kEndpointSwitch2Vendor,
                          0x80 | kEndpointSwitch2Vendor, 64),
};

static_assert(sizeof(kHidOnlyConfigurationDescriptor) == kConfigLenHidOnly);
static_assert(sizeof(kSwitch2RegistrationConfigurationDescriptor) ==
              kConfigLenSwitch2Registration);

char const *const kSwitchProStringDescriptor[] = {
    "",
    "Nintendo Co., Ltd.",
    "Pro Controller",
};

char const *const kSwitch2ProStringDescriptor[] = {
    "",
    "Nintendo",
    "Switch 2 Pro Controller",
    "HEK10000220896",
};

uint16_t g_string_descriptor[32 + 1];

} // namespace

void usb_descriptors_set_controller_persona(UsbControllerPersona persona)
{
    g_controller_persona = persona;
}

UsbControllerPersona usb_descriptors_controller_persona()
{
    return g_controller_persona;
}

} // namespace switchbridge

extern "C" uint8_t const *tud_descriptor_device_cb()
{
    if (switchbridge::usb_descriptors_controller_persona() ==
        switchbridge::UsbControllerPersona::Switch2Pro) {
        return reinterpret_cast<uint8_t const *>(
            &switchbridge::kSwitch2ProDeviceDescriptor);
    }
    return reinterpret_cast<uint8_t const *>(
        &switchbridge::kSwitchProDeviceDescriptor);
}

extern "C" uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    if (switchbridge::usb_descriptors_controller_persona() ==
        switchbridge::UsbControllerPersona::Switch2Pro) {
        return switchbridge::kSwitch2RegistrationConfigurationDescriptor;
    }
    return switchbridge::kHidOnlyConfigurationDescriptor;
}

extern "C" uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    if (switchbridge::usb_descriptors_controller_persona() ==
        switchbridge::UsbControllerPersona::Switch2Pro) {
        return switchbridge::kSwitch2ProHidReportDescriptor;
    }
    return switchbridge::kSwitchProHidReportDescriptor;
}

extern "C" uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;
    std::size_t chr_count = 0;

    if (index == switchbridge::kStrLangId) {
        switchbridge::g_string_descriptor[1] = 0x0409;
        chr_count = 1;
    } else {
        const bool switch2 =
            switchbridge::usb_descriptors_controller_persona() ==
            switchbridge::UsbControllerPersona::Switch2Pro;
        char const *const *strings = switch2
            ? switchbridge::kSwitch2ProStringDescriptor
            : switchbridge::kSwitchProStringDescriptor;
        const std::size_t string_count = switch2
            ? sizeof(switchbridge::kSwitch2ProStringDescriptor) /
                  sizeof(switchbridge::kSwitch2ProStringDescriptor[0])
            : sizeof(switchbridge::kSwitchProStringDescriptor) /
                  sizeof(switchbridge::kSwitchProStringDescriptor[0]);
        if (index >= string_count) {
            return nullptr;
        }
        const char *str = strings[index];
        chr_count = std::strlen(str);
        const std::size_t max_count =
            sizeof(switchbridge::g_string_descriptor) /
                sizeof(switchbridge::g_string_descriptor[0]) -
            1;
        if (chr_count > max_count) {
            chr_count = max_count;
        }
        for (std::size_t i = 0; i < chr_count; ++i) {
            switchbridge::g_string_descriptor[1 + i] =
                static_cast<uint8_t>(str[i]);
        }
    }

    switchbridge::g_string_descriptor[0] =
        static_cast<uint16_t>((TUSB_DESC_STRING << 8u) |
                              (2u * chr_count + 2u));
    return switchbridge::g_string_descriptor;
}
