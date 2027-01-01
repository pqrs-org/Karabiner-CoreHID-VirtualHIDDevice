#pragma once

// (C) Copyright Takayama Fumihiko 2026.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include "keys.hpp"
#include "modifiers.hpp"
#include "report_id.hpp"
#include <cstdint>
#include <cstring>

namespace pqrs::karabiner::virtual_hid_device_service::corehid::hid_report {

class __attribute__((packed)) keyboard_input final {
public:
  keyboard_input() = default;
  bool operator==(const keyboard_input& other) const { return (memcmp(this,
                                                                      &other,
                                                                      sizeof(*this)) == 0); }
  bool operator!=(const keyboard_input& other) const { return !(*this == other); }

private:
  report_id report_id_ __attribute__((unused)){report_id::keyboard};

public:
  modifiers modifiers;

private:
  uint8_t reserved __attribute__((unused)){0};

public:
  keys keys;
};
} // namespace pqrs::karabiner::virtual_hid_device_service::corehid::hid_report
