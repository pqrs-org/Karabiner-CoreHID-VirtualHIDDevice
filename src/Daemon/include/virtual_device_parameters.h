#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct virtual_device_parameters {
  const uint8_t* descriptor;
  size_t descriptor_size;
  uint32_t vendor_id;
  uint32_t product_id;
  uint32_t country_code;
  const char* product;
  const char* serial_number;
  bool is_keyboard;
};
