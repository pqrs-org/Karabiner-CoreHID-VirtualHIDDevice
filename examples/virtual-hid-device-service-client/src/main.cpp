#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <pqrs/karabiner/virtual_hid_device_service/corehid.hpp>
#include <pqrs/karabiner/virtual_hid_device_service/corehid/hid_report.hpp>
#include <pqrs/osx/autorelease_pool.hpp>
#include <pthread.h>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {
std::atomic<bool> exit_flag(false);
}

int main() {
  // Apple Aluminum USB Keyboard (A1243), ANSI.
  const pqrs::karabiner::virtual_hid_device_service::corehid::virtual_hid_keyboard_parameters keyboard_parameters{
      pqrs::hid::vendor_id::value_t{0x05ac},
      pqrs::hid::product_id::value_t{0x024f},
      pqrs::hid::country_code::us,
  };
  const pqrs::karabiner::virtual_hid_device_service::corehid::virtual_hid_pointing_parameters pointing_parameters{
      pqrs::hid::vendor_id::value_t{0x16c0},
      pqrs::hid::product_id::value_t{0x27da},
  };

  // Worker threads inherit this mask. Handle SIGINT on the main thread so
  // shutdown can safely stop clients and join the worker threads.
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals,
            SIGINT);
  if (const auto error = pthread_sigmask(SIG_BLOCK,
                                         &signals,
                                         nullptr);
      error != 0) {
    std::cerr << "pthread_sigmask failed: " << std::strerror(error) << std::endl;
    return EXIT_FAILURE;
  }

  // Needed before using `pqrs::karabiner::virtual_hid_device_service::corehid::client`.
  pqrs::dispatcher::extra::initialize_shared_dispatcher(
      pqrs::osx::autorelease_pool::execute_with_autorelease_pool);

  std::mutex client_mutex;
  using client = pqrs::karabiner::virtual_hid_device_service::corehid::client;
  std::unique_ptr<client> client1;
  std::unique_ptr<client> client2;

  std::mutex keyboard_thread_mutex;
  std::unique_ptr<std::thread> keyboard_thread1;
  std::unique_ptr<std::thread> keyboard_thread2;

  std::mutex pointing_thread_mutex;
  std::unique_ptr<std::thread> pointing_thread1;

  //
  // client1
  //

  client::handlers handlers1{
      .warning_reported = [](auto&& message) {
        std::cout << "warning: " << message << std::endl;
      },
      .connected = [&client1, &client_mutex, keyboard_parameters, pointing_parameters] {
        std::lock_guard<std::mutex> lock(client_mutex);
        if (!client1 || exit_flag) {
          return;
        }

        std::cout << "connected" << std::endl;

        client1->async_virtual_hid_keyboard_initialize(keyboard_parameters);
        client1->async_virtual_hid_pointing_initialize(pointing_parameters);
      },
      .connect_failed = [](auto&& error_code) {
        std::cout << "connect_failed " << error_code << std::endl;
      },
      .closed = [] {
        std::cout << "closed" << std::endl;
      },
      .error_occurred = [](auto&& error_code) {
        std::cout << "error_occurred " << error_code << std::endl;
      },
      .virtual_hid_keyboard_ready = [&client1, &client_mutex, &keyboard_thread1, &keyboard_thread_mutex](auto&& ready) {
        if (!keyboard_thread1) {
          std::cout << "virtual_hid_keyboard_ready " << ready << std::endl;
        }

        if (ready && !exit_flag) {
          std::lock_guard<std::mutex> lock(keyboard_thread_mutex);

          if (!keyboard_thread1) {
            keyboard_thread1 = std::make_unique<std::thread>([&client1, &client_mutex] {
              std::this_thread::sleep_for(std::chrono::milliseconds(500));

              {
                std::lock_guard<std::mutex> lock(client_mutex);

                if (client1 && !exit_flag) {
                  // key down (shift+e)
                  {
                    pqrs::karabiner::virtual_hid_device_service::corehid::hid_report::keyboard_input report;
                    report.modifiers.insert(pqrs::karabiner::virtual_hid_device_service::corehid::hid_report::modifier::left_shift);
                    report.keys.insert(type_safe::get(pqrs::hid::usage::keyboard_or_keypad::keyboard_e));
                    client1->async_post_report(report);
                  }

                  // key up
                  {
                    pqrs::karabiner::virtual_hid_device_service::corehid::hid_report::keyboard_input report;
                    client1->async_post_report(report);
                  }

                  // key down (dpad down)
                  {
                    pqrs::karabiner::virtual_hid_device_service::corehid::hid_report::generic_desktop_input report;
                    report.keys.insert(type_safe::get(pqrs::hid::usage::generic_desktop::dpad_down));
                    client1->async_post_report(report);
                  }

                  // key up
                  {
                    pqrs::karabiner::virtual_hid_device_service::corehid::hid_report::generic_desktop_input report;
                    client1->async_post_report(report);
                  }
                }
              }
            });
          }
        }
      },
      .virtual_hid_pointing_ready = [&client1, &client_mutex, &pointing_thread1, &pointing_thread_mutex](auto&& ready) {
        if (!pointing_thread1) {
          std::cout << "virtual_hid_pointing_ready " << ready << std::endl;
        }

        if (ready && !exit_flag) {
          std::lock_guard<std::mutex> lock(pointing_thread_mutex);

          if (!pointing_thread1) {
            pointing_thread1 = std::make_unique<std::thread>([&client1, &client_mutex] {
              for (int i = 0; i < 400 && !exit_flag; ++i) {
                {
                  std::lock_guard<std::mutex> lock(client_mutex);

                  if (client1) {
                    pqrs::karabiner::virtual_hid_device_service::corehid::hid_report::pointing_input report;
                    report.x = static_cast<uint8_t>(static_cast<int8_t>(std::cos(0.1 * i) * 20));
                    report.y = static_cast<uint8_t>(static_cast<int8_t>(std::sin(0.1 * i) * 20));
                    client1->async_post_report(report);
                  }
                }

                std::this_thread::sleep_for(std::chrono::milliseconds(5));
              }
            });
          }
        }
      },
  };

  //
  // client2
  //

  client::handlers handlers2{
      .warning_reported = [](const auto& message) {
        std::cout << "client2 warning: " << message << std::endl;
      },
      .connected = [&client2, &client_mutex, keyboard_parameters] {
        std::lock_guard<std::mutex> lock(client_mutex);
        if (client2 && !exit_flag) {
          client2->async_virtual_hid_keyboard_initialize(keyboard_parameters);
        }
      },
      .connect_failed = [](const auto& error_code) {
        std::cout << "client2 connect_failed " << error_code << std::endl;
      },
      .closed = [] {
        std::cout << "client2 closed" << std::endl;
      },
      .error_occurred = [](const auto& error_code) {
        std::cout << "client2 error_occurred " << error_code << std::endl;
      },
      .virtual_hid_keyboard_ready = [&client2, &client_mutex, &keyboard_thread2, &keyboard_thread_mutex](auto&& ready) {
        if (ready && !exit_flag) {
          std::lock_guard<std::mutex> lock(keyboard_thread_mutex);

          if (!keyboard_thread2) {
            keyboard_thread2 = std::make_unique<std::thread>([&client2, &client_mutex] {
              std::this_thread::sleep_for(std::chrono::milliseconds(1000));

              {
                std::lock_guard<std::mutex> lock(client_mutex);

                if (client2 && !exit_flag) {
                  // key down (g)
                  {
                    pqrs::karabiner::virtual_hid_device_service::corehid::hid_report::keyboard_input report;
                    report.keys.insert(type_safe::get(pqrs::hid::usage::keyboard_or_keypad::keyboard_g));
                    client2->async_post_report(report);
                  }

                  // key up
                  {
                    pqrs::karabiner::virtual_hid_device_service::corehid::hid_report::keyboard_input report;
                    client2->async_post_report(report);
                  }
                }
              }
            });
          }
        }
      },
      // .virtual_hid_pointing_ready is omitted because client2 only initializes a keyboard.
  };

  {
    struct startup_task final : pqrs::dispatcher::dispatcher_client {
      startup_task()
          : dispatcher_client(pqrs::dispatcher::extra::get_shared_dispatcher()) {}
      ~startup_task() override { detach_from_dispatcher(); }
    } startup;
    auto task = std::make_shared<std::packaged_task<void()>>([&] {
      auto first = client::make({
          .dispatcher = pqrs::dispatcher::extra::get_shared_dispatcher(),
          .handlers = std::move(handlers1),
      });
      if (!first) {
        throw std::runtime_error(std::string(client::make_error_message(first.error())));
      }
      client1 = std::move(*first);
      auto second = client::make({
          .dispatcher = pqrs::dispatcher::extra::get_shared_dispatcher(),
          .handlers = std::move(handlers2),
      });
      if (!second) {
        throw std::runtime_error(std::string(client::make_error_message(second.error())));
      }
      client2 = std::move(*second);
    });
    auto ready = task->get_future();
    if (!startup.enqueue_to_dispatcher([task] {
          (*task)();
        })) {
      throw std::runtime_error("Dispatcher is unavailable during client setup");
    }
    task.reset();
    ready.get();
  }

  //
  // Wait control-c
  //

  std::cout << std::endl;
  std::cout << "Press control+c to quit." << std::endl;
  std::cout << std::endl;

  std::cout << "Mach service: " << pqrs::karabiner::virtual_hid_device_service::corehid::constants::get_mach_service_name() << std::endl;

  int received_signal = 0;
  const auto wait_error = sigwait(&signals,
                                  &received_signal);
  if (wait_error != 0) {
    std::cerr << "sigwait failed: " << std::strerror(wait_error) << std::endl;
  }
  exit_flag = true;

  //
  // Termination
  //

  {
    // Destruction waits for dispatcher callbacks, so release the lock first.
    decltype(client1) stopping_client1;
    decltype(client2) stopping_client2;
    std::lock_guard<std::mutex> lock(client_mutex);
    stopping_client1 = std::move(client1);
    stopping_client2 = std::move(client2);
  }

  {
    std::lock_guard<std::mutex> lock(keyboard_thread_mutex);
    if (keyboard_thread1) {
      keyboard_thread1->join();
    }
    if (keyboard_thread2) {
      keyboard_thread2->join();
    }
  }

  {
    std::lock_guard<std::mutex> lock(pointing_thread_mutex);
    if (pointing_thread1) {
      pointing_thread1->join();
    }
  }

  // Needed after using `pqrs::karabiner::virtual_hid_device_service::corehid::client`.
  pqrs::dispatcher::extra::terminate_shared_dispatcher();

  return wait_error == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
