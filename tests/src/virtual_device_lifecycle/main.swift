import CoreHID
import Foundation

func require(_ condition: @autoclosure () -> Bool, _ message: String) {
  guard condition() else {
    fputs("FAILED: \(message)\n", stderr)
    exit(1)
  }
}

func waitUntil(_ message: String, _ condition: () -> Bool) {
  let deadline = ContinuousClock.now.advanced(by: .seconds(5))
  while !condition() {
    require(ContinuousClock.now < deadline, message)
    Thread.sleep(forTimeInterval: 0.001)
  }
}

// Opaque C ownership is transferred to one native thread for release.
final class Owner: @unchecked Sendable {
  let pointer: UnsafeMutableRawPointer
  init() {
    pointer = [UInt8(0)].withUnsafeBufferPointer { bytes in
      "lifecycle-test".withCString { name in
        var parameters = virtual_device_parameters(
          descriptor: bytes.baseAddress!, descriptor_size: bytes.count,
          vendor_id: 1, product_id: 2, country_code: 0,
          product: name, serial_number: name, is_keyboard: true)
        return karabinerCoreHIDCreate(&parameters)
      }
    }
  }
}

func releaseWhileSuspended(_ owner: Owner, nativeCallback: Task<Void, Error>? = nil) {
  let started = DispatchSemaphore(value: 0)
  let completed = DispatchSemaphore(value: 0)
  Thread.detachNewThread {
    started.signal()
    karabinerCoreHIDRelease(owner.pointer)
    completed.signal()
  }
  require(started.wait(timeout: .now() + 5) == .success, "release thread started")
  require(
    completed.wait(timeout: .now() + 0.1) == .timedOut,
    "release must wait for suspended native work")
  require(Probe.live == 1, "native device stays alive during dispatch/activation")
  Probe.resume()
  if let nativeCallback {
    let callbackCompleted = DispatchSemaphore(value: 0)
    Task.detached {
      _ = await nativeCallback.result
      callbackCompleted.signal()
    }
    require(callbackCompleted.wait(timeout: .now() + 5) == .success, "native callback completed")
  }
  require(completed.wait(timeout: .now() + 5) == .success, "release completes after native work")
  require(Probe.live == 0, "native device must be destroyed before release returns")
}

Probe.configure()
let idle = Owner()
waitUntil("idle device ready") { karabinerCoreHIDStatus(idle.pointer) == 1 }
karabinerCoreHIDRelease(idle.pointer)
require(Probe.live == 0, "idle device destroyed synchronously")

Probe.configure(pauseDispatch: true)
let sending = Owner()
waitUntil("sending device ready") { karabinerCoreHIDStatus(sending.pointer) == 1 }
let posted = [UInt8(1)].withUnsafeBufferPointer {
  karabinerCoreHIDPostReport(sending.pointer, $0.baseAddress!, $0.count)
}
require(posted, "input report accepted")
waitUntil("input report suspended") { Probe.suspended }
releaseWhileSuspended(sending)

Probe.configure(pauseDispatch: true)
let led = Owner()
waitUntil("LED device ready") { karabinerCoreHIDStatus(led.pointer) == 1 }
let nativeCallback = Probe.sendLEDRequest()
waitUntil("LED report suspended") { Probe.suspended }
releaseWhileSuspended(led, nativeCallback: nativeCallback)

Probe.configure(pauseActivation: true)
let activating = Owner()
waitUntil("activation suspended") { Probe.suspended }
releaseWhileSuspended(activating)

Probe.configure(failCreation: true)
let failed = Owner()
waitUntil("device creation failed") { karabinerCoreHIDStatus(failed.pointer) == 2 }
karabinerCoreHIDRelease(failed.pointer)
require(Probe.live == 0, "failed device release completes")

Probe.configure()
for _ in 0..<100 {
  let early = Owner()
  karabinerCoreHIDRelease(early.pointer)
  require(Probe.live == 0, "immediate release leaves no native device")
}
print("Swift virtual device lifecycle tests passed")
