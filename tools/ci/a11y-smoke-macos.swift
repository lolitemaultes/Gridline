// Gridline - K-475 A7c: the screen-reader bridge on macOS, read and driven through the Accessibility API (AXUIElement,
// what VoiceOver uses), in CI. Starts gridline-app (shown) with an isolated config folder, then:
//  * finds its window and, under it, the transport's "Play / pause" button (AXButton), and presses it (AXPress);
//  * finds the master volume ("Volume", an AXSlider), reads 80 %, sets 1.0 and reads 100 % back, then AXIncrement and
//    AXDecrement step it (the bridge's Increment / Decrement actions, end to end). Its AXValue is the text as shown
//    ("80%"), what VoiceOver says: AccessKit gives a node's text where it has one, and the number only where not;
//  * brings the app to the front, moves keyboard focus to the Metronome (AXFocused), and reads it back twice: from the
//    Metronome itself and as the app's focused element (what VoiceOver follows);
//  * quits the app through its live dev input (quit discard).
// The process that runs this needs the Accessibility permission (System Settings > Privacy & Security >
// Accessibility); without it every AX call fails and the script says so.
//   swift tools/ci/a11y-smoke-macos.swift <gridline-app> <song> <work dir>
// When there is no window it says why: whether the app still runs, its exit code, its output and its log. A failed check
// says what the API gave: the raw value, its type and the error code.
// Exit code 0 when every check passed. Unverified until it has run on a GitHub runner (continue-on-error there).
import AppKit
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
// What the API gives for one attribute, for a failed check: the error code, the raw value and its type.
func raw(_ e: AXUIElement, _ name: String) -> String {
  var v: AnyObject?
  let err = AXUIElementCopyAttributeValue(e, name as CFString, &v)
  guard let x = v else { return "\(name): nothing, AXError \(err.rawValue)" }
  return "\(name): \"\(x)\", type \(type(of: x)), AXError \(err.rawValue)"
}
func detail(_ e: AXUIElement, _ names: [String]) {
  for n in names { print("  " + raw(e, n)) }
}
func settable(_ e: AXUIElement, _ name: String) -> String {
  var can = DarwinBoolean(false)
  let err = AXUIElementIsAttributeSettable(e, name as CFString, &can)
  return "\(name) can be set: \(can.boolValue), AXError \(err.rawValue)"
}
// A slider's value as a part of 1: its text as shown ("80%"), or the number where the API gives one. nil: neither.
func level(_ e: AXUIElement) -> Double? {
  let v = attr(e, kAXValueAttribute as String)
  if let s = v as? String {
    guard s.hasSuffix("%") else { return nil }
    guard let n = Double(s.dropLast().trimmingCharacters(in: .whitespaces)) else { return nil }
    return n / 100
  }
  if let n = v as? NSNumber { return n.doubleValue }
  return nil
}
func shown(_ v: Double?) -> String {
  guard let x = v else { return "no value" }
  return "\(x)"
}
func waitLevel(_ e: AXUIElement, _ seconds: Double, _ good: (Double) -> Bool) -> Double? {
  let end = Date().addingTimeInterval(seconds)
  var v = level(e)
  while Date() < end {
    if let x = v, good(x) { return v }
    Thread.sleep(forTimeInterval: 0.3)
    v = level(e)
  }
  return v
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
    let about = [kAXValueAttribute as String, kAXMinValueAttribute as String, kAXMaxValueAttribute as String, kAXRoleAttribute as String,
                 kAXTitleAttribute as String]
    print("  " + raw(vol, kAXValueAttribute as String))
    let v0 = level(vol)
    let ok0 = abs((v0 ?? -1) - 0.8) < 1e-6
    check(ok0, "the master volume reads 80 % (\(shown(v0)))")
    if !ok0 { detail(vol, about) }
    let set = AXUIElementSetAttributeValue(vol, kAXValueAttribute as CFString, NSNumber(value: 1.0))
    let v1 = waitLevel(vol, 10) { abs($0 - 1.0) < 1e-6 }
    let ok1 = set == .success && abs((v1 ?? -1) - 1.0) < 1e-6
    check(ok1, "set to 1.0 and read back as 100 % (\(shown(v1)))")
    if !ok1 {
      print("  setting it: AXError \(set.rawValue); " + settable(vol, kAXValueAttribute as String))
      detail(vol, about)
    }
    // Increment and Decrement end to end (AXIncrement / AXDecrement: the bridge's Increment / Decrement actions)
    let inc = AXUIElementPerformAction(vol, kAXIncrementAction as CFString)
    let v2 = waitLevel(vol, 10) { $0 > (v1 ?? 9) + 1e-9 }
    let ok2 = inc == .success && v1 != nil && (v2 ?? -1) > (v1 ?? 9)
    check(ok2, "AXIncrement steps it up (\(shown(v1)) to \(shown(v2)))")
    if !ok2 {
      print("  AXIncrement: AXError \(inc.rawValue)")
      detail(vol, about)
    }
    let dec = AXUIElementPerformAction(vol, kAXDecrementAction as CFString)
    let v3 = waitLevel(vol, 10) { $0 < (v2 ?? -9) - 1e-9 }
    let ok3 = dec == .success && v2 != nil && (v3 ?? 9) < (v2 ?? -9)
    check(ok3, "AXDecrement steps it down (\(shown(v2)) to \(shown(v3)))")
    if !ok3 {
      print("  AXDecrement: AXError \(dec.rawValue)")
      detail(vol, about)
    }
  } else {
    check(false, "the master volume (AXSlider named Volume)")
  }
  // (the toolbar's button, not the Options menu's row of the same name; AccessKit gives a button with an on state as AXCheckBox)
  if let met = waitFind(win, "Metronome", kAXCheckBoxRole as String, 30) {
    // as a Mac user has it: the app in front
    if let running = NSRunningApplication(processIdentifier: proc.processIdentifier) {
      _ = running.activate(options: [.activateAllWindows])
    }
    let front = AXUIElementSetAttributeValue(axApp, kAXFrontmostAttribute as CFString, kCFBooleanTrue)
    let raised = AXUIElementPerformAction(win, kAXRaiseAction as CFString)
    let frontBy = Date().addingTimeInterval(10)
    while Date() < frontBy {
      if let f = attr(axApp, kAXFrontmostAttribute as String) as? NSNumber, f.boolValue { break }
      Thread.sleep(forTimeInterval: 0.3)
    }
    print("  in front: AXError \(front.rawValue), raised: AXError \(raised.rawValue); " + raw(axApp, kAXFrontmostAttribute as String))
    let asked = AXUIElementSetAttributeValue(met, kAXFocusedAttribute as CFString, kCFBooleanTrue)
    var own = false
    var name = ""
    let until = Date().addingTimeInterval(10)
    while Date() < until {
      if let f = attr(met, kAXFocusedAttribute as String) as? NSNumber { own = f.boolValue }
      if let f = attr(axApp, kAXFocusedUIElementAttribute as String) { name = label(f as! AXUIElement) }
      if own && name == "Metronome" { break }
      Thread.sleep(forTimeInterval: 0.3)
    }
    check(own, "the Metronome says it has the keyboard focus")
    check(name == "Metronome", "keyboard focus moved to the Metronome (\(name))")
    if !own || name != "Metronome" {
      print("  asking for it: AXError \(asked.rawValue); " + settable(met, kAXFocusedAttribute as String))
      detail(met, [kAXFocusedAttribute as String, kAXRoleAttribute as String, kAXEnabledAttribute as String])
      detail(axApp, [kAXFrontmostAttribute as String, kAXFocusedUIElementAttribute as String, kAXFocusedWindowAttribute as String])
      if let f = attr(axApp, kAXFocusedUIElementAttribute as String) {
        print("  the app's focused element:")
        detail(f as! AXUIElement, [kAXRoleAttribute as String, kAXTitleAttribute as String, kAXDescriptionAttribute as String])
      }
      detail(win, [kAXMainAttribute as String, kAXFocusedAttribute as String, "AXFocusedUIElement"])
    }
  } else {
    check(false, "the toolbar's Metronome (AXCheckBox)")
    if let other = find(win, "Metronome", nil) { detail(other, [kAXRoleAttribute as String, kAXTitleAttribute as String]) }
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
