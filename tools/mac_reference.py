"""Read Dock and desktop widget metadata from the LANUse reference Mac."""
import argparse
import json
import os
from pathlib import Path
import re
import sys
from urllib.error import HTTPError
from urllib.parse import urlsplit
from urllib.request import HTTPRedirectHandler, ProxyHandler, Request, build_opener

DOCK = "/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock"
DOCK_26B131_HASH = "522c82e356484f3efca80f08b9720ba074a7ec8e6c06e4cf64426182032b7ece"
NOTIFICATION_CENTER = "/System/Library/CoreServices/NotificationCenter.app/Contents/MacOS/NotificationCenter"
NOTIFICATION_CENTER_26B131_HASH = "e8c888ebc49c542ccb4e6a12499cce2d5554fcc186325e9b1f9a23665be2b5ab"
WINDOW_MANAGER = "/System/Library/CoreServices/WindowManager.app/Contents/MacOS/WindowManager"
WINDOW_MANAGER_26B131_HASH = "35f57fc7fb20241747fba5271aec0bccc2fd3ea981a418ce3596d63cec40418b"
ABOUT = "/System/Applications/Utilities/System Information.app/Contents/MacOS/System Information"
ABOUT_26B131_HASH = "24b48635f570de17d268e3f97967c9df8487457aa54e351ce911734d4726c71d"
GEOMETRY = """
import AppKit
import ApplicationServices
import CoreGraphics
import Foundation

func rect(_ r: CGRect) -> [String: Double] {
    ["x": r.minX, "y": r.minY, "width": r.width, "height": r.height]
}
let bundles = ["com.apple.notificationcenterui", "com.apple.dock"]
let info = CGWindowListCopyWindowInfo(.optionOnScreenOnly, kCGNullWindowID) as? [[String: Any]] ?? []
let processes = NSWorkspace.shared.runningApplications.filter { bundles.contains($0.bundleIdentifier ?? "") }
let windows = processes.flatMap { app in
    info.compactMap { window -> [String: Any]? in
        guard window[kCGWindowOwnerPID as String] as? Int32 == app.processIdentifier,
            let bounds = window[kCGWindowBounds as String] as? [String: Double],
            let id = window[kCGWindowNumber as String] as? Int,
            let layer = window[kCGWindowLayer as String] as? Int else { return nil }
        return ["bundle": app.bundleIdentifier ?? "", "id": id, "layer": layer, "bounds": bounds]
    }
}
let screens = NSScreen.screens.map {
    ["frame": rect($0.frame), "visibleFrame": rect($0.visibleFrame), "scale": $0.backingScaleFactor] as [String: Any]
}
func attribute(_ element: AXUIElement, _ name: String) -> CFTypeRef? {
    var value: CFTypeRef?
    return AXUIElementCopyAttributeValue(element, name as CFString, &value) == .success ? value : nil
}
func axRect(_ element: AXUIElement) -> CGRect? {
    guard let p = attribute(element, kAXPositionAttribute),
          let s = attribute(element, kAXSizeAttribute),
          CFGetTypeID(p) == AXValueGetTypeID(), CFGetTypeID(s) == AXValueGetTypeID() else { return nil }
    var position = CGPoint.zero
    var size = CGSize.zero
    guard AXValueGetValue(p as! AXValue, .cgPoint, &position),
          AXValueGetValue(s as! AXValue, .cgSize, &size), size.width > 0, size.height > 0 else { return nil }
    return CGRect(origin: position, size: size)
}
let trusted = AXIsProcessTrusted()
let elements = trusted ? processes.flatMap { app -> [[String: Any]] in
    let root = AXUIElementCreateApplication(app.processIdentifier)
    AXUIElementSetMessagingTimeout(root, 0.3)
    var queue = [root]
    var cursor = 0
    var records = [[String: Any]]()
    while cursor < queue.count, cursor < 180 {
        let node = queue[cursor]
        cursor += 1
        let role = attribute(node, kAXRoleAttribute) as? String ?? ""
        if let bounds = axRect(node) {
            records.append(["bundle": app.bundleIdentifier ?? "", "role": role, "bounds": rect(bounds)])
        }
        if let children = attribute(node, kAXChildrenAttribute) as? [AXUIElement] {
            queue.append(contentsOf: children.prefix(180 - min(queue.count, 180)))
        }
    }
    return records
} : []
let output: [String: Any] = ["displays": screens, "windows": windows, "axTrusted": trusted, "elements": elements]
print(String(decoding: try JSONSerialization.data(withJSONObject: output), as: UTF8.self))
"""


STAGE_POSITION_SPRING = """
import Foundation
import ObjectiveC.runtime
import QuartzCore

let response = 0.38
let dampingRatio = 1.0
let omega = 2 * Double.pi / response
let spring = CASpringAnimation(keyPath: "position.x")
spring.mass = 1
spring.stiffness = omega * omega
spring.damping = 2 * dampingRatio * omega
spring.initialVelocity = 0
spring.duration = spring.settlingDuration

// This evaluates the timing function in an isolated process, without a window or layer.
let selector = NSSelectorFromString("_solveForInput:")
guard let method = class_getInstanceMethod(CASpringAnimation.self, selector),
      String(cString: method_getTypeEncoding(method)!) == "f20@0:8f16" else {
    fatalError("Unexpected QuartzCore spring evaluator signature")
}
typealias Evaluate = @convention(c) (AnyObject, Selector, Float) -> Float
let evaluate = unsafeBitCast(method_getImplementation(method), to: Evaluate.self)
let samples: [[String: Any]] = [0, 16, 60, 120, 240, 300, 600].map { milliseconds in
    let progress = evaluate(spring, selector, Float(Double(milliseconds) / 1000 / spring.duration))
    return ["milliseconds": milliseconds, "progress": progress]
}
let output: [String: Any] = ["responseSeconds": response, "dampingRatio": dampingRatio,
                            "settlingSeconds": spring.duration, "samples": samples]
print(String(decoding: try JSONSerialization.data(withJSONObject: output), as: UTF8.self))
"""


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


class Mac:
    def __init__(self, url, token):
        parts = urlsplit(url)
        if (parts.scheme not in {"http", "https"} or not parts.hostname or parts.username
                or parts.password or parts.path not in {"", "/"} or parts.query or parts.fragment):
            raise ValueError("expected an HTTP(S) origin such as http://192.168.0.180:8765")
        if not re.fullmatch(r"[!-~]{24,}", token):
            raise ValueError("expected a LANUse access key with at least 24 visible ASCII characters")
        self.url = url.rstrip("/")
        self.http = build_opener(ProxyHandler({}), NoRedirect())
        self.headers = {"Authorization": "Bearer " + token}

    def call(self, path, data=None, timeout=15):
        body = json.dumps(data, ensure_ascii=False).encode("utf-8") if data is not None else None
        request = Request(self.url + path, data=body, headers=self.headers)
        if body is not None:
            request.add_header("Content-Type", "application/json")
        try:
            with self.http.open(request, timeout=timeout) as response:
                return json.load(response)
        except HTTPError as error:
            raise ValueError(f"LANUse returned HTTP {error.code}") from None

    def read(self, *argv, timeout=20):
        result = self.call("/v1/exec", {"argv": argv, "timeout": timeout}, timeout + 15)
        if result["timed_out"] or result["exit_code"] or result["stdout_truncated"]:
            raise ValueError(f"{argv[0]} failed on the Mac: {result['stderr'].strip()}")
        return result["stdout"].strip()

    def checked_image(self, path, expected):
        build = self.read("/usr/bin/sw_vers", "-buildVersion")
        digest = self.read("/usr/bin/shasum", "-a", "256", path).split()[0]
        if build != "26B131" or digest != expected:
            raise ValueError(f"static addresses require build 26B131 and its matching binary (got {build}, {digest})")
        return {"build": build, "sha256": digest}

    def dock(self):
        result = self.checked_image(DOCK, DOCK_26B131_HASH)
        result["disassembly"] = self.read(
            "/usr/bin/lldb", "--batch", "-o", "target create --arch arm64e " + DOCK,
            "-o", "disassemble --start-address 0x10002d9f4 --end-address 0x10002dda8",
            "-o", "disassemble --start-address 0x10008dfd8 --end-address 0x10008e184",
            "-o", "disassemble --start-address 0x10008e7e8 --end-address 0x10008e818",
            "-o", "disassemble --start-address 0x100012138 --end-address 0x1000121f4",
            "-o", "disassemble --start-address 0x100091590 --count 100",
            "-o", "disassemble --start-address 0x10022ce70 --end-address 0x10022cf4c",
            "-o", "disassemble --start-address 0x10022d108 --end-address 0x10022d13c",
            "-o", "memory read --format float --size 8 --count 2 0x100258680", timeout=35,
        )
        return result

    def stage(self):
        result = self.checked_image(WINDOW_MANAGER, WINDOW_MANAGER_26B131_HASH)
        result["disassembly"] = self.read(
            "/usr/bin/lldb", "--batch", "-o", "target create --arch arm64e " + WINDOW_MANAGER,
            "-o", "disassemble --start-address 0x1002c5ec0 --end-address 0x1002c5fb4",
            "-o", "disassemble --start-address 0x1002bc7d8 --end-address 0x1002bc914",
            "-o", "disassemble --start-address 0x1002bc694 --end-address 0x1002bc6cc",
            "-o", "disassemble --start-address 0x1002ee480 --end-address 0x1002ee494",
            "-o", "disassemble --start-address 0x1002ee51c --end-address 0x1002ee548",
            "-o", "disassemble --start-address 0x1000eafd4 --end-address 0x1000eb028",
            "-o", "disassemble --start-address 0x1000eb7b8 --end-address 0x1000eb878",
            "-o", "disassemble --start-address 0x1000e949c --end-address 0x1000e94b8",
            "-o", "disassemble --start-address 0x1000eba1c --end-address 0x1000eba68",
            "-o", "disassemble --start-address 0x1000e9250 --end-address 0x1000e927c",
            "-o", "disassemble --start-address 0x1000ecdec --end-address 0x1000ece04",
            "-o", "disassemble --start-address 0x1002e0938 --end-address 0x1002e0a48",
            "-o", "disassemble --start-address 0x1001be5a4 --end-address 0x1001be5d0",
            "-o", "disassemble --start-address 0x10038ab90 --end-address 0x10038abf4",
            "-o", "disassemble --start-address 0x10038ac6c --end-address 0x10038acac",
            "-o", "disassemble --start-address 0x10038aff0 --end-address 0x10038b040",
            "-o", "disassemble --start-address 0x10038b11c --end-address 0x10038b144",
            "-o", "disassemble --start-address 0x10038b194 --end-address 0x10038b1b8",
            "-o", "disassemble --start-address 0x1001c0850 --end-address 0x1001c08c4",
            "-o", "disassemble --start-address 0x1001c09a0 --end-address 0x1001c0a04",
            "-o", "disassemble --start-address 0x1002ed77c --end-address 0x1002ed870",
            "-o", "disassemble --start-address 0x1001343cc --end-address 0x10013441c",
            "-o", "disassemble --start-address 0x1002fc270 --end-address 0x1002fc2b8",
            "-o", "memory read --format float --size 8 --count 2 0x1004b8018", timeout=35,
        )
        result["positionSpring"] = json.loads(self.read("/usr/bin/swift", "-e", STAGE_POSITION_SPRING))
        return result

    def stage_interactions(self):
        result = self.checked_image(WINDOW_MANAGER, WINDOW_MANAGER_26B131_HASH)
        ranges = {
            "clickCycleTimeout": (0x1002b3c08, 0x1002b3c30),
            "desktopModePreferences": (0x1002da024, 0x1002da080),
            "desktopTransitionPreferences": (0x1002ca190, 0x1002ca1c8),
            "stripGestureRegions": (0x1001bf2e8, 0x1001bf360),
            "stripGestureConfiguration": (0x1003cf7b0, 0x1003cf7f0),
            "stripGestureProgress": (0x1003d042c, 0x1003d04bc),
            "stripGestureCompletion": (0x1001c0878, 0x1001c08c4),
            "appIconSize": (0x1002ba238, 0x1002ba258),
            "appIconSpacing": (0x1002ba734, 0x1002ba78c),
            "stripEffects": (0x1003db314, 0x1003db3a0),
        }
        commands = [
            "-o", "target create --arch arm64e " + WINDOW_MANAGER,
        ]
        for start, end in ranges.values():
            commands.extend(("-o", f"disassemble --start-address {start:#x} --end-address {end:#x}"))
        result["ranges"] = {name: [hex(start), hex(end)] for name, (start, end) in ranges.items()}
        result["disassembly"] = self.read("/usr/bin/lldb", "--batch", *commands, timeout=35)
        return result

    def about(self):
        result = self.checked_image(ABOUT, ABOUT_26B131_HASH)
        result["disassembly"] = self.read(
            "/usr/bin/lldb", "--batch", "-o", f"target create --arch arm64e '{ABOUT}'",
            "-o", "disassemble --start-address 0x1000075b4 --end-address 0x100007720",
            "-o", "disassemble --start-address 0x10000f5d0 --end-address 0x10000fd10",
            "-o", "disassemble --start-address 0x100010c54 --end-address 0x100010cd0", timeout=35,
        )
        return result

    def widget_constants(self):
        result = self.checked_image(NOTIFICATION_CENTER, NOTIFICATION_CENTER_26B131_HASH)
        result["disassembly"] = self.read(
            "/usr/bin/lldb", "--batch", "-o", "target create --arch arm64e " + NOTIFICATION_CENTER,
            "-o", "disassemble --start-address 0x1000117b4 --end-address 0x10001180c",
            "-o", "memory read --format float --size 8 --count 1 0x1002cce18",
            "-o", "memory read --format float --size 8 --count 10 0x1002ccf88", timeout=35,
        )
        values = {int(addr, 16): float(value) for addr, value in
                  re.findall(r"(?m)^(0x[0-9a-f]+): ([0-9.]+)$", result["disassembly"])}
        small = values[0x1002CCE18]
        families = ("systemMedium", "systemLarge", "systemExtraLargeLandscape",
                    "transparentMedium", "systemExtraLargePortrait")
        result["sizesInPoints"] = {"systemSmall": [small, small]}
        for index, family in enumerate(families):
            result["sizesInPoints"][family] = [
                values[0x1002CCF88 + 8 * index], values[0x1002CCFB0 + 8 * index],
            ]
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--url", default=os.getenv("LANUSE_URL", "http://192.168.0.180:8765"))
    credentials = parser.add_mutually_exclusive_group()
    credentials.add_argument("--token-file", type=Path, help="path to LANUse access.key")
    credentials.add_argument("--lanuse-readme", type=Path, help="LANUse connection README with its fenced key")
    parser.add_argument("probe", choices=("health", "system", "geometry", "dock", "stage", "stage-interactions", "about", "widget-constants"))
    args = parser.parse_args()
    try:
        token = os.getenv("LANUSE_TOKEN", "")
        if args.token_file:
            token = args.token_file.read_text(encoding="utf-8-sig").strip()
        if args.lanuse_readme:
            match = re.search(r"(?m)^([A-Za-z0-9_-]{24,})$", args.lanuse_readme.read_text(encoding="utf-8-sig"))
            if not match:
                raise ValueError("LANUse README has no access key")
            token = match[1]
        if not token:
            raise ValueError("set LANUSE_TOKEN or supply --token-file or --lanuse-readme")
        mac = Mac(args.url, token)
        if args.probe == "health":
            result = mac.call("/v1/health")
        elif args.probe == "system":
            result = {
                "version": mac.read("/usr/bin/sw_vers", "-productVersion"),
                "build": mac.read("/usr/bin/sw_vers", "-buildVersion"),
                "architecture": mac.read("/usr/bin/uname", "-m"),
            }
        elif args.probe == "geometry":
            result = json.loads(mac.read("/usr/bin/swift", "-e", GEOMETRY, timeout=45))
        elif args.probe == "dock":
            result = mac.dock()
        elif args.probe == "stage":
            result = mac.stage()
        elif args.probe == "stage-interactions":
            result = mac.stage_interactions()
        elif args.probe == "about":
            result = mac.about()
        else:
            result = mac.widget_constants()
        # ASCII JSON also works in PowerShell sessions using a legacy code page.
        print(json.dumps(result, indent=2))
        return 0
    except (OSError, ValueError, KeyError, IndexError) as error:
        print(f"mac_reference: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
