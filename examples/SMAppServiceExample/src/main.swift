import Foundation

enum Subcommand: String, CaseIterable {
  case register
  case unregister
  case status
}

func printUsage() {
  print("Usage: SMAppServiceExample [\(Subcommand.allCases.map(\.rawValue).joined(separator: "|"))]")
}

if let argument = CommandLine.arguments.dropFirst().first {
  if argument == "--help" || argument == "-h" {
    printUsage()
    exit(0)
  }

  guard let subcommand = Subcommand(rawValue: argument) else {
    print("Unknown subcommand \(argument)")
    printUsage()
    exit(1)
  }

  do {
    switch subcommand {
    case .register:
      try await DaemonService.register()
      print("Registered the CoreHID LaunchDaemon.")
    case .unregister:
      try await DaemonService.unregister()
      print("Unregistered the CoreHID LaunchDaemon.")
    case .status:
      print(DaemonService.statusLine)
    }
    exit(0)
  } catch {
    print("Unable to \(subcommand.rawValue): \(error.localizedDescription)")
    exit(1)
  }
} else {
  ServiceManagerApp.main()
}
