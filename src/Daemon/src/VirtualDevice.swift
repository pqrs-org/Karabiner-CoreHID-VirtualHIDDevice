import CoreHID
import Foundation
import OSLog
import Synchronization

private struct InputReport: Sendable {
  let data: Data
  let timestamp: SuspendingClock.Instant
}

private enum DeviceStatus: Int32 {
  case starting = 0
  case ready = 1
  case failed = 2
}

private final class DeviceState: Sendable {
  let status = Mutex(DeviceStatus.starting)
}

private enum ReportError: Error {
  case unsupported
  case invalidSize
}

private enum KeyboardLEDReportID: UInt8 {
  case output = 5
  case input = 6
}

private actor ReportDelegate: HIDVirtualDeviceDelegate {
  private let isKeyboard: Bool
  private var lastSentLEDState: UInt8 = 0
  private var ledReportTask: Task<Void, Error>?
  private var stopping = false

  init(isKeyboard: Bool) {
    self.isKeyboard = isKeyboard
  }

  func hidVirtualDevice(
    _ device: HIDVirtualDevice,
    receivedSetReportRequestOfType type: HIDReportType,
    id: HIDReportID?,
    data: Data
  ) async throws {
    guard !stopping else { throw CancellationError() }
    guard isKeyboard, type == .output, id?.rawValue == KeyboardLEDReportID.output.rawValue else {
      throw ReportError.unsupported
    }

    // Accept the LED payload with or without its report ID prefix.
    let bytes = Array(data)
    let state: UInt8
    switch bytes.count {
    case 1:
      state = bytes[0]
    case 2 where bytes[0] == KeyboardLEDReportID.output.rawValue:
      state = bytes[1]
    default:
      throw ReportError.invalidSize
    }

    // The actor can receive another request while a dispatch is suspended.
    let previous = ledReportTask
    let task = Task {
      if let previous {
        _ = await previous.result
      }

      guard !stopping else { throw CancellationError() }
      guard state != lastSentLEDState else { return }
      // The existing client observes the LED state through the LED input report.
      try await device.dispatchInputReport(data: Data([KeyboardLEDReportID.input.rawValue, state]), timestamp: .now)
      lastSentLEDState = state
    }
    ledReportTask = task
    try await task.value
  }

  // Reject new LED requests, skip queued sends and wait for an in-flight send.
  // The tail task also waits for every earlier task in the serial chain.
  func stop() async {
    stopping = true
    if let task = ledReportTask {
      _ = await task.result
    }
    ledReportTask = nil
  }

  func hidVirtualDevice(
    _ device: HIDVirtualDevice,
    receivedGetReportRequestOfType type: HIDReportType,
    id: HIDReportID?,
    maxSize: Int
  ) async throws -> Data {
    throw ReportError.unsupported
  }
}

private final class VirtualDevice {
  // Per device, leave room for bursts from high-rate input devices.
  // This limits reports awaiting CoreHID dispatch. The XPC transport and its dispatcher queue have separate buffering.
  private static let reportQueueCapacity = 16384
  private static let logger = Logger(
    subsystem: "org.pqrs.Karabiner-CoreHID-VirtualHIDDevice-Daemon", category: "CoreHID")

  private let state = DeviceState()
  private let reports: AsyncStream<InputReport>.Continuation
  private let worker: Task<Void, Never>

  init(parameters: virtual_device_parameters) {
    // Copy the values borrowed from C++ before starting the detached task.
    let descriptor = Data(bytes: parameters.descriptor, count: parameters.descriptor_size)
    let vendorID = parameters.vendor_id
    let productID = parameters.product_id
    let countryCode = parameters.country_code
    let product = String(cString: parameters.product)
    let serialNumber = String(cString: parameters.serial_number)
    let isKeyboard = parameters.is_keyboard

    let (stream, continuation) = AsyncStream.makeStream(
      of: InputReport.self, bufferingPolicy: .bufferingOldest(Self.reportQueueCapacity))
    reports = continuation
    worker = Task.detached { [state] in
      defer { continuation.finish() }
      await Self.run(
        descriptor: descriptor, vendorID: vendorID, productID: productID,
        countryCode: countryCode, product: product, serialNumber: serialNumber,
        isKeyboard: isKeyboard, state: state, stream: stream)
    }
  }

  // This scope owns the native device and delegate. It returns only after
  // application-owned report tasks have stopped and those references are released.
  private static func run(
    descriptor: Data, vendorID: UInt32, productID: UInt32, countryCode: UInt32,
    product: String, serialNumber: String, isKeyboard: Bool,
    state: DeviceState, stream: AsyncStream<InputReport>
  ) async {
    guard !Task.isCancelled else { return }
    var extraProperties: [String: AnyObject] = ["HIDDefaultBehavior": NSNumber(value: true)]
    if isKeyboard {
      extraProperties["CountryCode"] = NSNumber(value: countryCode)
      extraProperties["AppleVendorSupported"] = NSNumber(value: true)
    }
    let properties = HIDVirtualDevice.Properties(
      descriptor: descriptor, vendorID: vendorID, productID: productID, product: product,
      manufacturer: "pqrs.org", serialNumber: serialNumber, locationID: 0,
      extraProperties: extraProperties)

    guard let device = HIDVirtualDevice(properties: properties) else {
      logger.error("Could not create \(product, privacy: .public)")
      state.status.withLock { $0 = .failed }
      return
    }
    let delegate = ReportDelegate(isKeyboard: isKeyboard)
    await device.activate(delegate: delegate)
    if !Task.isCancelled {
      state.status.withLock { $0 = .ready }
      // One consumer per device preserves the order of input reports.
      for await report in stream {
        guard !Task.isCancelled else { break }
        do {
          try await device.dispatchInputReport(data: report.data, timestamp: report.timestamp)
        } catch {
          guard !Task.isCancelled else { break }
          logger.error("Could not send a report for \(product, privacy: .public): \(error)")
          if let reportError = error as? HIDDeviceError,
            reportError == .badArgument || reportError == .messageTooLarge
          {
            continue
          }
          state.status.withLock { $0 = .failed }
          break
        }
      }
    }
    // Cancellation during activation must also drain pending delegate work.
    await delegate.stop()
    withExtendedLifetime(device) {}
  }

  deinit {
    worker.cancel()
    reports.finish()
    let worker = worker
    let completed = DispatchSemaphore(value: 0)
    // C++ releases devices on its dispatcher thread, not on Swift's cooperative
    // executor. Keep this closure independent of self while that thread waits.
    Task.detached {
      await worker.value
      completed.signal()
    }
    completed.wait()
  }

  var status: Int32 {
    state.status.withLock { $0.rawValue }
  }

  func postReport(_ data: Data) -> Bool {
    if case .dropped = reports.yield(InputReport(data: data, timestamp: .now)) {
      // Stop dispatching queued input. The caller tears down the devices and connection.
      worker.cancel()
      reports.finish()
      return false
    }
    return true
  }
}

@_cdecl("karabiner_corehid_create")
func karabinerCoreHIDCreate(_ parameters: UnsafePointer<virtual_device_parameters>) -> UnsafeMutableRawPointer {
  let device = VirtualDevice(parameters: parameters.pointee)
  return Unmanaged.passRetained(device).toOpaque()
}

@_cdecl("karabiner_corehid_release")
func karabinerCoreHIDRelease(_ device: UnsafeMutableRawPointer) {
  Unmanaged<VirtualDevice>.fromOpaque(device).release()
}

@_cdecl("karabiner_corehid_status")
func karabinerCoreHIDStatus(_ device: UnsafeMutableRawPointer) -> Int32 {
  Unmanaged<VirtualDevice>.fromOpaque(device).takeUnretainedValue().status
}

@_cdecl("karabiner_corehid_post_report")
func karabinerCoreHIDPostReport(
  _ device: UnsafeMutableRawPointer,
  _ report: UnsafePointer<UInt8>,
  _ size: Int
) -> Bool {
  Unmanaged<VirtualDevice>.fromOpaque(device).takeUnretainedValue().postReport(
    Data(bytes: report, count: size))
}
