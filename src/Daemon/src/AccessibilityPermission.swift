// The SDK imports the read-only Accessibility prompt key as a mutable C global.
@preconcurrency import ApplicationServices
import Foundation
import OSLog
import SystemConfiguration

private let accessibilityLogger = Logger(
  subsystem: "org.pqrs.Karabiner-CoreHID-VirtualHIDDevice-Daemon", category: "Accessibility")

@_cdecl("karabiner_corehid_prompt_and_wait_for_accessibility_permission")
func karabinerCoreHIDPromptAndWaitForAccessibilityPermission() {
  let promptKey = kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String
  let options = [promptKey: true] as CFDictionary
  guard !AXIsProcessTrustedWithOptions(options), let executableURL = Bundle.main.executableURL else { return }

  // Keep the prompt's app alive while this user owns the console.
  while consoleUserID() == geteuid() {
    Thread.sleep(forTimeInterval: 1)
    if checkAccessibilityPermission(executableURL) == true {
      return
    }
  }
}

@_cdecl("karabiner_corehid_has_accessibility_permission")
func karabinerCoreHIDHasAccessibilityPermission() -> Bool {
  AXIsProcessTrusted()
}

@_cdecl("karabiner_corehid_monitor_accessibility_permission")
func karabinerCoreHIDMonitorAccessibilityPermission() {
  guard !AXIsProcessTrusted(),
    let executableURL = Bundle.main.executableURL,
    Bundle.main.bundleURL.pathExtension == "app"
  else {
    return
  }

  let bundleURL = Bundle.main.bundleURL
  DispatchQueue.global(qos: .utility).async {
    // Establish a fresh-process baseline before prompting. If it already has access,
    // restarting on that result could repeat on every launch.
    guard checkAccessibilityPermission(executableURL) != true else { return }
    monitorAccessibilityPermission(executableURL, bundleURL: bundleURL)
  }
}

private func checkAccessibilityPermission(_ executableURL: URL) -> Bool? {
  let process = Process()
  process.executableURL = executableURL
  process.arguments = ["--check-accessibility-permission"]

  do {
    try process.run()
    process.waitUntilExit()
    if process.terminationReason == .exit {
      switch process.terminationStatus {
      case EXIT_SUCCESS: return true
      case EXIT_FAILURE: return false
      default: break
      }
    }
    accessibilityLogger.error("Accessibility permission check exited with status \(process.terminationStatus).")
  } catch {
    accessibilityLogger.error("Could not launch the Accessibility permission check: \(error.localizedDescription, privacy: .public)")
  }
  return nil
}

private func monitorAccessibilityPermission(
  _ executableURL: URL,
  bundleURL: URL,
  previousConsoleUserID: uid_t? = nil,
  promptProcess: Process? = nil
) {
  if checkAccessibilityPermission(executableURL) == true {
    accessibilityLogger.info("Accessibility access granted. Restarting the daemon.")
    // Use the daemon's normal shutdown path and let launchd restart it.
    kill(getpid(), SIGTERM)
    return
  }

  let uid = consoleUserID()
  var process = uid == previousConsoleUserID ? promptProcess : nil
  if let uid {
    if let prompt = process, !prompt.isRunning,
      prompt.terminationReason != .exit || prompt.terminationStatus != EXIT_SUCCESS
    {
      accessibilityLogger.error("Could not open the daemon app as the console user. Exit status \(prompt.terminationStatus).")
      process = nil
    }
    if process == nil {
      process = requestConsoleUserAccessibility(bundleURL, uid: uid)
    }
  }

  DispatchQueue.global(qos: .utility).asyncAfter(deadline: .now() + .seconds(1)) { [process] in
    monitorAccessibilityPermission(executableURL, bundleURL: bundleURL, previousConsoleUserID: uid, promptProcess: process)
  }
}

private func consoleUserID() -> uid_t? {
  var uid: uid_t = 0
  guard let user = SCDynamicStoreCopyConsoleUser(nil, &uid, nil) as String?,
    uid != 0, user != "loginwindow"
  else {
    return nil
  }
  return uid
}

private func requestConsoleUserAccessibility(
  _ bundleURL: URL,
  uid: uid_t
) -> Process? {
  let userID = String(uid)

  let process = Process()
  process.executableURL = URL(fileURLWithPath: "/bin/launchctl")
  process.arguments = [
    "asuser", userID, "/usr/bin/sudo", "-n", "-u", "#\(userID)",
    "/usr/bin/open", "-g", "-n", bundleURL.path,
  ]

  do {
    try process.run()
    return process
  } catch {
    accessibilityLogger.error("Could not open the daemon app as the console user: \(error.localizedDescription, privacy: .public)")
  }
  return nil
}
