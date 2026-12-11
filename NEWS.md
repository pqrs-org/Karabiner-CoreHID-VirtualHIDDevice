# Changelog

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
