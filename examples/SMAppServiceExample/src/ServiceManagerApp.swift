import ServiceManagement
import SwiftUI

struct ServiceManagerApp: App {
  var body: some Scene {
    Window("CoreHID Virtual HID Device", id: "service-manager") {
      ServiceManagerView()
    }
    .windowResizability(.contentSize)
  }
}

private struct ServiceManagerView: View {
  @State private var status = DaemonService.status
  @State private var errorMessage: String?
  @State private var isPerformingAction = false

  var body: some View {
    VStack(alignment: .leading, spacing: 16) {
      LabeledContent("LaunchDaemon", value: statusLabel)

      if status == .requiresApproval {
        Text("Allow the background item in System Settings → General → Login Items & Extensions.")
          .foregroundStyle(.secondary)
      }

      if let errorMessage {
        Text(errorMessage)
          .foregroundStyle(.red)
          .textSelection(.enabled)
      }

      HStack {
        Button("Unregister") {
          perform { try await DaemonService.unregister() }
        }

        Spacer()

        Button("Status") {
          status = DaemonService.status
        }
        .keyboardShortcut("r", modifiers: .command)

        Button("Register") {
          perform { try await DaemonService.register() }
        }
      }
      .disabled(isPerformingAction)
    }
    .padding(20)
    .frame(width: 420)
  }

  private var statusLabel: String {
    switch status {
    case .notRegistered: "Not Registered"
    case .enabled: "Enabled"
    case .requiresApproval: "Approval Required"
    case .notFound: "Not Found"
    @unknown default: "Unknown"
    }
  }

  private func perform(_ action: @escaping @MainActor () async throws -> Void) {
    guard !isPerformingAction else { return }

    isPerformingAction = true
    errorMessage = nil

    Task {
      do {
        try await action()
      } catch {
        errorMessage = error.localizedDescription
      }

      status = DaemonService.status
      isPerformingAction = false
    }
  }
}
