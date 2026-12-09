#pragma once

#include "logger.hpp"
#include "virtual_hid_device_service_clients_manager.hpp"
#include <chrono>
#include <csignal>
#include <memory>
#include <pqrs/dispatcher.hpp>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/constants.hpp>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/hid_report.hpp>
#include <pqrs/osx/xpc.hpp>
#include <pqrs/signal_slot/scoped_connection.hpp>
#include <span>
#include <unistd.h>
#include <unordered_set>
#include <vector>

namespace xpc = pqrs::osx::xpc;

class virtual_hid_device_service_server final : public pqrs::dispatcher::extra::dispatcher_client {
private:
  // Keep the guard first so member initialization failures also detach.
  pqrs::dispatcher::extra::dispatcher_client_constructor_exception_guard dispatcher_client_constructor_exception_guard_{*this};

public:
  virtual_hid_device_service_server() {
    dispatcher_client_constructor_exception_guard_.initialize(
        [&] {
          create_server();

          logger::get_logger()->debug("virtual_hid_device_service_server is initialized");
        },
        [this] {
          cleanup();
        });
  }

  ~virtual_hid_device_service_server() override {
    detach_from_dispatcher([this] {
      cleanup();
    });

    logger::get_logger()->debug("virtual_hid_device_service_server is terminated");
  }

private:
  // Destroy the client entries along with the server that assigned their peer IDs.
  void cleanup() noexcept {
    clients_manager_connection_.reset();
    server_connection_.reset();
    server_ = nullptr;
    virtual_hid_device_service_clients_manager_ = nullptr;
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
      logger::get_logger()->warn("peer_id:{0} XPC rejected {1}; ignoring further traffic until disconnect", peer_id, message_type);
    }
  }

  void handle_peer_closed(xpc::peer_id peer_id) {
    blocked_peers_.erase(peer_id);
    virtual_hid_device_service_clients_manager_->erase_client(peer_id);
  }

  void create_server() {
    virtual_hid_device_service_clients_manager_ = std::make_unique<virtual_hid_device_service_clients_manager>(weak_dispatcher_);
    clients_manager_connection_ = virtual_hid_device_service_clients_manager_->connect({
        .status_changed = [this](auto peer_id, const auto& status) {
          if (!blocked_peers_.contains(peer_id) &&
              !server_->async_send(peer_id, std::make_shared<const std::vector<uint8_t>>(virtual_hid_device_protocol::encode_status(status)))) {
            handle_rejected_submission(peer_id, "status notification");
          }
        },
        .report_queue_overflowed = [this](auto peer_id) {
          logger::get_logger()->warn("peer_id:{0} HID report queue overflowed; disconnecting client", peer_id);
          server_->async_cancel_peer(peer_id);
        },
    });

    server_ = std::make_unique<xpc::listener>(
        weak_dispatcher_,
        xpc::listener_options({
            .common_parameters = {
                .max_message_size = pqrs::karabiner::virtual_hid_device_service::corehid::constants::xpc_max_message_size,
            },
            .listener_parameters = {
                .service_name = pqrs::karabiner::virtual_hid_device_service::corehid::constants::get_mach_service_name(),
            },
        }));

    server_connection_ = server_->connect({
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
                    create_server();
                  },
                  when_now() + std::chrono::seconds(1));
              break;

            case xpc::listener_recovery_action::restart_process:
              // Let launchd restore the Mach service through the normal shutdown path.
              kill(getpid(), SIGTERM);
              break;
            case xpc::listener_recovery_action::correct_configuration:
              break;
          }
        },
        .peer_ready = [this](const auto& peer) {
          if (!is_allowed_peer(peer)) {
            server_->async_cancel_peer(peer.id);
          }
        },
        .peer_interrupted = [this](const auto& peer) {
          handle_peer_closed(peer.id);
        },
        .peer_invalidated = [this](const auto& peer, const auto&) {
          handle_peer_closed(peer.id);
        },
        // Cancellation is asynchronous. Check messages already queued for unauthorized peers.
        .message_received = [this](const auto& peer, const auto& buffer) {
          if (is_allowed_peer(peer) && !blocked_peers_.contains(peer.id) &&
              virtual_hid_device_service_clients_manager_->has_client(peer.id)) {
            handle_report(peer.id, *buffer);
          }
        },
        .request_received = [this](const auto& context, const auto& buffer) {
          const auto peer_id = context.peer.id;
          if (!is_allowed_peer(context.peer) || blocked_peers_.contains(peer_id)) {
            return;
          }

          // Processing a request can also submit a status notification.
          auto reply = handle_peer_request(peer_id, *buffer);
          if (!blocked_peers_.contains(peer_id) &&
              !server_->async_reply(context.reply, std::make_shared<const std::vector<uint8_t>>(std::move(reply)))) {
            handle_rejected_submission(peer_id, "reply");
          }
        },
    });

    server_->async_start();
  }

  std::vector<uint8_t> handle_peer_request(xpc::peer_id peer_id, std::span<const uint8_t> buffer) {
    using namespace virtual_hid_device_protocol;
    if (!buffer.empty() && buffer.front() == std::to_underlying(command::check_version)) {
      const auto peer_version = read_version(buffer);
      if (peer_version == version) {
        virtual_hid_device_service_clients_manager_->create_client(peer_id);
      } else if (virtual_hid_device_service_clients_manager_->has_client(peer_id)) {
        virtual_hid_device_service_clients_manager_->erase_client(peer_id);
      }

      if (peer_version) {
        return make_version_message();
      }
      return encode_acknowledgment(false);
    }

    return encode_acknowledgment(virtual_hid_device_service_clients_manager_->has_client(peer_id) &&
                                 handle_request(peer_id, buffer));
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

        virtual_hid_device_service_clients_manager_->initialize_keyboard(peer_id, *parameters);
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

        virtual_hid_device_service_clients_manager_->initialize_pointing(peer_id, *parameters);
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

    virtual_hid_device_service_clients_manager_->post_keyboard_report(peer_id, buffer, offset, *expected_size);
  }

  std::unique_ptr<virtual_hid_device_service_clients_manager> virtual_hid_device_service_clients_manager_;
  std::unique_ptr<xpc::listener> server_;
  pqrs::signal_slot::scoped_connection server_connection_;
  pqrs::signal_slot::scoped_connection clients_manager_connection_;
  std::unordered_set<xpc::peer_id> blocked_peers_;
};
