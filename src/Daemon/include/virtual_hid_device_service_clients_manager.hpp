#pragma once

#include "logger.hpp"
#include "virtual_device.hpp"
#include <chrono>
#include <cstdio>
#include <exception>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <pqrs/dispatcher.hpp>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/hid_report.hpp>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/parameters.hpp>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/protocol.hpp>
#include <pqrs/osx/xpc/types.hpp>
#include <span>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace virtual_hid_device_protocol = pqrs::karabiner::virtual_hid_device_service::corehid::protocol;
namespace virtual_hid_device_report = pqrs::karabiner::virtual_hid_device_service::corehid::hid_report;

class virtual_hid_device_service_clients_manager final : public pqrs::dispatcher::dispatcher_client {
private:
  // Keep the guard first so member initialization failures also detach.
  pqrs::dispatcher::dispatcher_client_constructor_exception_guard dispatcher_client_constructor_exception_guard_{*this};

public:
  struct handlers final {
    std::function<void(pqrs::osx::xpc::peer_id,
                       const virtual_hid_device_protocol::device_status&)>
        status_changed;
    std::function<void(pqrs::osx::xpc::peer_id,
                       pqrs::osx::xpc::session_id)>
        report_queue_overflowed;
  };

  enum class make_error {
    dispatcher_unavailable,
  };

  [[nodiscard]] static std::string_view make_error_message(make_error error) noexcept {
    switch (error) {
      case make_error::dispatcher_unavailable:
        return "Dispatcher is unavailable";
    }
    return "Unknown clients manager factory error";
  }

  struct make_parameters final {
    std::weak_ptr<pqrs::dispatcher::dispatcher> dispatcher;
    virtual_hid_device_service_clients_manager::handlers handlers{};
  };

  // Install handlers before automatically starting readiness checks and retries.
  // Notifications run on the dispatcher. Keep it alive until destruction finishes.
  // Allocation failures may throw.
  [[nodiscard]] static std::expected<std::unique_ptr<virtual_hid_device_service_clients_manager>, make_error> make(make_parameters parameters) {
    auto dispatcher = parameters.dispatcher.lock();
    if (!dispatcher) {
      return std::unexpected(make_error::dispatcher_unavailable);
    }
    auto result = std::unique_ptr<virtual_hid_device_service_clients_manager>(
        new virtual_hid_device_service_clients_manager(dispatcher,
                                                       std::move(parameters.handlers)));
    if (!result->attached()) {
      return std::unexpected(make_error::dispatcher_unavailable);
    }
    result->start();
    if (!result->ready_timer_.enabled()) {
      return std::unexpected(make_error::dispatcher_unavailable);
    }
    return result;
  }

  ~virtual_hid_device_service_clients_manager() override {
    detach_from_dispatcher([this] {
      ready_timer_.stop();
      client_entries_.clear();
    });
  }

  // This method needs to be called in the dispatcher thread.
  void create_client(pqrs::osx::xpc::peer_id peer_id, pqrs::osx::xpc::session_id session) {
    require_dispatcher_thread(__func__);

    auto log_label = fmt::format("peer_id:{0}",
                                 peer_id);

    if (client_entries_.contains(peer_id)) {
      logger::get_logger()->debug(
          "{0} client already exists",
          log_label);
      return;
    }

    auto entry = std::make_unique<client_entry>(session);
    client_entries_.emplace(peer_id,
                            std::move(entry));

    logger::get_logger()->debug("{0} virtual_hid_device_service_clients_manager client is added (size: {1})",
                                log_label,
                                client_entries_.size());
  }

  // This method needs to be called in the dispatcher thread.
  bool has_client(pqrs::osx::xpc::peer_id peer_id) const {
    return find_client(peer_id) != nullptr;
  }

  // This method needs to be called in the dispatcher thread.
  void erase_client(pqrs::osx::xpc::peer_id peer_id) {
    require_dispatcher_thread(__func__);

    auto log_label = fmt::format("peer_id:{0}",
                                 peer_id);

    client_entries_.erase(peer_id);

    logger::get_logger()->debug("{0} virtual_hid_device_service_clients_manager client is removed (size: {1})",
                                log_label,
                                client_entries_.size());
  }

  void initialize_keyboard(pqrs::osx::xpc::peer_id peer_id,
                           const pqrs::karabiner::virtual_hid_device_service::corehid::virtual_hid_keyboard_parameters& parameters) {
    require_dispatcher_thread(__func__);

    if (auto entry = find_client(peer_id)) {
      entry->initialize_keyboard(parameters, [&] {
        check_status_changed(peer_id,
                             *entry);
      });
    }
  }

  void terminate_keyboard(pqrs::osx::xpc::peer_id peer_id) {
    require_dispatcher_thread(__func__);

    if (auto entry = find_client(peer_id)) {
      entry->terminate_keyboard();
    }
  }

  void initialize_pointing(pqrs::osx::xpc::peer_id peer_id,
                           const pqrs::karabiner::virtual_hid_device_service::corehid::virtual_hid_pointing_parameters& parameters) {
    require_dispatcher_thread(__func__);

    if (auto entry = find_client(peer_id)) {
      entry->initialize_pointing(parameters, [&] {
        check_status_changed(peer_id,
                             *entry);
      });
    }
  }

  void terminate_pointing(pqrs::osx::xpc::peer_id peer_id) {
    require_dispatcher_thread(__func__);

    if (auto entry = find_client(peer_id)) {
      entry->terminate_pointing();
    }
  }

  // This method needs to be called in the dispatcher thread.
  void virtual_hid_keyboard_reset(pqrs::osx::xpc::peer_id peer_id) {
    require_dispatcher_thread(__func__);

    if (auto entry = find_client(peer_id); entry && !entry->reset_keyboard()) {
      handle_report_queue_overflow(peer_id);
    }
  }

  // This method needs to be called in the dispatcher thread.
  void virtual_hid_pointing_reset(pqrs::osx::xpc::peer_id peer_id) {
    require_dispatcher_thread(__func__);

    if (auto entry = find_client(peer_id);
        entry && !entry->pointing().post_empty_report<virtual_hid_device_report::pointing_input>()) {
      handle_report_queue_overflow(peer_id);
    }
  }

  // This method needs to be called in the dispatcher thread.
  void publish_status(pqrs::osx::xpc::peer_id peer_id) {
    require_dispatcher_thread(__func__);

    if (auto entry = find_client(peer_id)) {
      check_status_changed(peer_id,
                           *entry);
    }
  }

  // This method needs to be called in the dispatcher thread.
  void post_keyboard_report(pqrs::osx::xpc::peer_id peer_id,
                            const std::vector<uint8_t>& buffer,
                            size_t report_offset,
                            size_t expected_size) {
    post_report(peer_id,
                buffer,
                report_offset,
                expected_size,
                &client_entry::keyboard);
  }

  // This method needs to be called in the dispatcher thread.
  void post_pointing_report(pqrs::osx::xpc::peer_id peer_id,
                            const std::vector<uint8_t>& buffer,
                            size_t report_offset,
                            size_t expected_size) {
    post_report(peer_id,
                buffer,
                report_offset,
                expected_size,
                &client_entry::pointing);
  }

private:
  virtual_hid_device_service_clients_manager(std::weak_ptr<pqrs::dispatcher::dispatcher> dispatcher,
                                             handlers callbacks)
      : dispatcher_client(std::move(dispatcher)),
        callbacks_(std::make_shared<const handlers>(std::move(callbacks))) {
    dispatcher_client_constructor_exception_guard_.initialize();
  }

  void require_dispatcher_thread(const char* function) const {
    if (!dispatcher_thread()) {
      throw std::logic_error(fmt::format("{0} is called in wrong thread",
                                         function));
    }
  }

  void start() {
    ready_timer_.start(
        [this] {
          for (const auto& [peer_id, entry] : client_entries_) {
            if (!entry) {
              continue;
            }
            entry->retry_failed_devices([&] {
              // Publish the failed state before a replacement can become ready.
              check_status_changed(peer_id,
                                   *entry);
            });
            check_status_changed(peer_id,
                                 *entry);
          }
        },
        std::chrono::seconds(1));
  }

  using clock = std::chrono::steady_clock;
  using keyboard_parameters = pqrs::karabiner::virtual_hid_device_service::corehid::virtual_hid_keyboard_parameters;
  using pointing_parameters = pqrs::karabiner::virtual_hid_device_service::corehid::virtual_hid_pointing_parameters;

  class client_entry final {
  public:
    explicit client_entry(pqrs::osx::xpc::session_id session)
        : session(session) {}

    const pqrs::osx::xpc::session_id session;

    const virtual_device& keyboard() const { return keyboard_; }
    const virtual_device& pointing() const { return pointing_; }

    // Publish readiness after removing the old device, before its replacement can become ready.
    void initialize_keyboard(const keyboard_parameters& parameters,
                             auto&& before_create) {
      if (keyboard_parameters_ == parameters) {
        return;
      }

      keyboard_.terminate();
      before_create();
      keyboard_parameters_ = parameters;
      create_keyboard();
    }

    void initialize_pointing(const pointing_parameters& parameters,
                             auto&& before_create) {
      if (pointing_parameters_ == parameters) {
        return;
      }

      pointing_.terminate();
      before_create();
      pointing_parameters_ = parameters;
      create_pointing();
    }

    void terminate_keyboard() {
      keyboard_parameters_.reset();
      keyboard_.terminate();
    }

    void terminate_pointing() {
      pointing_parameters_.reset();
      pointing_.terminate();
    }

    [[nodiscard]] bool reset_keyboard() const {
      return keyboard_.post_empty_report<virtual_hid_device_report::keyboard_input>() &&
             keyboard_.post_empty_report<virtual_hid_device_report::consumer_input>() &&
             keyboard_.post_empty_report<virtual_hid_device_report::apple_vendor_keyboard_input>() &&
             keyboard_.post_empty_report<virtual_hid_device_report::apple_vendor_top_case_input>() &&
             keyboard_.post_empty_report<virtual_hid_device_report::generic_desktop_input>();
    }

    void retry_failed_devices(auto&& before_retry) {
      const auto now = clock::now();
      const auto retry_keyboard = keyboard_.failed() && now >= keyboard_retry_time_;
      const auto retry_pointing = pointing_.failed() && now >= pointing_retry_time_;
      if (retry_keyboard || retry_pointing) {
        before_retry();
      }
      if (retry_keyboard) {
        create_keyboard();
      }
      if (retry_pointing) {
        create_pointing();
      }
    }

    virtual_hid_device_protocol::device_status make_status() const {
      return {
          .keyboard_ready = keyboard_.ready(),
          .pointing_ready = pointing_.ready(),
      };
    }

    virtual_hid_device_protocol::device_status last_status{false,
                                                           false};

  private:
    void create_keyboard() {
      keyboard_.initialize_keyboard(*keyboard_parameters_);
      keyboard_retry_time_ = clock::now() + std::chrono::seconds(5);
    }

    void create_pointing() {
      pointing_.initialize_pointing(*pointing_parameters_);
      pointing_retry_time_ = clock::now() + std::chrono::seconds(5);
    }

    virtual_device keyboard_;
    virtual_device pointing_;
    std::optional<keyboard_parameters> keyboard_parameters_;
    std::optional<pointing_parameters> pointing_parameters_;
    clock::time_point keyboard_retry_time_;
    clock::time_point pointing_retry_time_;
  };

  client_entry* find_client(pqrs::osx::xpc::peer_id peer_id) const {
    const auto it = client_entries_.find(peer_id);
    return it == client_entries_.end() ? nullptr : it->second.get();
  }

  template <auto Member, typename... Args>
  void notify(const Args&... args) {
    auto callbacks = callbacks_;
    if (const auto& callback = (*callbacks).*Member) {
      try {
        callback(args...);
      } catch (const std::exception& error) {
        std::fprintf(stderr,
                     "CoreHID clients manager: notification handler threw: %s\n",
                     error.what());
      } catch (...) {
        std::fputs("CoreHID clients manager: notification handler threw an unknown exception\n",
                   stderr);
      }
    }
  }

  void handle_report_queue_overflow(pqrs::osx::xpc::peer_id peer_id) {
    // Destroy both devices immediately. Keep the peer ID until XPC disconnects so
    // a queued version check cannot recreate devices on the outgoing connection.
    auto& entry = client_entries_.at(peer_id);
    const auto session = entry->session;
    entry.reset();
    notify<&handlers::report_queue_overflowed>(peer_id,
                                               session);
  }

  void check_status_changed(pqrs::osx::xpc::peer_id peer_id,
                            client_entry& entry) {
    const auto status = entry.make_status();
    if (entry.last_status != status) {
      entry.last_status = status;
      notify<&handlers::status_changed>(peer_id,
                                        status);
    }
  }

  void post_report(pqrs::osx::xpc::peer_id peer_id,
                   const std::vector<uint8_t>& buffer,
                   size_t report_offset,
                   size_t expected_size,
                   const virtual_device& (client_entry::*get_device)() const) {
    require_dispatcher_thread(__func__);

    if (report_offset > buffer.size() || expected_size != buffer.size() - report_offset) {
      logger::get_logger()->warn("post_report: buffer size error");
      return;
    }

    if (auto entry = find_client(peer_id);
        entry && !(entry->*get_device)().post_report(std::span(buffer).subspan(report_offset))) {
      handle_report_queue_overflow(peer_id);
    }
  }

  const pqrs::not_null_shared_ptr_t<const handlers> callbacks_;
  std::unordered_map<pqrs::osx::xpc::peer_id, std::unique_ptr<client_entry>> client_entries_;

  // Construct after potentially throwing members; destruction requires detach.
  pqrs::dispatcher::extra::timer ready_timer_{*this};
};
