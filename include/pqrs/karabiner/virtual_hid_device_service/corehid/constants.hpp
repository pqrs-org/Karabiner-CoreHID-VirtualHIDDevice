#pragma once

// (C) Copyright Takayama Fumihiko 2026.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include <cstddef>

namespace pqrs::karabiner::virtual_hid_device_service::corehid::constants {
inline constexpr const char* get_mach_service_name() {
  return "org.pqrs.Karabiner-CoreHID-VirtualHIDDevice-Daemon";
}

constexpr std::size_t xpc_max_message_size = 1024;
} // namespace pqrs::karabiner::virtual_hid_device_service::corehid::constants
