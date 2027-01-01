#include "virtual_hid_device_service_server.hpp"
#include <csignal>
#include <cstdlib>
#include <dispatch/dispatch.h>
#include <memory>
#include <pqrs/cf/bundle.hpp>
#include <pqrs/osx/autorelease_pool.hpp>
#include <pqrs/osx/process_info.hpp>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

extern "C" void karabiner_corehid_prompt_and_wait_for_accessibility_permission();
extern "C" bool karabiner_corehid_has_accessibility_permission();
extern "C" void karabiner_corehid_monitor_accessibility_permission();

int main(int argc, char* argv[]) {
  if (argc == 2 && std::string_view(argv[1]) == "--check-accessibility-permission") {
    return karabiner_corehid_has_accessibility_permission() ? EXIT_SUCCESS : EXIT_FAILURE;
  }

  if (geteuid() != 0) {
    // Keep the prompt's app alive until access is granted or this user no longer owns the console.
    karabiner_corehid_prompt_and_wait_for_accessibility_permission();
    return 0;
  }

  std::signal(SIGINT,
              SIG_IGN);
  std::signal(SIGTERM,
              SIG_IGN);
  std::signal(SIGUSR1,
              SIG_IGN);
  std::signal(SIGUSR2,
              SIG_IGN);

  umask(0022);

  pqrs::osx::process_info::enable_sudden_termination();

  pqrs::dispatcher::extra::initialize_shared_dispatcher(
      pqrs::osx::autorelease_pool::execute_with_autorelease_pool);

  logger::set_async_rotating_logger("virtual_hid_device_service_corehid",
                                    "/var/log/karabiner/virtual_hid_device_service_corehid.log",
                                    pqrs::spdlog::filesystem::log_directory_perms_0755);

  if (const auto version = pqrs::cf::bundle::get_short_version_string()) {
    logger::get_logger()->info("version {0}",
                               *version);
  }

  //
  // Create instances
  //

  std::unique_ptr<virtual_hid_device_service_server> server;

  //
  // Set signal handler
  //

  auto termination_handler = [&server] {
    server = nullptr;

    pqrs::dispatcher::extra::terminate_shared_dispatcher();
    exit(0);
  };

  {
    dispatch_source_t sigint_source = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,
                                                             SIGINT,
                                                             0,
                                                             dispatch_get_main_queue());
    dispatch_source_set_event_handler(sigint_source,
                                      ^{
                                        logger::get_logger()->debug("SIGINT");
                                        termination_handler();
                                      });
    dispatch_resume(sigint_source);
  }
  {
    dispatch_source_t sigterm_source = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,
                                                              SIGTERM,
                                                              0,
                                                              dispatch_get_main_queue());
    dispatch_source_set_event_handler(sigterm_source,
                                      ^{
                                        logger::get_logger()->debug("SIGTERM");
                                        termination_handler();
                                      });
    dispatch_resume(sigterm_source);
  }

  auto created_server = virtual_hid_device_service_server::make({
      .dispatcher = pqrs::dispatcher::extra::get_shared_dispatcher(),
  });
  if (!created_server) {
    logger::get_logger()->error("Could not create CoreHID service server: {0}",
                                virtual_hid_device_service_server::make_error_message(created_server.error()));
    pqrs::dispatcher::extra::terminate_shared_dispatcher();
    return EXIT_FAILURE;
  }
  server = std::move(*created_server);
  karabiner_corehid_monitor_accessibility_permission();

  //
  // Run
  //

  dispatch_main();

  return 0;
}
