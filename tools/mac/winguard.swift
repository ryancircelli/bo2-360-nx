// winguard PID[,PID...]: print one line per on-screen normal window owned by those pids and larger than 200x200
// ("pid w h name"); exit 1 when any, 0 when none. Minimized windows are not in the on-screen list.
import CoreGraphics
import Foundation
let pids = Set((CommandLine.arguments.dropFirst().first ?? "").split(separator: ",").compactMap { Int32($0) })
var n: UInt32 = 0; var ids = [CGDirectDisplayID](repeating: 0, count: 16)
CGGetActiveDisplayList(16, &ids, &n)
let ds = ids.prefix(Int(n)).map { CGDisplayBounds($0).size }
// full-screen windows sit in their own Space and drop out of the on-screen list: a display-sized window counts too
let list = ((CGWindowListCopyWindowInfo([.optionAll, .excludeDesktopElements], kCGNullWindowID) as? [[String: Any]]) ?? []).filter { w in
    if (w[kCGWindowIsOnscreen as String] as? Bool) ?? false { return true }
    guard let b = w[kCGWindowBounds as String] as? [String: Any], let wd = b["Width"] as? Double, let ht = b["Height"] as? Double else { return false }
    return ds.contains { abs(wd - Double($0.width)) < 2 && abs(ht - Double($0.height)) < 2 }
}
var bad = 0
for w in list {
    guard let pid = w[kCGWindowOwnerPID as String] as? Int32, pids.contains(pid),
          (w[kCGWindowLayer as String] as? Int) == 0,
          let b = w[kCGWindowBounds as String] as? [String: Any],
          let wd = b["Width"] as? Double, let ht = b["Height"] as? Double, wd > 200, ht > 200 else { continue }
    print("\(pid) \(Int(wd)) \(Int(ht)) \(w[kCGWindowOwnerName as String] as? String ?? "?")")
    bad += 1
}
exit(bad > 0 ? 1 : 0)
