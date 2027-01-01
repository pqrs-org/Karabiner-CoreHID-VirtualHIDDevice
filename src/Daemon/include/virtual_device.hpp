#pragma once

#include "report_descriptor.hpp"
#include "virtual_device_parameters.h"
#include <cstddef>
#include <memory>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/parameters.hpp>
#include <span>

struct virtual_device_handle;

extern "C" {
virtual_device_handle* karabiner_corehid_create(const virtual_device_parameters* parameters);
// Blocks until the Swift worker and its owned device have been released.
// Call from a C++ thread, never from a Swift task or native delegate callback.
void karabiner_corehid_release(virtual_device_handle* device);
int32_t karabiner_corehid_status(virtual_device_handle* device);
bool karabiner_corehid_post_report(virtual_device_handle* device,
                                   const uint8_t* report,
                                   size_t size);
}

class virtual_device final {
public:
  enum class status : int32_t {
    starting = 0,
    ready = 1,
    failed = 2,
  };

  virtual_device() = default;

  void initialize_keyboard(const pqrs::karabiner::virtual_hid_device_service::corehid::virtual_hid_keyboard_parameters& parameters) {
    const virtual_device_parameters device_parameters{
        .descriptor = report_descriptor::keyboard,
        .descriptor_size = sizeof(report_descriptor::keyboard),
        .vendor_id = static_cast<uint32_t>(type_safe::get(parameters.get_vendor_id())),
        .product_id = static_cast<uint32_t>(type_safe::get(parameters.get_product_id())),
        .country_code = static_cast<uint32_t>(type_safe::get(parameters.get_country_code())),
        .product = "Karabiner CoreHID VirtualHIDKeyboard",
        .serial_number = "pqrs.org:Karabiner-CoreHID-VirtualHIDKeyboard",
        .is_keyboard = true,
    };
    // Finish old native work before starting the replacement device.
    terminate();
    handle_.reset(karabiner_corehid_create(&device_parameters));
  }

  void initialize_pointing(const pqrs::karabiner::virtual_hid_device_service::corehid::virtual_hid_pointing_parameters& parameters) {
    const virtual_device_parameters device_parameters{
        .descriptor = report_descriptor::pointing,
        .descriptor_size = sizeof(report_descriptor::pointing),
        .vendor_id = static_cast<uint32_t>(type_safe::get(parameters.vendor_id)),
        .product_id = static_cast<uint32_t>(type_safe::get(parameters.product_id)),
        .country_code = 0,
        .product = "Karabiner CoreHID VirtualHIDPointing",
        .serial_number = "pqrs.org:Karabiner-CoreHID-VirtualHIDPointing",
        .is_keyboard = false,
    };
    // Finish old native work before starting the replacement device.
    terminate();
    handle_.reset(karabiner_corehid_create(&device_parameters));
  }

  void terminate() {
    handle_.reset();
  }

  bool ready() const {
    return handle_ && static_cast<status>(karabiner_corehid_status(handle_.get())) == status::ready;
  }

  bool failed() const {
    return handle_ && static_cast<status>(karabiner_corehid_status(handle_.get())) == status::failed;
  }

  // Returns false only when the report queue overflowed.
  [[nodiscard]] bool post_report(std::span<const uint8_t> report) const {
    return !handle_ || failed() || karabiner_corehid_post_report(handle_.get(),
                                                                 report.data(),
                                                                 report.size());
  }

  template <typename Report>
  [[nodiscard]] bool post_empty_report() const {
    Report report;
    return post_report({reinterpret_cast<const uint8_t*>(&report),
                        sizeof(report)});
  }

private:
  std::unique_ptr<virtual_device_handle, decltype(&karabiner_corehid_release)> handle_{nullptr,
                                                                                       karabiner_corehid_release};
};
