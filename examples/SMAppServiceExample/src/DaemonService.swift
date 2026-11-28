import Foundation
import ServiceManagement

@MainActor
enum DaemonService {
  private static let service = SMAppService.daemon(
    plistName: "org.pqrs.Karabiner-CoreHID-VirtualHIDDevice-Daemon.plist")

  static var status: SMAppService.Status { service.status }

  static var statusLine: String {
    let value: String
    switch status {
    case .notRegistered: value = "notRegistered"
    case .enabled: value = "enabled"
    case .requiresApproval: value = "requiresApproval"
    case .notFound: value = "notFound"
    @unknown default: value = "unknown"
    }
    return "\(service) \(value)"
  }

  static func register() async throws {
    guard geteuid() != 0 else {
      throw RegistrationError.loggedInUserRequired
    }

    // Clear a stale registration after the background task database is reset.
    if status == .notFound {
      try? await unregister()
    }

    do {
      try service.register()
    } catch {
      let currentStatus = status
      guard currentStatus == .enabled || currentStatus == .requiresApproval else {
        throw error
      }
    }
  }

  static func unregister() async throws {
    do {
      // Wait for the old daemon to exit before returning to the installer.
      try await service.unregister()
    } catch {
      let currentStatus = status
      guard currentStatus == .notRegistered || currentStatus == .notFound else {
        throw error
      }
    }
  }

  private enum RegistrationError: LocalizedError {
    case loggedInUserRequired

    var errorDescription: String? {
      "Register from your logged-in user account."
    }
  }
}
