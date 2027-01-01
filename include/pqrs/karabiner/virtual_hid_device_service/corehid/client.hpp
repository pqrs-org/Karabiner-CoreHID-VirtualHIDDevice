#pragma once

// (C) Copyright Takayama Fumihiko 2026.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include "constants.hpp"
#include "hid_report.hpp"
#include "parameters.hpp"
#include "protocol.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <expected>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <pqrs/dispatcher.hpp>
#include <pqrs/gsl.hpp>
#include <pqrs/hid.hpp>
#include <pqrs/osx/xpc.hpp>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace pqrs::karabiner::virtual_hid_device_service::corehid {
namespace xpc = pqrs::osx::xpc;
class client final : public dispatcher::dispatcher_client {
private:
  // Keep the guard first so member initialization failures also detach.
  pqrs::dispatcher::dispatcher_client_constructor_exception_guard dispatcher_client_constructor_exception_guard_{*this};

public:
  struct handlers final {
    std::function<void(const std::string&)> warning_reported{};
    // Emitted after the daemon confirms the protocol version.
    std::function<void()> connected{};
    std::function<void(const std::error_code&)> connect_failed{};
    std::function<void()> closed{};
    std::function<void(const std::error_code&)> error_occurred{};
    std::function<void(bool)> virtual_hid_keyboard_ready{};
    std::function<void(bool)> virtual_hid_pointing_ready{};
  };

  // Methods

  using make_error = xpc::make_error;

  [[nodiscard]] static std::string_view make_error_message(make_error error) noexcept {
    switch (error) {
      case make_error::invalid_options:
        return "Invalid transport options";
      case make_error::dispatcher_unavailable:
        return "Dispatcher is unavailable";
    }
    return "Unknown client factory error";
  }

  struct make_parameters final {
    std::weak_ptr<dispatcher::dispatcher> dispatcher;
    client::handlers handlers{};
  };

  // Install handlers before automatically starting the connection. Connection
  // establishment and recovery remain asynchronous. Handlers run on the
  // dispatcher; exceptions are reported to stderr and delivery continues.
  // Native transport creation runs on the dispatcher; make waits for it and
  // returns its failure reason.
  // Handlers may run before make returns. Create and assign on the dispatcher
  // when a handler references the owning variable. Allocation failures may throw.
  [[nodiscard]] static std::expected<std::unique_ptr<client>, make_error> make(make_parameters parameters) {
    auto dispatcher = parameters.dispatcher.lock();
    if (!dispatcher) {
      return std::unexpected(make_error::dispatcher_unavailable);
    }
    auto result = std::unique_ptr<client>(new client(dispatcher,
                                                     std::move(parameters.handlers)));
    if (!result->attached()) {
      return std::unexpected(make_error::dispatcher_unavailable);
    }
    if (result->dispatcher_thread()) {
      if (auto started = result->create_client(); !started) {
        return std::unexpected(started.error());
      }
    } else {
      auto task = std::make_shared<std::packaged_task<std::expected<void, make_error>()>>(
          [state = result.get()] {
            return state->create_client();
          });
      auto ready = task->get_future();
      if (!result->enqueue_to_dispatcher([task] {
            (*task)();
          })) {
        return std::unexpected(make_error::dispatcher_unavailable);
      }
      // A live client keeps its registration until destruction; dispatcher
      // termination requires all clients to have detached first.
      if (auto started = ready.get(); !started) {
        return std::unexpected(started.error());
      }
    }
    return result;
  }

  // Discard queued notifications and wait for this process's transport cleanup
  // and executing callbacks. Destruction from this client's notification
  // handler aborts; enqueue destruction on the dispatcher to run after it returns.
  // Destroy before stopping the dispatcher. Daemon-side cleanup has an
  // independent lifetime.
  ~client() override {
    for (auto scope = notification_scope::current_; scope; scope = scope->previous_) {
      if (scope->owner_ == this) {
        std::abort();
      }
    }
    detach_from_dispatcher([this] {
      reset_transport();
    });
  }

  void async_virtual_hid_keyboard_initialize(const pqrs::karabiner::virtual_hid_device_service::corehid::virtual_hid_keyboard_parameters& parameters) {
    enqueue_to_dispatcher([this, parameters] {
      if (last_virtual_hid_keyboard_ready_ &&
          last_virtual_hid_keyboard_parameters_ == parameters) {
        return;
      }

      auto request = protocol::make_request(parameters);
      if (!request) {
        notify<&handlers::error_occurred>(std::make_error_code(std::errc::invalid_argument));
        return;
      }

      last_virtual_hid_keyboard_parameters_ = parameters;
      send_request(std::move(*request));
    });
  }

  void async_virtual_hid_keyboard_terminate() {
    enqueue_to_dispatcher([this] {
      last_virtual_hid_keyboard_parameters_.reset();
      send_request(protocol::make_request(protocol::command::keyboard_terminate));
    });
  }

  void async_virtual_hid_keyboard_reset() {
    async_request(protocol::command::keyboard_reset);
  }

  void async_virtual_hid_pointing_initialize(const virtual_hid_pointing_parameters& parameters) {
    enqueue_to_dispatcher([this, parameters] {
      if (last_virtual_hid_pointing_ready_ &&
          last_virtual_hid_pointing_parameters_ == parameters) {
        return;
      }

      auto request = protocol::make_request(parameters);
      if (!request) {
        notify<&handlers::error_occurred>(std::make_error_code(std::errc::invalid_argument));
        return;
      }

      last_virtual_hid_pointing_parameters_ = parameters;
      send_request(std::move(*request));
    });
  }

  void async_virtual_hid_pointing_terminate() {
    enqueue_to_dispatcher([this] {
      last_virtual_hid_pointing_parameters_.reset();
      send_request(protocol::make_request(protocol::command::pointing_terminate));
    });
  }

  void async_virtual_hid_pointing_reset() {
    async_request(protocol::command::pointing_reset);
  }

  void async_post_report(const hid_report::keyboard_input& report) {
    async_send_report(make_report_buffer(protocol::report_type::keyboard,
                                         report));
  }

  void async_post_report(const hid_report::consumer_input& report) {
    async_send_report(make_report_buffer(protocol::report_type::keyboard,
                                         report));
  }

  void async_post_report(const hid_report::apple_vendor_keyboard_input& report) {
    async_send_report(make_report_buffer(protocol::report_type::keyboard,
                                         report));
  }

  void async_post_report(const hid_report::apple_vendor_top_case_input& report) {
    async_send_report(make_report_buffer(protocol::report_type::keyboard,
                                         report));
  }

  void async_post_report(const hid_report::generic_desktop_input& report) {
    async_send_report(make_report_buffer(protocol::report_type::keyboard,
                                         report));
  }

  void async_post_report(const hid_report::pointing_input& report) {
    async_send_report(make_report_buffer(protocol::report_type::pointing,
                                         report));
  }

private:
  client(std::weak_ptr<dispatcher::dispatcher> dispatcher, handlers callbacks)
      : dispatcher_client(std::move(dispatcher)),
        callbacks_(std::move(callbacks)) {
    dispatcher_client_constructor_exception_guard_.initialize();
  }

  struct notification_scope final {
    explicit notification_scope(client& owner) noexcept
        : owner_(&owner),
          previous_(current_) {
      current_ = this;
    }
    ~notification_scope() { current_ = previous_; }

    const client* owner_;
    notification_scope* previous_;
    inline static thread_local notification_scope* current_{nullptr};
  };

  template <auto Member, typename... Args>
  void notify(const Args&... args) {
    if (const auto& callback = callbacks_.*Member) {
      notification_scope scope(*this);
      try {
        callback(args...);
      } catch (const std::exception& error) {
        std::fprintf(stderr,
                     "CoreHID client: notification handler threw: %s\n",
                     error.what());
      } catch (...) {
        std::fputs("CoreHID client: notification handler threw an unknown exception\n",
                   stderr);
      }
    }
  }

  // This method is executed in the dispatcher thread.
  void clear_state() {
    last_virtual_hid_keyboard_ready_ = false;
    last_virtual_hid_pointing_ready_ = false;
    last_virtual_hid_keyboard_parameters_ = std::nullopt;
    last_virtual_hid_pointing_parameters_ = std::nullopt;
    notify_readiness(false,
                     false);
  }

  // Run on the dispatcher, including destructor cleanup after detaching.
  void reset_transport() noexcept {
    // Invalidate forwarded notifications before tearing down the old transport.
    ++transport_generation_;

    // Transport destruction also waits for its in-flight request completions.
    client_.reset();
    checking_session_.reset();
    peer_.reset();
    submission_rejected_ = false;
  }

  // This method is executed in the dispatcher thread.
  std::expected<void, make_error> create_client() {
    const auto generation = ++transport_generation_;
    auto created_client = xpc::client::make({
        .dispatcher = weak_dispatcher_,
        .options = xpc::client_options({
            .common_parameters = {
                .max_message_size = constants::xpc_max_message_size,
            },
            .client_parameters = {
                .service_name = constants::get_mach_service_name(),
                .privileged = true,
            },
        }),
        .handlers = {
            .client_recovery_required = [this, generation](const auto& recovery) {
              checking_session_.reset();
              if (peer_) {
                handle_session_ended(generation,
                                     peer_->session);
              }
              enqueue_transport_callback(generation, [this, error = recovery.error] {
                notify<&handlers::connect_failed>(error);
              });

              // Terminal failures require a new transport. Generation checks reject stale retries.
              enqueue_to_dispatcher(
                  [this, generation, action = recovery.recommended_action] {
                    if (generation != transport_generation_) {
                      return;
                    }

                    reset_transport();
                    if (action != xpc::client_recovery_action::correct_configuration) {
                      if (auto result = create_client(); !result) {
                        notify<&handlers::connect_failed>(std::make_error_code(std::errc::operation_canceled));
                      }
                    }
                  },
                  when_now() + std::chrono::seconds(1));
            },
            .connection_retry_scheduled = [this, generation](const auto& error) {
              enqueue_transport_callback(generation, [this, error] {
                notify<&handlers::connect_failed>(error);
              });
            },
            .session_started = [this, generation](const auto& peer) {
              if (!peer.identity || peer.identity->get_euid() != 0) {
                client_->async_cancel_peer(peer.id,
                                           peer.session);
                enqueue_transport_callback(generation, [this] {
                  notify<&handlers::warning_reported>("The XPC service is not running as root.");
                });
                return;
              }

              check_peer_version(generation,
                                 peer);
            },
            .session_ended = [this, generation](const auto& peer,
                                                const auto& error) {
              handle_session_ended(generation,
                                   peer.session,
                                   error);
            },
            .message_received = [this, generation](const auto& peer,
                                                   const auto& buffer) {
              if (peer_ && peer_->session == peer.session) {
                enqueue_transport_callback(generation, [this, session = peer.session, buffer] {
                  if (peer_ && peer_->session == session) {
                    handle_message(*buffer);
                  }
                });
              }
            },
            .request_received = [this](const auto& context,
                                       const auto&) {
              if ((!peer_ || peer_->session != context.peer.session) && checking_session_ != context.peer.session) {
                return;
              }
              // A rejection during disconnect is covered by the session end.
              static_cast<void>(client_->async_reply(context.reply,
                                                     std::make_shared<const std::vector<uint8_t>>(protocol::encode_acknowledgment(false))));
            },
        },
    });
    if (!created_client) {
      return std::unexpected(created_client.error());
    }
    client_ = std::move(*created_client);

    return {};
  }

  void check_peer_version(uint64_t generation, const xpc::peer_context& peer) {
    checking_session_ = peer.session;
    const auto submission = client_->async_request_with_context(
        {
            .id = peer.id,
            .data = std::make_shared<const std::vector<uint8_t>>(protocol::make_version_message()),
            .completion = [this, generation, peer](auto result,
                                                   auto context) {
              // The lifecycle notification reports failures that end the session.
              if (generation != transport_generation_ || checking_session_ != peer.session || context.ended_session) {
                return;
              }
              checking_session_.reset();

              if (!result) {
                enqueue_transport_callback(generation, [this, error = result.error()] {
                  notify<&handlers::connect_failed>(error);
                });
                return;
              }

              const auto daemon_version = protocol::read_version(**result);
              if (daemon_version != protocol::version) {
                enqueue_transport_callback(generation, [this, daemon_version] {
                  notify<&handlers::warning_reported>(daemon_version
                                                          ? "XPC protocol version mismatch: client " + std::to_string(protocol::version) +
                                                                ", daemon " + std::to_string(*daemon_version)
                                                          : "The daemon did not return a valid XPC protocol version.");
                  notify<&handlers::connect_failed>(std::make_error_code(std::errc::protocol_not_supported));
                });
                return;
              }

              peer_ = peer;
              enqueue_transport_callback(generation, [this, session = peer.session] {
                if (peer_ && peer_->session == session) {
                  notify<&handlers::connected>();
                  handle_status({false,
                                 false});
                }
              });
            },
        },
        peer.session);
    // A rejected submission can race the session end notification.
    if (submission == xpc::submission_result::permanent_failure) {
      checking_session_.reset();
      enqueue_transport_callback(generation, [this, error = submission_error(submission)] {
        notify<&handlers::connect_failed>(error);
      });
    }
  }

  void handle_session_ended(uint64_t generation, xpc::session_id session, const std::error_code& error = {}) {
    if (checking_session_ == session) {
      checking_session_.reset();
      enqueue_transport_callback(generation, [this, error] {
        notify<&handlers::connect_failed>(error);
      });
    }
    if (peer_ && peer_->session == session) {
      peer_.reset();
      submission_rejected_ = false;
      enqueue_transport_callback(generation, [this, error] {
        if (error && error != xpc::make_error_code(xpc::errc::connection_interrupted)) {
          notify<&handlers::error_occurred>(error);
        }
        notify<&handlers::closed>();
        clear_state();
      });
    }
  }

  // A forwarded callback can still be queued when recovery replaces its transport.
  void enqueue_transport_callback(uint64_t generation, auto callback) {
    enqueue_to_dispatcher([this, generation, callback = std::move(callback)] {
      if (generation == transport_generation_) {
        callback();
      }
    });
  }

  // This method is executed in the dispatcher thread.
  void handle_message(const std::vector<uint8_t>& buffer) {
    const auto status = protocol::read_status(buffer);
    if (!status) {
      notify<&handlers::warning_reported>("virtual_hid_device_service::client: invalid status payload");
      return;
    }

    handle_status(*status);
  }

  void handle_status(const protocol::device_status& status) {
    last_virtual_hid_keyboard_ready_ = status.keyboard_ready;
    last_virtual_hid_pointing_ready_ = status.pointing_ready;
    notify_readiness(status.keyboard_ready,
                     status.pointing_ready);
  }

  void notify_readiness(bool keyboard_ready, bool pointing_ready) {
    notify<&handlers::virtual_hid_keyboard_ready>(keyboard_ready);
    notify<&handlers::virtual_hid_pointing_ready>(pointing_ready);
  }

  void async_request(protocol::command command) {
    enqueue_to_dispatcher([this, command] {
      send_request(protocol::make_request(command));
    });
  }

  void async_send_report(pqrs::not_null_shared_ptr_t<std::vector<uint8_t>> request_buffer) {
    enqueue_to_dispatcher([this, request_buffer] {
      // Input reports describe transient state and must not be replayed after reconnection.
      if (client_ && peer_ && !submission_rejected_) {
        handle_submission(client_->async_send(peer_->id,
                                              request_buffer,
                                              peer_->session));
      }
    });
  }

  static std::error_code submission_error(xpc::submission_result submission) {
    return submission == xpc::submission_result::retryable
               ? std::make_error_code(std::errc::resource_unavailable_try_again)
               : std::make_error_code(std::errc::operation_canceled);
  }

  void handle_submission(xpc::submission_result submission) {
    switch (submission) {
      case xpc::submission_result::accepted:
        break;
      case xpc::submission_result::retryable:
      case xpc::submission_result::session_mismatch:
        // Operations for this session stop until session_started reports the next session.
        submission_rejected_ = true;
        break;
      case xpc::submission_result::permanent_failure:
        enqueue_transport_callback(transport_generation_, [this, error = submission_error(submission)] {
          notify<&handlers::error_occurred>(error);
        });
        break;
    }
  }

  // Send from the dispatcher thread to preserve the order of client operations.
  void send_request(std::vector<uint8_t> request) {
    if (!client_) {
      return;
    }
    if (!peer_) {
      enqueue_transport_callback(transport_generation_, [this] {
        notify<&handlers::error_occurred>(xpc::make_error_code(xpc::errc::not_ready));
      });
      return;
    }

    if (submission_rejected_) {
      return;
    }

    const auto peer = *peer_;
    const auto submission = client_->async_request_with_context(
        {
            .id = peer.id,
            .data = std::make_shared<const std::vector<uint8_t>>(std::move(request)),
            .completion = [this, generation = transport_generation_, session = peer.session](auto result,
                                                                                             auto context) {
              if (generation != transport_generation_ || !peer_ || peer_->session != session || context.ended_session ||
                  (result && protocol::is_accepted(**result))) {
                return;
              }

              const auto error = result ? std::make_error_code(std::errc::protocol_error) : result.error();
              // Let callers retry initialization after either a transport error or a rejected request.
              last_virtual_hid_keyboard_parameters_.reset();
              last_virtual_hid_pointing_parameters_.reset();
              enqueue_transport_callback(generation, [this, error] {
                notify<&handlers::error_occurred>(error);
              });
            },
        },
        peer.session);
    if (submission == xpc::submission_result::permanent_failure) {
      last_virtual_hid_keyboard_parameters_.reset();
      last_virtual_hid_pointing_parameters_.reset();
    }
    handle_submission(submission);
  }

  template <typename T>
  pqrs::not_null_shared_ptr_t<std::vector<uint8_t>> make_report_buffer(protocol::report_type type, const T& report) const {
    static_assert(std::is_trivially_copyable_v<T>);

    auto buffer = std::make_shared<std::vector<uint8_t>>(1 + sizeof(report));
    buffer->front() = std::to_underlying(type);
    std::memcpy(buffer->data() + 1,
                std::addressof(report),
                sizeof(report));
    return buffer;
  }

  std::unique_ptr<xpc::client> client_;

  handlers callbacks_;
  uint64_t transport_generation_{0};
  std::optional<xpc::session_id> checking_session_;
  std::optional<xpc::peer_context> peer_;
  bool submission_rejected_{false};

  bool last_virtual_hid_keyboard_ready_{false};
  bool last_virtual_hid_pointing_ready_{false};

  std::optional<pqrs::karabiner::virtual_hid_device_service::corehid::virtual_hid_keyboard_parameters> last_virtual_hid_keyboard_parameters_;
  std::optional<virtual_hid_pointing_parameters> last_virtual_hid_pointing_parameters_;
};
} // namespace pqrs::karabiner::virtual_hid_device_service::corehid
