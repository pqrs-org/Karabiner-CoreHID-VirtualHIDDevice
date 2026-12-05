[![Build Status](https://github.com/pqrs-org/Karabiner-CoreHID-VirtualHIDDevice/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/pqrs-org/Karabiner-CoreHID-VirtualHIDDevice/actions/workflows/ci.yml?query=branch%3Amain)
[![License](https://img.shields.io/badge/license-Public%20Domain-blue.svg)](LICENSE.md)

# Karabiner-CoreHID-VirtualHIDDevice

Karabiner-CoreHID-VirtualHIDDevice provides a virtual keyboard and mouse on macOS using CoreHID.

## Supported systems

Apple Silicon Macs running one of the following macOS versions.

- macOS 27 Golden Gate
- macOS 26 Tahoe
- macOS 15 Sequoia

## Usage

Extract `Karabiner-CoreHID-VirtualHIDDevice-Daemon.app` from the release ZIP in `dist/`, embed it in your application with its existing signature, and register it as a LaunchDaemon.
Render the [LaunchDaemon plist template](files/LaunchDaemons/org.pqrs.Karabiner-CoreHID-VirtualHIDDevice-Daemon.plist.template) using the daemon's installation path.
See the [SMAppService example Makefile](examples/SMAppServiceExample/Makefile) for an example of generating the LaunchDaemon plist, embedding the daemon, and registering it with SMAppService.

Use the [C++ client API](include/pqrs/karabiner/virtual_hid_device_service/corehid.hpp) from a process running as root to initialize virtual devices and send keyboard and mouse input.

### Try the standalone examples

Use the SMAppService example to install and start the daemon, then use the example client to test virtual keyboard and mouse input.

1.  From the repository root, install the [SMAppService example](examples/SMAppServiceExample) as your logged-in user.
    This installs the sample app in `/Applications` and registers the daemon from the matching ZIP in `dist/`.

    ```shell
    make -C examples/SMAppServiceExample install
    ```

2.  Review the service status printed by the installer.
    If the service reports `requiresApproval`, approve the background item in **System Settings > General > Login Items & Extensions**.
    Open `Karabiner-CoreHID-VirtualHIDDevice-SMAppServiceExample.app` in Finder to access **Register**, **Status**, and **Unregister**.

3.  When prompted, grant the daemon access in **System Settings > Privacy & Security > Device Control and Data Access**.

4.  Build the [example client](examples/virtual-hid-device-service-client/src/main.cpp).

    ```shell
    cd examples/virtual-hid-device-service-client
    make
    ```

    Run `make run` from the same directory and switch to a test window as the virtual devices initialize.
    The client sends sample keystrokes and pointer movement once the devices are ready.

### Uninstall the standalone example

Run the following from the repository root as your logged-in user. It unregisters the LaunchDaemon before removing the sample app.

```shell
make -C examples/SMAppServiceExample uninstall
```

## Build from source

### System requirements

- macOS 26+
- Xcode 26+
- Command Line Tools for Xcode
- [XcodeGen](https://github.com/yonaskolb/XcodeGen)

### Prepare for Developer ID signing

Use the explicit App ID `org.pqrs.Karabiner-CoreHID-VirtualHIDDevice-Daemon` for the CoreHID daemon.
Its Developer ID provisioning profile must authorize `com.apple.developer.hid.virtual.device` for the daemon's app bundle.
[Apple entitlement reference](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.developer.hid.virtual.device)

1.  Register the explicit App ID in **Certificates, Identifiers & Profiles**.
    If the entitlement is listed under **Capability Requests**, request it there.
    Once approved, enable it for the App ID.
    [Apple's capability request instructions](https://developer.apple.com/help/account/capabilities/capability-requests)
2.  Create a **Developer ID** provisioning profile for that App ID and select the **Developer ID Application** certificate used to sign the daemon.
    Set **Name** to `Developer ID Karabiner-CoreHID-VirtualHIDDevice`.
    [Apple's manual provisioning instructions](https://developer.apple.com/help/account/reference/provisioning-with-managed-capabilities/)
3.  Check the downloaded profile.
    Under `Entitlements`, `com.apple.developer.hid.virtual.device` must be `true`, and `com.apple.application-identifier` must match the App ID with its prefix.

    ```shell
    security cms -D -i Developer_ID_Karabiner-CoreHID-VirtualHIDDevice.provisionprofile | plutil -p -
    ```

The daemon target and `src/Daemon/entitlements.plist` are configured for this App ID.
If you use your own signing team, set `com.apple.application-identifier` in `src/Daemon/entitlements.plist` to the full application identifier from your profile.
Replace `src/Daemon/Developer_ID_KarabinerVirtualHIDDeviceDaemon.provisionprofile` with that profile.

### Set the signing identity

Find the SHA-1 hash of the Developer ID Application identity that matches the provisioning profile.

```shell
security find-identity -p codesigning -v | grep 'Developer ID Application'
```

Set `PQRS_ORG_CODE_SIGN_IDENTITY` to that hash.

```shell
export PQRS_ORG_CODE_SIGN_IDENTITY='YOUR_CERTIFICATE_SHA1'
```

### Set up notarization credentials

Create an app-specific password for your Apple Account at <https://account.apple.com>, following [Apple's instructions](https://support.apple.com/en-us/102654).

Store your notarization credentials using the keychain profile name `pqrs.org notarization`, which is used by the Makefile.
Replace the email address and team ID below with your own:

```shell
xcrun notarytool store-credentials "pqrs.org notarization" \
    --apple-id "you@example.com" \
    --team-id "YOUR_TEAM_ID"
```

Enter the app-specific password when prompted.

### Build the notarized release ZIP

```shell
make notarized-app
```

This builds, signs, and notarizes the daemon and writes `dist/Karabiner-CoreHID-VirtualHIDDevice-X.X.X.zip`.
[Apple's notarization workflow](https://developer.apple.com/documentation/security/customizing-the-notarization-workflow)

To verify the stapled ticket, run:

```shell
make check-staple
```

## Design

Creating virtual devices with CoreHID requires the restricted `com.apple.developer.hid.virtual.device` entitlement.
A Developer ID build needs a provisioning profile that authorizes the entitlement for its signing identity.
If Karabiner-Elements created the devices directly, developers would need that authorization to use virtual input in their own builds.

A separate daemon holds the entitlement and creates the virtual devices.
Developers can modify, build, and sign Karabiner-Elements with their own identity and use the prebuilt daemon with its original signature.

The C++ client communicates with the daemon over XPC to create devices and send HID input reports.
Only root processes can send requests because a client can generate keyboard and mouse input through the virtual devices.

The client and daemon must support the same XPC protocol version.
See [protocol.hpp](include/pqrs/karabiner/virtual_hid_device_service/corehid/protocol.hpp) for the message format.

## Refreshing vendored dependencies

Run the following command from the repository root.

```shell
make -C vendor update
```
