#pragma once

#include "logger.hpp"
#include "virtual_hid_device_service_clients_manager.hpp"
#include <chrono>
#include <csignal>
#include <expected>
#include <future>
#include <memory>
#include <pqrs/dispatcher.hpp>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/constants.hpp>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/hid_report.hpp>
#include <pqrs/osx/xpc.hpp>
#include <span>
#include <string_view>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace xpc = pqrs::osx::xpc;

class virtual_hid_device_service_server final : public pqrs::dispatcher::dispatcher_client {
private:
  // Keep the guard first so member initialization failures also detach.
  pqrs::dispatcher::dispatcher_client_constructor_exception_guard dispatcher_client_constructor_exception_guard_{*this};

public:
  using make_error = xpc::make_error;

  [[nodiscard]] static std::string_view make_error_message(make_error error) noexcept {
    switch (error) {
      case make_error::invalid_options:
        return "Invalid listener options";
      case make_error::dispatcher_unavailable:
        return "Dispatcher is unavailable";
    }
    return "Unknown service server factory error";
  }

  struct make_parameters final {
    std::weak_ptr<pqrs::dispatcher::dispatcher> dispatcher;
    xpc::listener_options options{xpc::listener_options::configuration{
        .common_parameters = {
            .max_message_size = pqrs::karabiner::virtual_hid_device_service::corehid::constants::xpc_max_message_size,
        },
        .listener_parameters = {
            .service_name = pqrs::karabiner::virtual_hid_device_service::corehid::constants::get_mach_service_name(),
        },
    }};
  };

  // Create and assign the listener on the dispatcher before notifications can run.
  // Wait for local setup and return its failure reason; native activation remains
  // asynchronous. Keep the dispatcher alive until destruction finishes.
  // Allocation failures may throw.
  [[nodiscard]] static std::expected<std::unique_ptr<virtual_hid_device_service_server>, make_error> make(make_parameters parameters) {
    if (!parameters.options.validate()) {
      return std::unexpected(make_error::invalid_options);
    }
    auto dispatcher = parameters.dispatcher.lock();
    if (!dispatcher) {
      return std::unexpected(make_error::dispatcher_unavailable);
    }
    auto result = std::unique_ptr<virtual_hid_device_service_server>(
        new virtual_hid_device_service_server(dispatcher,
                                              std::move(parameters.options)));
    if (!result->attached()) {
      return std::unexpected(make_error::dispatcher_unavailable);
    }
    if (result->dispatcher_thread()) {
      if (auto started = result->create_server(); !started) {
        return std::unexpected(started.error());
      }
    } else {
      auto task = std::make_shared<std::packaged_task<std::expected<void, make_error>()>>(
          [state = result.get()] {
            return state->create_server();
          });
      auto ready = task->get_future();
      if (!result->enqueue_to_dispatcher([task] {
            (*task)();
          })) {
        return std::unexpected(make_error::dispatcher_unavailable);
      }
      if (auto started = ready.get(); !started) {
        return std::unexpected(started.error());
      }
    }
    return result;
  }

  ~virtual_hid_device_service_server() override {
    detach_from_dispatcher([this] {
      cleanup();
    });

    logger::get_logger()->debug("virtual_hid_device_service_server is terminated");
  }

private:
  virtual_hid_device_service_server(std::weak_ptr<pqrs::dispatcher::dispatcher> dispatcher,
                                    xpc::listener_options options)
      : dispatcher_client(std::move(dispatcher)),
        options_(std::move(options)) {
    dispatcher_client_constructor_exception_guard_.initialize();
  }

  // Destroy the client entries along with the server that assigned their peer IDs.
  void cleanup() noexcept {
    server_ = nullptr;
    virtual_hid_device_service_clients_manager_ = nullptr;
    sessions_.clear();
    blocked_peers_.clear();
  }

  static bool is_allowed_peer(const xpc::peer_context& peer) {
    // Skip the Team ID check so developers can use their own client builds.
    return peer.identity && peer.identity->get_euid() == 0;
  }

  // A reply can also be rejected if the session has already ended. Leave
  // teardown to XPC and ignore callbacks queued for the peer in the meantime.
  void handle_rejected_submission(xpc::peer_id peer_id, const char* message_type) {
    if (blocked_peers_.insert(peer_id).second) {
      logger::get_logger()->warn("peer_id:{0} XPC rejected {1}; ignoring further traffic until disconnect",
                                 peer_id,
                                 message_type);
    }
  }

  [[nodiscard]] bool is_current_session(const xpc::peer_context& peer) const {
    const auto session = sessions_.find(peer.id);
    return session != sessions_.end() && session->second == peer.session;
  }

  void handle_session_ended(const xpc::peer_context& peer, const std::error_code& error) {
    if (!is_current_session(peer)) {
      return;
    }

    sessions_.erase(peer.id);
    if (!blocked_peers_.erase(peer.id)) {
      logger::get_logger()->debug("peer_id:{0} XPC session ended: {1}",
                                  peer.id,
                                  error.message());
    }
    virtual_hid_device_service_clients_manager_->erase_client(peer.id);
  }

  // Run on the dispatcher for both initial startup and recovery. Assign the
  // listener before any transport notification can run.
  [[nodiscard]] std::expected<void, make_error> create_server() {
    auto created_manager = virtual_hid_device_service_clients_manager::make({
        .dispatcher = weak_dispatcher_,
        .handlers = {
            .status_changed = [this](auto peer_id,
                                     const auto& status) {
              if (auto session = sessions_.find(peer_id); session != sessions_.end() && !blocked_peers_.contains(peer_id)) {
                const auto result = server_->async_send(peer_id,
                                                        std::make_shared<const std::vector<uint8_t>>(virtual_hid_device_protocol::encode_status(status)),
                                                        session->second);
                if (result == xpc::submission_result::retryable ||
                    result == xpc::submission_result::session_mismatch) {
                  handle_rejected_submission(peer_id,
                                             "status notification");
                } else if (result == xpc::submission_result::permanent_failure) {
                  logger::get_logger()->warn("peer_id:{0} XPC permanently rejected a status notification",
                                             peer_id);
                }
              }
            },
            .report_queue_overflowed = [this](auto peer_id,
                                              auto session) {
              logger::get_logger()->warn("peer_id:{0} HID report queue overflowed; disconnecting client",
                                         peer_id);
              server_->async_cancel_peer(peer_id,
                                         session);
            },
        },
    });
    if (!created_manager) {
      return std::unexpected(make_error::dispatcher_unavailable);
    }
    virtual_hid_device_service_clients_manager_ = std::move(*created_manager);

    auto created_server = xpc::listener::make({
        .dispatcher = weak_dispatcher_,
        .options = options_,
        .handlers = {
            .listener_started = [] {
              logger::get_logger()->debug("virtual_hid_device_service_server: listener started");
            },
            .listener_recovery_required = [this](const auto& request) {
              logger::get_logger()->error("virtual_hid_device_service_server: XPC listener failed: {0}",
                                          request.error.message());
              switch (request.recommended_action) {
                case xpc::listener_recovery_action::recreate_listener:
                  // Destroy the failed listener and its peer state after signal delivery returns.
                  enqueue_to_dispatcher(
                      [this] {
                        cleanup();
                        if (auto started = create_server(); !started) {
                          logger::get_logger()->error("virtual_hid_device_service_server: could not recreate listener: {0}",
                                                      make_error_message(started.error()));
                        }
                      },
                      when_now() + std::chrono::seconds(1));
                  break;

                case xpc::listener_recovery_action::restart_process:
                  // Let launchd restore the Mach service through the normal shutdown path.
                  kill(getpid(),
                       SIGTERM);
                  break;
                case xpc::listener_recovery_action::correct_configuration:
                  break;
              }
            },
            .session_started = [this](const auto& peer) {
              sessions_.insert_or_assign(peer.id,
                                         peer.session);
              blocked_peers_.erase(peer.id);
              if (!is_allowed_peer(peer)) {
                server_->async_cancel_peer(peer.id,
                                           peer.session);
              }
            },
            .session_ended = [this](const auto& peer,
                                    const auto& error) {
              handle_session_ended(peer,
                                   error);
            },
            .peer_setup_failed = [](const auto& peer,
                                    const auto& error) {
              logger::get_logger()->debug("peer_id:{0} XPC peer setup failed: {1}",
                                          peer.id,
                                          error.message());
            },
            // Cancellation is asynchronous. Check messages already queued for unauthorized peers.
            .message_received = [this](const auto& peer,
                                       const auto& buffer) {
              if (is_current_session(peer) && is_allowed_peer(peer) && !blocked_peers_.contains(peer.id) &&
                  virtual_hid_device_service_clients_manager_->has_client(peer.id)) {
                handle_report(peer.id,
                              *buffer);
              }
            },
            .request_received = [this](const auto& context,
                                       const auto& buffer) {
              const auto peer_id = context.peer.id;
              if (!is_current_session(context.peer) || !is_allowed_peer(context.peer) || blocked_peers_.contains(peer_id)) {
                return;
              }

              // Processing a request can also submit a status notification.
              auto reply = handle_peer_request(context.peer,
                                               *buffer);
              if (!blocked_peers_.contains(peer_id) &&
                  server_->async_reply(context.reply,
                                       std::make_shared<const std::vector<uint8_t>>(std::move(reply))) != xpc::submission_result::accepted) {
                handle_rejected_submission(peer_id,
                                           "reply");
              }
            },
        },
    });
    if (!created_server) {
      cleanup();
      return std::unexpected(created_server.error());
    }
    server_ = std::move(*created_server);
    return {};
  }

  std::vector<uint8_t> handle_peer_request(const xpc::peer_context& peer, std::span<const uint8_t> buffer) {
    using namespace virtual_hid_device_protocol;
    const auto peer_id = peer.id;
    if (!buffer.empty() && buffer.front() == std::to_underlying(command::check_version)) {
      const auto peer_version = read_version(buffer);
      if (peer_version == version) {
        virtual_hid_device_service_clients_manager_->create_client(peer_id,
                                                                   peer.session);
      } else if (virtual_hid_device_service_clients_manager_->has_client(peer_id)) {
        virtual_hid_device_service_clients_manager_->erase_client(peer_id);
      }

      if (peer_version) {
        return make_version_message();
      }
      return encode_acknowledgment(false);
    }

    return encode_acknowledgment(virtual_hid_device_service_clients_manager_->has_client(peer_id) &&
                                 handle_request(peer_id,
                                                buffer));
  }

  bool handle_request(xpc::peer_id peer_id, std::span<const uint8_t> buffer) {
    if (buffer.empty()) {
      return false;
    }

    const auto command = static_cast<virtual_hid_device_protocol::command>(buffer.front());
    const auto parameters_data = buffer.subspan(1);
    if (!parameters_data.empty() &&
        command != virtual_hid_device_protocol::command::keyboard_initialize &&
        command != virtual_hid_device_protocol::command::pointing_initialize) {
      return false;
    }

    switch (command) {
      case virtual_hid_device_protocol::command::keyboard_initialize: {
        logger::get_logger()->debug("peer_id:{0} received request::virtual_hid_keyboard_initialize",
                                    peer_id);

        auto parameters = virtual_hid_device_protocol::read_keyboard_parameters(parameters_data);
        if (!parameters) {
          logger::get_logger()->warn("virtual_hid_device_service_server: received: virtual_hid_keyboard_initialize invalid parameters");
          return false;
        }

        virtual_hid_device_service_clients_manager_->initialize_keyboard(peer_id,
                                                                         *parameters);
        break;
      }

      case virtual_hid_device_protocol::command::keyboard_terminate:
        logger::get_logger()->debug("peer_id:{0} received request::virtual_hid_keyboard_terminate",
                                    peer_id);

        virtual_hid_device_service_clients_manager_->terminate_keyboard(peer_id);
        break;

      case virtual_hid_device_protocol::command::keyboard_reset:
        virtual_hid_device_service_clients_manager_->virtual_hid_keyboard_reset(peer_id);
        break;

      case virtual_hid_device_protocol::command::pointing_initialize: {
        logger::get_logger()->debug("peer_id:{0} received request::virtual_hid_pointing_initialize",
                                    peer_id);

        const auto parameters = virtual_hid_device_protocol::read_pointing_parameters(parameters_data);
        if (!parameters) {
          logger::get_logger()->warn("virtual_hid_device_service_server: received: virtual_hid_pointing_initialize invalid parameters");
          return false;
        }

        virtual_hid_device_service_clients_manager_->initialize_pointing(peer_id,
                                                                         *parameters);
        break;
      }

      case virtual_hid_device_protocol::command::pointing_terminate:
        logger::get_logger()->debug("peer_id:{0} received request::virtual_hid_pointing_terminate",
                                    peer_id);

        virtual_hid_device_service_clients_manager_->terminate_pointing(peer_id);
        break;

      case virtual_hid_device_protocol::command::pointing_reset:
        virtual_hid_device_service_clients_manager_->virtual_hid_pointing_reset(peer_id);
        break;

      default:
        return false;
    }

    // Send readiness snapshots as messages so they use the same ordered delivery
    // path, including the not-ready notification when a device is replaced.
    virtual_hid_device_service_clients_manager_->publish_status(peer_id);
    return true;
  }

  void handle_report(xpc::peer_id peer_id, const std::vector<uint8_t>& buffer) {
    if (buffer.empty()) {
      return;
    }

    constexpr size_t offset = 1;
    const auto type = static_cast<virtual_hid_device_protocol::report_type>(buffer.front());
    if (type == virtual_hid_device_protocol::report_type::pointing) {
      virtual_hid_device_service_clients_manager_->post_pointing_report(
          peer_id,
          buffer,
          offset,
          sizeof(virtual_hid_device_report::pointing_input));
      return;
    }

    if (type != virtual_hid_device_protocol::report_type::keyboard || buffer.size() <= offset) {
      return;
    }

    const auto id = static_cast<virtual_hid_device_report::report_id>(buffer[offset]);
    const auto expected_size = virtual_hid_device_protocol::get_keyboard_report_size(id);
    if (!expected_size) {
      logger::get_logger()->warn("post_keyboard_report: unexpected HID report ID {0}",
                                 std::to_underlying(id));
      return;
    }

    virtual_hid_device_service_clients_manager_->post_keyboard_report(peer_id,
                                                                      buffer,
                                                                      offset,
                                                                      *expected_size);
  }

  const xpc::listener_options options_;
  std::unique_ptr<virtual_hid_device_service_clients_manager> virtual_hid_device_service_clients_manager_;
  std::unique_ptr<xpc::listener> server_;
  std::unordered_map<xpc::peer_id, xpc::session_id> sessions_;
  std::unordered_set<xpc::peer_id> blocked_peers_;
};
