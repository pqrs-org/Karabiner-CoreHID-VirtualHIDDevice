#pragma once

// (C) Copyright Takayama Fumihiko 2026.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include "hid_report.hpp"
#include "parameters.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace pqrs::karabiner::virtual_hid_device_service::corehid::protocol {
inline constexpr uint32_t version = 1;

// Keep command and report IDs stable within their own enums.
// XPC requests carry commands, and one-way messages carry input reports.
enum class command : uint8_t {
  // The version request and reply share the same encoding across versions.
  check_version = 0,
  keyboard_initialize = 1,
  keyboard_terminate = 2,
  keyboard_reset = 3,
  pointing_initialize = 4,
  pointing_terminate = 5,
  pointing_reset = 6,
};

enum class report_type : uint8_t {
  keyboard = 0,
  pointing = 1,
};

[[nodiscard]] inline std::optional<std::size_t> get_keyboard_report_size(hid_report::report_id id) {
  switch (id) {
    case hid_report::report_id::keyboard:
      return sizeof(hid_report::keyboard_input);
    case hid_report::report_id::consumer:
      return sizeof(hid_report::consumer_input);
    case hid_report::report_id::apple_vendor_top_case:
      return sizeof(hid_report::apple_vendor_top_case_input);
    case hid_report::report_id::apple_vendor_keyboard:
      return sizeof(hid_report::apple_vendor_keyboard_input);
    case hid_report::report_id::generic_desktop:
      return sizeof(hid_report::generic_desktop_input);
    default:
      return std::nullopt;
  }
}

struct device_status final {
  bool keyboard_ready;
  bool pointing_ready;

  bool operator==(const device_status&) const = default;
};

[[nodiscard]] inline std::vector<uint8_t> make_request(command type) {
  return {std::to_underlying(type)};
}

// Protocol versions and initialization parameters use little-endian 32-bit unsigned integers.
inline void append_uint32(std::vector<uint8_t>& data, uint32_t value) {
  for (unsigned shift = 0; shift < 32; shift += 8) {
    data.push_back(static_cast<uint8_t>(value >> shift));
  }
}

[[nodiscard]] inline uint32_t read_uint32(std::span<const uint8_t, 4> data) {
  uint32_t value = 0;
  for (std::size_t i = 0; i < data.size(); ++i) {
    value |= static_cast<uint32_t>(data[i]) << (8 * i);
  }
  return value;
}

[[nodiscard]] inline std::vector<uint8_t> make_version_message(uint32_t value = version) {
  auto data = make_request(command::check_version);
  append_uint32(data,
                value);
  return data;
}

[[nodiscard]] inline std::optional<uint32_t> read_version(std::span<const uint8_t> message) {
  if (message.size() != 1 + sizeof(uint32_t) ||
      message.front() != std::to_underlying(command::check_version)) {
    return std::nullopt;
  }
  return read_uint32(message.subspan<1, sizeof(uint32_t)>());
}

[[nodiscard]] inline std::optional<std::vector<uint8_t>> make_request(const virtual_hid_keyboard_parameters& parameters) {
  const auto vendor_id = type_safe::get(parameters.get_vendor_id());
  const auto product_id = type_safe::get(parameters.get_product_id());
  const auto country_code = type_safe::get(parameters.get_country_code());
  if (!std::in_range<uint32_t>(vendor_id) ||
      !std::in_range<uint32_t>(product_id) ||
      !std::in_range<uint32_t>(country_code)) {
    return std::nullopt;
  }

  auto data = make_request(command::keyboard_initialize);
  append_uint32(data,
                static_cast<uint32_t>(vendor_id));
  append_uint32(data,
                static_cast<uint32_t>(product_id));
  append_uint32(data,
                static_cast<uint32_t>(country_code));
  return data;
}

[[nodiscard]] inline std::optional<std::vector<uint8_t>> make_request(const virtual_hid_pointing_parameters& parameters) {
  const auto vendor_id = type_safe::get(parameters.vendor_id);
  const auto product_id = type_safe::get(parameters.product_id);
  if (!std::in_range<uint32_t>(vendor_id) ||
      !std::in_range<uint32_t>(product_id)) {
    return std::nullopt;
  }

  auto data = make_request(command::pointing_initialize);
  append_uint32(data,
                static_cast<uint32_t>(vendor_id));
  append_uint32(data,
                static_cast<uint32_t>(product_id));
  return data;
}

[[nodiscard]] inline std::optional<virtual_hid_keyboard_parameters> read_keyboard_parameters(std::span<const uint8_t> data) {
  if (data.size() != 12) {
    return std::nullopt;
  }

  return virtual_hid_keyboard_parameters(
      pqrs::hid::vendor_id::value_t{read_uint32(data.subspan<0, 4>())},
      pqrs::hid::product_id::value_t{read_uint32(data.subspan<4, 4>())},
      pqrs::hid::country_code::value_t{read_uint32(data.subspan<8, 4>())});
}

[[nodiscard]] inline std::optional<virtual_hid_pointing_parameters> read_pointing_parameters(std::span<const uint8_t> data) {
  if (data.size() != 8) {
    return std::nullopt;
  }

  return virtual_hid_pointing_parameters(
      pqrs::hid::vendor_id::value_t{read_uint32(data.subspan<0, 4>())},
      pqrs::hid::product_id::value_t{read_uint32(data.subspan<4, 4>())});
}

[[nodiscard]] inline std::vector<uint8_t> encode_status(const device_status& status) {
  return {static_cast<uint8_t>(status.keyboard_ready),
          static_cast<uint8_t>(status.pointing_ready)};
}

[[nodiscard]] inline std::optional<device_status> read_status(std::span<const uint8_t> data) {
  if (data.size() != 2 || data[0] > 1 || data[1] > 1) {
    return std::nullopt;
  }
  return device_status{data[0] == 1,
                       data[1] == 1};
}

[[nodiscard]] inline std::vector<uint8_t> encode_acknowledgment(bool accepted) {
  return {static_cast<uint8_t>(accepted)};
}

[[nodiscard]] inline bool is_accepted(std::span<const uint8_t> data) {
  return data.size() == 1 && data.front() == 1;
}
} // namespace pqrs::karabiner::virtual_hid_device_service::corehid::protocol
