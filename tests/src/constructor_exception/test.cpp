#include "virtual_hid_device_service_clients_manager.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <limits>
#include <memory>
#include <new>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/client.hpp>
#include <pqrs/osx/autorelease_pool.hpp>
#include <span>
#include <stdexcept>
#include <type_traits>

namespace pqrs::karabiner::virtual_hid_device_service::corehid {
struct client_test_access final {
  static void detach(client& value) {
    value.detach_from_dispatcher();
  }

  static bool has_active_transport(const client& value) {
    return value.client_ && value.client_connection_.connected();
  }

  static bool transport_released(const client& value) {
    return !value.client_connection_.connected() && !value.client_;
  }
};
} // namespace pqrs::karabiner::virtual_hid_device_service::corehid

struct virtual_device_handle {
  bool is_keyboard;
};

namespace {
int live_devices = 0;
std::array<uint32_t, 2> pointing_ids{};
std::vector<uint8_t> posted_keyboard_reports;
bool report_queue_full = false;
} // namespace

// Exercise the C++ service lifecycle without creating a system HID device.
virtual_device_handle* karabiner_corehid_create(const virtual_device_parameters* parameters) {
  auto device = std::make_unique<virtual_device_handle>(parameters->is_keyboard);
  if (!parameters->is_keyboard) {
    pointing_ids = {parameters->vendor_id, parameters->product_id};
  }
  ++live_devices;
  return device.release();
}

void karabiner_corehid_release(virtual_device_handle* device) {
  --live_devices;
  delete device;
}

int32_t karabiner_corehid_status(virtual_device_handle*) {
  return std::to_underlying(virtual_device::status::ready);
}

bool karabiner_corehid_post_report(virtual_device_handle* device,
                                   const uint8_t* report,
                                   size_t size) {
  if (std::exchange(report_queue_full, false)) {
    return false;
  }
  if (device->is_keyboard && size > 0) {
    posted_keyboard_reports.push_back(report[0]);
  }
  return true;
}

namespace {
// Fail one allocation on the constructing thread only. Cleanup and background
// dispatcher/run-loop work must remain able to allocate after the injected failure.
thread_local long allocations_before_failure = -1;
} // namespace

void* operator new(std::size_t size) {
  if (allocations_before_failure >= 0 && allocations_before_failure-- == 0) {
    throw std::bad_alloc();
  }
  if (auto p = std::malloc(size ? size : 1)) {
    return p;
  }
  throw std::bad_alloc();
}

void* operator new[](std::size_t size) {
  return ::operator new(size);
}

void operator delete(void* p) noexcept {
  std::free(p);
}

void operator delete[](void* p) noexcept {
  ::operator delete(p);
}

namespace {
bool check_protocol() {
  using namespace pqrs::karabiner::virtual_hid_device_service::corehid;

  const auto version_message = protocol::make_version_message();
  bool ok = version_message == std::vector<uint8_t>{0, 1, 0, 0, 0};
  ok &= protocol::read_version(version_message) == protocol::version;
  const auto extended_version_message = protocol::make_version_message(0x12345678);
  ok &= extended_version_message == std::vector<uint8_t>{0, 0x78, 0x56, 0x34, 0x12};
  ok &= protocol::read_version(extended_version_message) == 0x12345678;
  constexpr auto max_version = std::numeric_limits<uint32_t>::max();
  ok &= protocol::read_version(protocol::make_version_message(max_version)) == max_version;
  ok &= !protocol::read_version(std::array<uint8_t, 2>{0, 1});
  ok &= !protocol::read_version(std::array<uint8_t, 5>{1, 1, 0, 0, 0});
  ok &= !protocol::read_version(std::array<uint8_t, 6>{0, 1, 0, 0, 0, 0});

  using hid_report::report_id;
  using protocol::report_type;
  ok &= std::to_underlying(report_type::keyboard) == 0;
  ok &= std::to_underlying(report_type::pointing) == 1;
  ok &= protocol::get_keyboard_report_size(report_id::keyboard) == sizeof(hid_report::keyboard_input);
  ok &= protocol::get_keyboard_report_size(report_id::consumer) == sizeof(hid_report::consumer_input);
  ok &= protocol::get_keyboard_report_size(report_id::apple_vendor_top_case) == sizeof(hid_report::apple_vendor_top_case_input);
  ok &= protocol::get_keyboard_report_size(report_id::apple_vendor_keyboard) == sizeof(hid_report::apple_vendor_keyboard_input);
  ok &= protocol::get_keyboard_report_size(report_id::generic_desktop) == sizeof(hid_report::generic_desktop_input);
  ok &= !protocol::get_keyboard_report_size(report_id::led_input);
  ok &= !protocol::get_keyboard_report_size(static_cast<report_id>(0));

  auto keyboard = virtual_hid_keyboard_parameters{
      pqrs::hid::vendor_id::value_t{0x05ac},
      pqrs::hid::product_id::value_t{0x024f},
      pqrs::hid::country_code::us,
  };
  const auto keyboard_request = protocol::make_request(keyboard);
  const auto keyboard_wire_data = std::vector<uint8_t>{
      1,
      0xac,
      0x05,
      0,
      0,
      0x4f,
      0x02,
      0,
      0,
      33,
      0,
      0,
      0,
  };
  ok &= keyboard_request == keyboard_wire_data;
  const auto keyboard_payload = std::span(keyboard_wire_data).subspan(1);
  ok &= protocol::read_keyboard_parameters(keyboard_payload) == keyboard;
  ok &= !protocol::read_keyboard_parameters(keyboard_payload.first(11));
  ok &= !protocol::read_keyboard_parameters(keyboard_wire_data);
  keyboard.set_vendor_id(pqrs::hid::vendor_id::value_t{uint64_t{1} << 32});
  ok &= !protocol::make_request(keyboard);

  const auto pointing = virtual_hid_pointing_parameters{
      pqrs::hid::vendor_id::value_t{0x12345678},
      pqrs::hid::product_id::value_t{0x90abcdef},
  };
  const auto pointing_wire_data = std::vector<uint8_t>{4, 0x78, 0x56, 0x34, 0x12, 0xef, 0xcd, 0xab, 0x90};
  ok &= protocol::make_request(pointing) == pointing_wire_data;
  ok &= protocol::read_pointing_parameters(std::span(pointing_wire_data).subspan(1)) == pointing;
  ok &= !protocol::read_pointing_parameters(pointing_wire_data);

  const protocol::device_status status{true, false};
  ok &= protocol::read_status(protocol::encode_status(status)) == status;
  ok &= !protocol::read_status(std::array<uint8_t, 2>{1, 2});
  ok &= !protocol::read_status(std::array<uint8_t, 1>{1});
  ok &= protocol::is_accepted(protocol::encode_acknowledgment(true));
  ok &= !protocol::is_accepted(protocol::encode_acknowledgment(false));
  ok &= !protocol::is_accepted(version_message);
  if (!ok) {
    std::fprintf(stderr, "XPC protocol checks failed\n");
  }
  return ok;
}

template <typename Factory>
bool check_constructor(const char* name,
                       Factory factory) {
  int failures = 0;
  for (long index = 0; index < 512; ++index) {
    allocations_before_failure = index;
    try {
      auto object = factory();
      // Do not inject failures into the normal destructor after construction.
      allocations_before_failure = -1;
      if (failures == 0) {
        return false;
      }
      std::printf("%s: recovered from %d allocation failures\n", name, failures);
      return true;
    } catch (const std::bad_alloc&) {
      allocations_before_failure = -1;
      ++failures;
    }
  }
  allocations_before_failure = -1;
  std::fprintf(stderr, "%s: never completed construction\n", name);
  return false;
}
} // namespace

int main() {
  pqrs::dispatcher::extra::initialize_shared_dispatcher(
      pqrs::osx::autorelease_pool::execute_with_autorelease_pool);
  auto dispatcher = pqrs::dispatcher::extra::get_shared_dispatcher();
  // Initialize the logger before injecting allocation failures.
  static_cast<void>(logger::get_logger());

  bool passed = check_protocol();
  passed &= check_constructor("public client", [] {
    return std::make_unique<pqrs::karabiner::virtual_hid_device_service::corehid::client>();
  });
  passed &= check_constructor("clients_manager", [&] {
    return std::make_unique<virtual_hid_device_service_clients_manager>(dispatcher);
  });

  // Construct and destroy entries within one dispatcher task.
  std::promise<bool> result;
  auto future = result.get_future();
  struct test_dispatcher_client final : pqrs::dispatcher::dispatcher_client {
    explicit test_dispatcher_client(std::weak_ptr<pqrs::dispatcher::dispatcher> dispatcher)
        : dispatcher_client(std::move(dispatcher)) {}
    using dispatcher_client::detach_from_dispatcher;
  } task(dispatcher);
  task.enqueue_to_dispatcher([&] {
    auto ok = check_constructor("client_entry", [&] {
      auto manager = std::make_unique<virtual_hid_device_service_clients_manager>(dispatcher);
      manager->create_client(pqrs::osx::xpc::peer_id{1}, pqrs::osx::xpc::session_id{11});
      return manager;
    });

    using namespace pqrs::karabiner::virtual_hid_device_service::corehid;
    static_assert(!std::is_default_constructible_v<virtual_hid_keyboard_parameters>);
    static_assert(!std::is_default_constructible_v<virtual_hid_pointing_parameters>);
    const auto keyboard_peer = pqrs::osx::xpc::peer_id{1};
    const auto pointing_peer = pqrs::osx::xpc::peer_id{2};
    const auto keyboard_session = pqrs::osx::xpc::session_id{11};
    const auto pointing_session = pqrs::osx::xpc::session_id{12};
    const auto replacement_keyboard_session = pqrs::osx::xpc::session_id{13};
    using status_update = std::pair<pqrs::osx::xpc::peer_id, protocol::device_status>;
    std::vector<status_update> status_updates;
    virtual_hid_device_service_clients_manager manager(dispatcher);
    auto status_connection = manager.connect({
        // .report_queue_overflowed is omitted here because the overflow checks subscribe below.
        .status_changed = [&](auto peer_id, const auto& response) {
          status_updates.emplace_back(peer_id, response);
        },
    });
    ok &= !manager.has_client(keyboard_peer);
    manager.create_client(keyboard_peer, keyboard_session);
    manager.create_client(pointing_peer, pointing_session);
    ok &= manager.has_client(keyboard_peer) && manager.has_client(pointing_peer);
    ok &= status_updates.empty();
    const pqrs::hid::vendor_id::value_t vendor_id{0x16c0};
    const virtual_hid_keyboard_parameters keyboard_parameters{
        vendor_id,
        pqrs::hid::product_id::value_t{0x27db},
        pqrs::hid::country_code::not_supported,
    };
    manager.initialize_keyboard(keyboard_peer, keyboard_parameters);
    const virtual_hid_pointing_parameters pointing_parameters{vendor_id, pqrs::hid::product_id::value_t{0x27da}};
    manager.initialize_pointing(pointing_peer, pointing_parameters);
    ok &= pointing_ids == std::array<uint32_t, 2>{0x16c0, 0x27da};
    manager.publish_status(keyboard_peer);
    manager.publish_status(pointing_peer);
    ok &= status_updates == std::vector<status_update>{
                                {keyboard_peer, {true, false}},
                                {pointing_peer, {false, true}},
                            };
    status_updates.clear();
    manager.initialize_keyboard(keyboard_peer, keyboard_parameters);
    manager.initialize_pointing(pointing_peer, pointing_parameters);
    ok &= status_updates.empty();

    // Even an immediately ready replacement must be reported after the not-ready state.
    auto custom_keyboard_parameters = keyboard_parameters;
    custom_keyboard_parameters.set_product_id(pqrs::hid::product_id::value_t{0x27de});
    manager.initialize_keyboard(keyboard_peer, custom_keyboard_parameters);
    manager.publish_status(keyboard_peer);
    const virtual_hid_pointing_parameters custom_pointing_parameters{
        pqrs::hid::vendor_id::value_t{0x1234},
        pqrs::hid::product_id::value_t{0xabcd},
    };
    manager.initialize_pointing(pointing_peer, custom_pointing_parameters);
    ok &= pointing_ids == std::array<uint32_t, 2>{0x1234, 0xabcd};
    manager.publish_status(pointing_peer);
    ok &= status_updates == std::vector<status_update>{
                                {keyboard_peer, {false, false}},
                                {keyboard_peer, {true, false}},
                                {pointing_peer, {false, false}},
                                {pointing_peer, {false, true}},
                            };
    ok &= live_devices == 2;
    std::vector<uint8_t> report(sizeof(hid_report::keyboard_input), 1);
    manager.post_keyboard_report(keyboard_peer, report, 1, report.size());
    manager.post_keyboard_report(pointing_peer, report, 0, report.size());
    manager.post_keyboard_report(keyboard_peer, report, 0, report.size());
    manager.virtual_hid_keyboard_reset(keyboard_peer);
    ok &= posted_keyboard_reports == std::vector<uint8_t>{1, 1, 2, 4, 3, 7};
    manager.erase_client(keyboard_peer);
    ok &= !manager.has_client(keyboard_peer);
    ok &= live_devices == 1;
    manager.terminate_pointing(pointing_peer);
    ok &= live_devices == 0;

    using disconnected_session = std::pair<pqrs::osx::xpc::peer_id, pqrs::osx::xpc::session_id>;
    std::vector<disconnected_session> disconnected_sessions;
    auto overflow_connection = manager.connect({
        // .status_changed is omitted here because status_connection already records it.
        .report_queue_overflowed = [&](auto peer_id, auto session) {
          disconnected_sessions.emplace_back(peer_id, session);
          ok &= !manager.has_client(peer_id);
          ok &= live_devices == 1;
        },
    });
    manager.create_client(keyboard_peer, keyboard_session);
    manager.initialize_keyboard(keyboard_peer, keyboard_parameters);
    manager.initialize_pointing(keyboard_peer, pointing_parameters);
    manager.initialize_pointing(pointing_peer, pointing_parameters);
    report_queue_full = true;
    manager.post_keyboard_report(keyboard_peer, report, 0, report.size());
    ok &= disconnected_sessions == std::vector<disconnected_session>{{keyboard_peer, keyboard_session}};
    ok &= manager.has_client(pointing_peer);

    // A version check queued before the disconnect cannot recreate the client.
    manager.create_client(keyboard_peer, keyboard_session);
    manager.initialize_keyboard(keyboard_peer, keyboard_parameters);
    ok &= !manager.has_client(keyboard_peer);
    ok &= live_devices == 1;

    manager.erase_client(keyboard_peer);
    manager.create_client(keyboard_peer, replacement_keyboard_session);
    manager.initialize_keyboard(keyboard_peer, keyboard_parameters);
    manager.initialize_pointing(keyboard_peer, pointing_parameters);
    const auto reports_before_reset = posted_keyboard_reports.size();
    report_queue_full = true;
    manager.virtual_hid_keyboard_reset(keyboard_peer);
    ok &= disconnected_sessions == std::vector<disconnected_session>{
                                       {keyboard_peer, keyboard_session},
                                       {keyboard_peer, replacement_keyboard_session},
                                   };
    ok &= posted_keyboard_reports.size() == reports_before_reset;
    if (!ok) {
      std::fprintf(stderr, "CoreHID client lifecycle checks failed\n");
    }
    result.set_value(ok);
  });
  passed &= future.get();

  {
    pqrs::karabiner::virtual_hid_device_service::corehid::client client;
    bool disconnected_notified = false;
    bool throwing_notified = false;
    bool keyboard_notified = false;
    bool pointing_notified = false;
    // .warning_reported, .connected, .connect_failed, .closed, and
    // .error_occurred are omitted below because these subscriptions only
    // test readiness delivery during async_stop.
    auto disconnected = client.connect({
        // .virtual_hid_pointing_ready is omitted because the disconnect check
        // uses keyboard readiness as its probe.
        .virtual_hid_keyboard_ready = [&](bool) {
          disconnected_notified = true;
        },
    });
    disconnected.reset();
    auto throwing = client.connect({
        // .virtual_hid_pointing_ready is omitted here because this subscription
        // injects a keyboard callback failure; readiness_connection checks pointing.
        .virtual_hid_keyboard_ready = [&](bool) {
          throwing_notified = true;
          throw std::runtime_error("test handler error");
        },
    });
    auto readiness_connection = client.connect({
        .virtual_hid_keyboard_ready = [&](bool ready) {
          keyboard_notified = !ready;
          pqrs::karabiner::virtual_hid_device_service::corehid::client_test_access::detach(client);
        },
        .virtual_hid_pointing_ready = [&](bool) {
          pointing_notified = true;
        },
    });

    std::promise<bool> result;
    auto future = result.get_future();
    client.async_stop();
    task.enqueue_to_dispatcher([&] {
      result.set_value(!disconnected_notified && throwing_notified && keyboard_notified && !pointing_notified);
    });
    if (!future.get()) {
      std::fprintf(stderr, "Client readiness subscription checks failed\n");
      passed = false;
    }
  }

  {
    using namespace pqrs::karabiner::virtual_hid_device_service::corehid;
    auto owner = std::make_unique<client>();
    bool transport_released_before_notifications = false;
    // The notification capture is destroyed while the transport members still exist.
    auto observer = std::shared_ptr<void>(nullptr, [instance = owner.get(), &transport_released_before_notifications](void*) {
      transport_released_before_notifications = client_test_access::transport_released(*instance);
    });
    auto connection = owner->connect({
        .connected = [observer] {},
    });
    observer.reset();

    std::promise<bool> detached;
    auto detach_result = detached.get_future();
    owner->async_start();
    task.enqueue_to_dispatcher([&] {
      const auto active = client_test_access::has_active_transport(*owner);
      client_test_access::detach(*owner);
      detached.set_value(active && !owner->attached());
    });
    const auto detached_with_active_transport = detach_result.get();
    owner.reset();
    if (!detached_with_active_transport || !transport_released_before_notifications) {
      std::fprintf(stderr, "CoreHID client did not release its transport before destroying notifications after detach\n");
      passed = false;
    }
  }

  task.detach_from_dispatcher();

  pqrs::dispatcher::extra::terminate_shared_dispatcher();
  return passed ? 0 : 1;
}
