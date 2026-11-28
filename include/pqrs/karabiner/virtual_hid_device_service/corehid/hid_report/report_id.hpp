#pragma once

// (C) Copyright Takayama Fumihiko 2026.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include <cstdint>

namespace pqrs::karabiner::virtual_hid_device_service::corehid::hid_report {
enum class report_id : uint8_t {
  keyboard = 1,
  consumer = 2,
  apple_vendor_top_case = 3,
  apple_vendor_keyboard = 4,
  led_output = 5,
  led_input = 6,
  generic_desktop = 7,
};
} // namespace pqrs::karabiner::virtual_hid_device_service::corehid::hid_report
