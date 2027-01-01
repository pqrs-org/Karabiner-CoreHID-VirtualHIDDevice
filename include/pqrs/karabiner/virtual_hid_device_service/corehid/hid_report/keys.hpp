#pragma once

// (C) Copyright Takayama Fumihiko 2026.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace pqrs::karabiner::virtual_hid_device_service::corehid::hid_report {

class keys final {
public:
  keys() = default;

  std::array<uint16_t, 32> get_raw_value() const {
    return std::bit_cast<std::array<uint16_t, 32>>(keys_);
  }

  bool empty() const {
    for (const auto& k : keys_) {
      if (k.value != 0) {
        return false;
      }
    }
    return true;
  }

  void clear() {
    memset(keys_,
           0,
           sizeof(keys_));
  }

  void insert(uint16_t key) {
    if (!exists(key)) {
      for (auto&& k : keys_) {
        if (k.value == 0) {
          k.value = key;
          return;
        }
      }
    }
  }

  void erase(uint16_t key) {
    for (auto&& k : keys_) {
      if (k.value == key) {
        k.value = 0;
      }
    }
  }

  bool exists(uint16_t key) const {
    for (const auto& k : keys_) {
      if (k.value == key) {
        return true;
      }
    }

    return false;
  }

  std::size_t count() const {
    std::size_t result = 0;
    for (const auto& k : keys_) {
      if (k.value != 0) {
        ++result;
      }
    }
    return result;
  }

  bool operator==(const keys& other) const { return (memcmp(this,
                                                            &other,
                                                            sizeof(*this)) == 0); }
  bool operator!=(const keys& other) const { return !(*this == other); }

private:
  // A keyboard report places the first key at byte offset 3. Read and write
  // the packed member directly so no unaligned uint16_t references are formed.
  struct __attribute__((packed)) key_slot {
    uint16_t value;
  };

  key_slot keys_[32]{};
};
} // namespace pqrs::karabiner::virtual_hid_device_service::corehid::hid_report
