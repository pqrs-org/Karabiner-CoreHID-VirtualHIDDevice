// Test double for the native framework. Compile the production Swift bridge against it.
import Foundation
import Synchronization

public enum HIDReportType: Sendable { case output, input }
public struct HIDReportID: Sendable { public let rawValue: UInt8 }
public enum HIDDeviceError: Error { case badArgument, messageTooLarge }
public protocol HIDVirtualDeviceDelegate: Sendable {
  func hidVirtualDevice(
    _ device: HIDVirtualDevice, receivedSetReportRequestOfType type: HIDReportType,
    id: HIDReportID?, data: Data) async throws
  func hidVirtualDevice(
    _ device: HIDVirtualDevice, receivedGetReportRequestOfType type: HIDReportType,
    id: HIDReportID?, maxSize: Int
  ) async throws -> Data
}

public enum Probe {
  private struct State {
    var live = 0
    weak var device: HIDVirtualDevice?
    var failCreation = false
    var pauseActivation = false
    var pauseDispatch = false
    var continuation: CheckedContinuation<Void, Never>?
  }
  private static let state = Mutex(State())
  public static var live: Int { state.withLock { $0.live } }
  public static var suspended: Bool { state.withLock { $0.continuation != nil } }
  public static func configure(failCreation: Bool = false, pauseActivation: Bool = false, pauseDispatch: Bool = false) {
    state.withLock {
      precondition($0.live == 0 && $0.continuation == nil)
      $0.failCreation = failCreation
      $0.pauseActivation = pauseActivation
      $0.pauseDispatch = pauseDispatch
    }
  }
  static func created() -> Bool {
    state.withLock {
      guard !$0.failCreation else { return false }
      $0.live += 1
      return true
    }
  }
  static func activated(_ device: HIDVirtualDevice) {
    state.withLock { $0.device = device }
  }
  public static func sendLEDRequest() -> Task<Void, Error> {
    let device = state.withLock { $0.device! }
    return Task { try await device.sendLEDRequest() }
  }
  static func destroyed() { state.withLock { $0.live -= 1 } }
  static func activate() async {
    if state.withLock({ $0.pauseActivation }) { await suspend() }
  }
  static func dispatch() async {
    if state.withLock({ $0.pauseDispatch }) { await suspend() }
  }
  private static func suspend() async {
    // Deliberately ignore cancellation, as a native call may do while suspended.
    await withCheckedContinuation { continuation in
      state.withLock {
        precondition($0.continuation == nil)
        $0.continuation = continuation
      }
    }
  }
  public static func resume() {
    let continuation = state.withLock {
      let previous = $0.continuation
      $0.continuation = nil
      return previous
    }
    continuation?.resume()
  }
}

public actor HIDVirtualDevice {
  public struct Properties {
    public init(
      descriptor: Data, vendorID: UInt32, productID: UInt32, product: String,
      manufacturer: String, serialNumber: String, locationID: UInt64,
      extraProperties: [String: AnyObject]
    ) {}
  }
  private var registered = false
  private var delegate: (any HIDVirtualDeviceDelegate)?
  public init?(properties: Properties) {
    guard Probe.created() else { return nil }
    registered = true
  }
  deinit { if registered { Probe.destroyed() } }
  public func activate(delegate: any HIDVirtualDeviceDelegate) async {
    self.delegate = delegate
    Probe.activated(self)
    await Probe.activate()
  }
  func sendLEDRequest() async throws {
    try await delegate!.hidVirtualDevice(
      self, receivedSetReportRequestOfType: .output,
      id: HIDReportID(rawValue: 5), data: Data([1]))
  }
  public func dispatchInputReport(data: Data, timestamp: SuspendingClock.Instant) async throws {
    await Probe.dispatch()
  }
}
