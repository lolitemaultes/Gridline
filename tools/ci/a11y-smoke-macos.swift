// Gridline - K-475 A7c: the screen-reader bridge on macOS, read and driven through the Accessibility API (AXUIElement,
// what VoiceOver uses), in CI. Starts gridline-app (shown) with an isolated config folder, then:
//  * finds its window and, under it, the transport's "Play / pause" button (AXButton), and presses it (AXPress);
//  * finds the master volume ("Volume", an AXSlider), reads 0.8, sets 1.0 and reads 1.0 back, then AXIncrement and
//    AXDecrement step it (the bridge's Increment / Decrement actions, end to end);
//  * moves keyboard focus to the Metronome (AXFocused) and reads it back as the app's focused element;
//  * quits the app through its live dev input (quit discard).
// The process that runs this needs the Accessibility permission (System Settings > Privacy & Security >
// Accessibility); without it every AX call fails and the script says so.
//   swift tools/ci/a11y-smoke-macos.swift <gridline-app> <song> <work dir>
// When there is no window it says why: whether the app still runs, its exit code, its output and its log.
// Exit code 0 when every check passed. Unverified until it has run on a GitHub runner (continue-on-error there).
import ApplicationServices
import Foundation

let args = CommandLine.arguments
guard args.count >= 4 else {
  print("usage: a11y-smoke-macos.swift <gridline-app> <song> <work dir>")
  exit(2)
}
let app = args[1], song = args[2], work = args[3]
var failures = 0
func check(_ cond: Bool, _ msg: String) {
  print((cond ? "ok - " : "FAIL: ") + msg)
  if !cond { failures += 1 }
}

let fm = FileManager.default
try? fm.removeItem(atPath: work)
try! fm.createDirectory(atPath: work + "/cfg/gridline", withIntermediateDirectories: true)
try! "{\"format\": \"gridline-settings\", \"values\": {\"ui.layoutChosen\": true, \"ui.layout\": \"studio\"}}\n"
  .write(toFile: work + "/cfg/gridline/settings.json", atomically: true, encoding: .utf8)
try! fm.copyItem(atPath: song, toPath: work + "/song.gridline.json")
let live = work + "/live.txt"

check(AXIsProcessTrusted(), "this process may use the Accessibility API (AXIsProcessTrusted)")

let proc = Process()
proc.executableURL = URL(fileURLWithPath: app)
proc.arguments = [work + "/song.gridline.json", "--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--layout", "studio",
                  "--dev-input-live", live]
var env = ProcessInfo.processInfo.environment
env["GRIDLINE_CONFIG_HOME"] = work + "/cfg"
env["SDL_AUDIODRIVER"] = "dummy"
env["GRIDLINE_NO_PLUGIN_SCAN"] = "1"
env["GRIDLINE_HIDE_PLUGINS"] = "all"
proc.environment = env
// (files, not pipes: a full pipe would stop the app)
fm.createFile(atPath: work + "/out.txt", contents: nil)
fm.createFile(atPath: work + "/err.txt", contents: nil)
proc.standardOutput = FileHandle(forWritingAtPath: work + "/out.txt")
proc.standardError = FileHandle(forWritingAtPath: work + "/err.txt")
try! proc.run()

// Why there is nothing to read.
func explain() {
  if proc.isRunning {
    print("  the app still runs (process \(proc.processIdentifier))")
  } else {
    print("  the app has ended, \(proc.terminationReason == .uncaughtSignal ? "signal" : "exit code") \(proc.terminationStatus)")
  }
  var files = [work + "/out.txt", work + "/err.txt"]
  if let all = fm.enumerator(atPath: work + "/cfg") {
    for case let f as String in all where f.hasSuffix(".log") { files.append(work + "/cfg/" + f) }
  }
  for f in files {
    print("  --- \(f)")
    let data = fm.contents(atPath: f) ?? Data()
    for l in String(decoding: data, as: UTF8.self).split(separator: "\n").suffix(60) { print("    \(l)") }
  }
}

func attr(_ e: AXUIElement, _ name: String) -> AnyObject? {
  var v: AnyObject?
  return AXUIElementCopyAttributeValue(e, name as CFString, &v) == .success ? v : nil
}
func label(_ e: AXUIElement) -> String {
  for a in [kAXTitleAttribute, kAXDescriptionAttribute] {
    if let s = attr(e, a as String) as? String, !s.isEmpty { return s }
  }
  return ""
}
func find(_ root: AXUIElement, _ name: String, _ role: String?, budget: Int = 20000) -> AXUIElement? {
  var todo = [root], seen = 0
  while !todo.isEmpty && seen < budget {
    let e = todo.removeFirst()
    seen += 1
    if label(e) == name && (role == nil || (attr(e, kAXRoleAttribute as String) as? String) == role) { return e }
    if let kids = attr(e, kAXChildrenAttribute as String) as? [AXUIElement] { todo.append(contentsOf: kids) }
  }
  return nil
}
func waitFind(_ root: AXUIElement, _ name: String, _ role: String?, _ seconds: Double) -> AXUIElement? {
  let end = Date().addingTimeInterval(seconds)
  while Date() < end {
    if let e = find(root, name, role) { return e }
    Thread.sleep(forTimeInterval: 0.5)
  }
  return nil
}

let axApp = AXUIElementCreateApplication(proc.processIdentifier)
var window: AXUIElement?
let end = Date().addingTimeInterval(120)
while window == nil && Date() < end && proc.isRunning {
  if let wins = attr(axApp, kAXWindowsAttribute as String) as? [AXUIElement], let w = wins.first { window = w }
  else { Thread.sleep(forTimeInterval: 0.5) }
}
check(window != nil, "the app's window")
if window == nil {
  if !AXIsProcessTrusted() { print("  this process may not use the Accessibility API: nothing can be read, whatever the app does") }
  explain()
}
if let win = window {
  if let play = waitFind(win, "Play / pause", kAXButtonRole as String, 60) {
    check(true, "the transport's Play / pause button (AXButton)")
    check(AXUIElementPerformAction(play, kAXPressAction as CFString) == .success, "pressed (AXPress)")
  } else {
    check(false, "the transport's Play / pause button (AXButton)")
    explain()
  }
  if let vol = waitFind(win, "Volume", kAXSliderRole as String, 30) {
    let v0 = (attr(vol, kAXValueAttribute as String) as? NSNumber)?.doubleValue ?? -1
    check(abs(v0 - 0.8) < 1e-6, "the master volume reads 0.8 (\(v0))")
    let set = AXUIElementSetAttributeValue(vol, kAXValueAttribute as CFString, NSNumber(value: 1.0))
    var v1 = -1.0
    let until = Date().addingTimeInterval(10)
    while Date() < until {
      v1 = (attr(vol, kAXValueAttribute as String) as? NSNumber)?.doubleValue ?? -1
      if abs(v1 - 1.0) < 1e-6 { break }
      Thread.sleep(forTimeInterval: 0.3)
    }
    check(set == .success && abs(v1 - 1.0) < 1e-6, "set to 1.0 and read back (\(v1))")
    // Increment and Decrement end to end (AXIncrement / AXDecrement: the bridge's Increment / Decrement actions)
    let inc = AXUIElementPerformAction(vol, kAXIncrementAction as CFString)
    var v2 = v1
    let until2 = Date().addingTimeInterval(10)
    while Date() < until2 {
      v2 = (attr(vol, kAXValueAttribute as String) as? NSNumber)?.doubleValue ?? -1
      if v2 > v1 + 1e-9 { break }
      Thread.sleep(forTimeInterval: 0.3)
    }
    check(inc == .success && v2 > v1, "AXIncrement steps it up (\(v1) to \(v2))")
    let dec = AXUIElementPerformAction(vol, kAXDecrementAction as CFString)
    var v3 = v2
    let until3 = Date().addingTimeInterval(10)
    while Date() < until3 {
      v3 = (attr(vol, kAXValueAttribute as String) as? NSNumber)?.doubleValue ?? -1
      if v3 < v2 - 1e-9 { break }
      Thread.sleep(forTimeInterval: 0.3)
    }
    check(dec == .success && v3 < v2, "AXDecrement steps it down (\(v2) to \(v3))")
  } else {
    check(false, "the master volume (AXSlider named Volume)")
  }
  if let met = waitFind(win, "Metronome", nil, 30) {
    AXUIElementSetAttributeValue(met, kAXFocusedAttribute as CFString, kCFBooleanTrue)
    var name = ""
    let until = Date().addingTimeInterval(10)
    while Date() < until {
      if let f = attr(axApp, kAXFocusedUIElementAttribute as String) { name = label(f as! AXUIElement) }
      if name == "Metronome" { break }
      Thread.sleep(forTimeInterval: 0.3)
    }
    check(name == "Metronome", "keyboard focus moved to the Metronome (\(name))")
  } else {
    check(false, "the Metronome")
  }
}
try? "0 quit discard\n".write(toFile: live, atomically: true, encoding: .utf8)
let quitBy = Date().addingTimeInterval(30)
while proc.isRunning && Date() < quitBy { Thread.sleep(forTimeInterval: 0.5) }
if proc.isRunning {
  proc.terminate()
  check(false, "the app quit (it had to be stopped)")
}
if failures > 0 {
  print("FAILED: \(failures)")
  exit(1)
}
print("all passed")
