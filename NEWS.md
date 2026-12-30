# Changelog

## Karabiner-CoreHID-VirtualHIDDevice 3.0.0

- 📅 Release date
    - Dec 30, 2026
- ⚠️ Breaking changes
    - C++ clients now use `client::make(make_parameters)` with a dispatcher and handlers to connect automatically and return creation errors through `std::expected`. Removed the public constructor, `connect()`, `async_start()`, and `async_stop()`.
    - C++ clients must now be destroyed outside their notification handlers.
- ⚡️ Improvements
    - Virtual device cleanup now waits for pending work to finish before releasing or replacing devices.
    - Updated dependent vendor code:
        - pqrs::osx::xpc v13.1.0
        - pqrs::spdlog v7.0.0

## Karabiner-CoreHID-VirtualHIDDevice 2.2.0

- 📅 Release date
    - Dec 25, 2026
- ⚡️ Improvements
    - Improved client and daemon connection handling and shutdown reliability.
    - Updated dependent vendor code:
        - pqrs::dispatcher v4.2.0
        - pqrs::osx::xpc v13.0.0

## Karabiner-CoreHID-VirtualHIDDevice 2.1.0

- 📅 Release date
    - Dec 19, 2026
- ⚡️ Improvements
    - Made C++ client and daemon cleanup more robust by explicitly releasing subscriptions and transports before destroying the members they may access.
    - Replaced XcodeGen and CMake projects with `.xcproj` projects for the daemon, examples, and tests.
    - Updated dependent vendor code:
        - pqrs::dispatcher v4.1.0
        - pqrs::osx::xpc v12.2.0
        - pqrs::signal_slot v2.0.1
        - pqrs::spdlog v6.0.0

## Karabiner-CoreHID-VirtualHIDDevice 2.0.0

- 📅 Release date
    - Dec 11, 2026
- ⚠️ Breaking changes
    - The C++ client now registers callbacks through `client::connect(handlers)`.
      Callbacks remain registered while the returned connection is held.
- ⚡️ Improvements
    - Improved XPC session handling so queued operations for a closed session cannot be delivered to a replacement session.
    - Added limits on queued XPC messages and requests. If a peer exceeds a queue limit, its session is closed so the client can reconnect.
    - Updated dependent vendor code
        - pqrs::hid v3.6.0
        - pqrs::json v2.0.0
        - pqrs::osx::xpc v10.0.0
        - pqrs::signal_slot v1.0.0
        - pqrs::spdlog v5.0.0

## Karabiner-CoreHID-VirtualHIDDevice 1.0.0

- 📅 Release date
    - Nov 28, 2026
- ✨ New Features
    - Initial release.
