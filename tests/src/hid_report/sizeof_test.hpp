#include <boost/ut.hpp>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/hid_report.hpp>

void run_sizeof_test() {
  using namespace boost::ut;
  using namespace boost::ut::literals;

  "sizeof"_test = [] {
    using namespace pqrs::karabiner::virtual_hid_device_service::corehid;

    expect(sizeof(hid_report::apple_vendor_keyboard_input) == 65_ul);
    expect(sizeof(hid_report::apple_vendor_top_case_input) == 65_ul);
    expect(sizeof(hid_report::consumer_input) == 65_ul);
    expect(sizeof(hid_report::generic_desktop_input) == 65_ul);
    expect(sizeof(hid_report::keyboard_input) == 67_ul);
    expect(sizeof(hid_report::pointing_input) == 8_ul);
  };
}
