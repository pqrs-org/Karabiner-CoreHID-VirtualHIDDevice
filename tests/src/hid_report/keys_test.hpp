#include <array>
#include <bit>
#include <boost/ut.hpp>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/hid_report.hpp>

void run_keys_test() {
  using namespace boost::ut;
  using namespace boost::ut::literals;

  "keys"_test = [] {
    using namespace pqrs::karabiner::virtual_hid_device_service::corehid;

    {
      hid_report::keys keys;
      std::array<uint16_t, 32> expected{};

      expect(keys.count() == 0);
      expect(keys.empty());
      expect(keys.get_raw_value() == expected);

      keys.insert(10);
      expect(keys.count() == 1);
      expect(!keys.empty());
      expect(keys.exists(10));
      expect(!keys.exists(20));
      expected[0] = 10;
      expect(keys.get_raw_value() == expected);

      keys.insert(10);
      expect(keys.count() == 1);
      expect(!keys.empty());
      expect(keys.get_raw_value() == expected);

      keys.erase(20);
      expect(keys.count() == 1);
      expect(!keys.empty());
      expect(keys.get_raw_value() == expected);

      keys.erase(10);
      expect(keys.count() == 0);
      expect(keys.empty());
      expected[0] = 0;
      expect(keys.get_raw_value() == expected);

      keys.erase(10);
      expect(keys.count() == 0);
      expect(keys.empty());
      expect(keys.get_raw_value() == expected);

      keys.insert(10);
      expect(keys.count() == 1);
      expect(!keys.empty());
      expected[0] = 10;
      expect(keys.get_raw_value() == expected);

      keys.insert(20);
      expect(keys.count() == 2);
      expect(!keys.empty());
      expected[1] = 20;
      expect(keys.get_raw_value() == expected);

      keys.clear();
      expect(keys.count() == 0);
      expect(keys.empty());
      expected[0] = 0;
      expected[1] = 0;
      expect(keys.get_raw_value() == expected);
    }

    {
      // Overflow

      hid_report::keys keys;
      expect(keys.count() == 0);

      for (int i = 0; i < 32; ++i) {
        keys.insert(i + 1);
        expect(keys.count() == (i + 1));
      }

      keys.insert(10);
      expect(keys.count() == 32);

      keys.insert(20);
      expect(keys.count() == 32);
    }
  };

  "keys in a packed keyboard report"_test = [] {
    using namespace pqrs::karabiner::virtual_hid_device_service::corehid;

    alignas(uint16_t) hid_report::keyboard_input report;
    report.keys.insert(0x1234);
    expect(report.keys.get_raw_value()[0] == 0x1234);

    const auto bytes = std::bit_cast<std::array<uint8_t, sizeof(report)>>(report);
    expect(bytes[3] == 0x34);
    expect(bytes[4] == 0x12);

    report.keys.erase(0x1234);
    expect(report.keys.empty());
  };
}
