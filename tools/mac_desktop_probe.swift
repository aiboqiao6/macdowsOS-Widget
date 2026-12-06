import AppKit
import ApplicationServices
import Foundation

func attr(_ element: AXUIElement, _ key: String) -> Any? {
    var value: CFTypeRef?
    return AXUIElementCopyAttributeValue(element, key as CFString, &value) == .success ? value : nil
}

func bounds(_ element: AXUIElement) -> [String: CGFloat]? {
    guard let position = attr(element, "AXPosition"), let size = attr(element, "AXSize"),
          CFGetTypeID(position as CFTypeRef) == AXValueGetTypeID(),
          CFGetTypeID(size as CFTypeRef) == AXValueGetTypeID() else { return nil }
    var origin = CGPoint.zero
    var dimensions = CGSize.zero
    guard AXValueGetValue(position as! AXValue, .cgPoint, &origin),
          AXValueGetValue(size as! AXValue, .cgSize, &dimensions) else { return nil }
    return ["x": origin.x, "y": origin.y, "width": dimensions.width, "height": dimensions.height]
}

func role(_ element: AXUIElement) -> String { attr(element, "AXRole") as? String ?? "" }
func children(_ element: AXUIElement) -> [AXUIElement] { attr(element, "AXChildren") as? [AXUIElement] ?? [] }

func first(_ element: AXUIElement, depth: Int,
           where matches: (AXUIElement) -> Bool) -> AXUIElement? {
    if matches(element) { return element }
    guard depth > 0, role(element) != "AXMenuBar" else { return nil }
    for child in children(element) {
        if let element = first(child, depth: depth - 1, where: matches) { return element }
    }
    return nil
}

func visibleMenus(of pid: pid_t, in application: AXUIElement) -> [AXUIElement] {
    let windows = CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as? [[String: Any]] ?? []
    return windows.compactMap { window in
        guard window[kCGWindowOwnerPID as String] as? pid_t == pid,
              let layer = window[kCGWindowLayer as String] as? Int, layer > 0,
              let rawBounds = window[kCGWindowBounds as String] as? [String: Any],
              let rect = CGRect(dictionaryRepresentation: rawBounds as CFDictionary),
              rect.width > 10, rect.height > 10 else { return nil }
        var hit: AXUIElement?
        AXUIElementCopyElementAtPosition(application, Float(rect.midX), Float(rect.midY), &hit)
        for _ in 0..<8 {
            guard let element = hit else { return nil }
            if role(element) == "AXMenu" { return element }
            hit = (attr(element, "AXParent") as! AXUIElement?)
        }
        return nil
    }
}

func dismissMenu() {
    let down = CGEvent(keyboardEventSource: nil, virtualKey: 53, keyDown: true)
    let up = CGEvent(keyboardEventSource: nil, virtualKey: 53, keyDown: false)
    down?.post(tap: .cghidEventTap)
    up?.post(tap: .cghidEventTap)
}

func inspectMenu(_ kind: String, in applications: [NSRunningApplication]) -> [String: Any] {
    let identifier = kind == "widget" ? "com.apple.notificationcenterui" : "com.apple.finder"
    guard let app = applications.first(where: { $0.bundleIdentifier == identifier }) else {
        return ["kind": kind, "error": "Desktop host is unavailable"]
    }
    let application = AXUIElementCreateApplication(app.processIdentifier)
    AXUIElementSetMessagingTimeout(application, 0.35)
    let target: AXUIElement?
    if kind == "widget" {
        target = first(application, depth: 4) { element in
            let identifier = (attr(element, "AXIdentifier") as? String ?? "").lowercased()
            let bundle = ["battery": "com.apple.batteries", "clock": "com.apple.clock", "weather": "com.apple.weather"]
            let prefix = widgetKind.flatMap { bundle[$0] }.map { "widget-local:\($0):" } ?? "widget-local:"
            return identifier.hasPrefix(prefix)
        }
    } else {
        let desktop = first(application, depth: 2) { element in
            role(element) == "AXGroup" && attr(element, "AXSubrole") as? String == "AXDesktop"
        }
        target = kind == "background" ? desktop : desktop.flatMap { children($0).first { role($0) == "AXImage" } }
    }
    guard let target else { return ["kind": kind, "error": "No matching desktop element"] }
    let status: AXError
    if kind == "background" {
        guard let area = bounds(target) else { return ["kind": kind, "error": "Desktop has no bounds"] }
        let system = AXUIElementCreateSystemWide()
        AXUIElementSetMessagingTimeout(system, 0.2)
        let x = area["x"]!, y = area["y"]!, w = area["width"]!, h = area["height"]!
        var point: CGPoint?
        search: for vertical in [0.67, 0.84, 0.53, 0.38, 0.24] {
            for horizontal in [0.55, 0.70, 0.40, 0.84, 0.23, 0.08] {
                let candidate = CGPoint(x: x + w * horizontal, y: y + h * vertical)
                var hit: AXUIElement?
                AXUIElementCopyElementAtPosition(system, Float(candidate.x), Float(candidate.y), &hit)
                if let hit, attr(hit, "AXSubrole") as? String == "AXDesktop" {
                    var pid: pid_t = 0
                    AXUIElementGetPid(hit, &pid)
                    if pid == app.processIdentifier { point = candidate; break search }
                }
            }
        }
        guard let point else { return ["kind": kind, "error": "No unobstructed desktop point was found"] }
        for type: CGEventType in [.rightMouseDown, .rightMouseUp] {
            CGEvent(mouseEventSource: nil, mouseType: type, mouseCursorPosition: point,
                    mouseButton: .right)?.post(tap: .cghidEventTap)
        }
        status = .success
    } else {
        status = AXUIElementPerformAction(target, "AXShowMenu" as CFString)
    }
    guard status == .success || status == .cannotComplete else {
        return ["kind": kind, "error": "AXShowMenu failed", "status": status.rawValue]
    }
    for _ in 0..<8 {
        let menuRole: (AXUIElement) -> Bool = { role($0) == "AXMenu" }
        if let menu = first(target, depth: 3, where: menuRole) ??
                      first(application, depth: 5, where: menuRole) ??
                      visibleMenus(of: app.processIdentifier, in: application).first {
            defer {
                if AXUIElementPerformAction(menu, "AXCancel" as CFString) != .success {
                    dismissMenu()
                }
            }
            var limit = 120
            return ["kind": kind, "menu": tree(menu, depth: kind == "file" ? 1 : 4, remaining: &limit, menu: true)]
        }
        Thread.sleep(forTimeInterval: 0.12)
    }
    dismissMenu()
    return ["kind": kind, "error": "The host did not expose its context menu", "status": status.rawValue]
}

func tree(_ element: AXUIElement, depth: Int, remaining: inout Int, menu: Bool = false) -> [String: Any] {
    remaining -= 1
    var output: [String: Any] = [:]
    let elementRole = role(element)
    let keys = menu || elementRole == "AXGroup" ? ["AXRole", "AXSubrole", "AXTitle", "AXIdentifier"]
                                                : ["AXRole", "AXSubrole", "AXIdentifier"]
    for key in keys {
        if let value = attr(element, key) as? String, !value.isEmpty {
            output[key] = value
        }
    }
    if let geometry = bounds(element) { output["bounds"] = geometry }
    if menu, let enabled = attr(element, "AXEnabled") as? Bool {
        output["enabled"] = enabled
    }
    var actions: CFArray?
    if AXUIElementCopyActionNames(element, &actions) == .success, let names = actions as? [String], !names.isEmpty {
        output["actions"] = names
    }
    if depth > 0, let children = attr(element, "AXChildren") as? [AXUIElement] {
        var nodes: [[String: Any]] = []
        for child in children {
            if remaining <= 0 { break }
            nodes.append(tree(child, depth: depth - 1, remaining: &remaining, menu: menu))
        }
        if !nodes.isEmpty { output["children"] = nodes }
    }
    return output
}

let identifiers: Set<String> = ["com.apple.finder", "com.apple.notificationcenterui", "com.apple.WindowManager"]
let applications = NSWorkspace.shared.runningApplications.filter { identifiers.contains($0.bundleIdentifier ?? "") }
let trusted = AXIsProcessTrusted()
var result: [String: Any] = [
    "version": ProcessInfo.processInfo.operatingSystemVersionString,
    "accessibilityTrusted": trusted
]
// Desktop tree
result["applications"] = applications.map { app -> [String: Any] in
    var entry: [String: Any] = ["bundle": app.bundleIdentifier ?? ""]
    if trusted {
        let element = AXUIElementCreateApplication(app.processIdentifier)
        AXUIElementSetMessagingTimeout(element, 0.2)
        let children = (attr(element, "AXChildren") as? [AXUIElement]) ?? []
        // Finder windows and menu-bar contents are outside the desktop surface.
        var surfaces = children.filter { child in
            let role = attr(child, "AXRole") as? String ?? ""
            let subrole = attr(child, "AXSubrole") as? String ?? ""
            return role != "AXMenuBar" && (app.bundleIdentifier != "com.apple.finder" ||
                role == "AXMenu" || subrole.localizedCaseInsensitiveContains("desktop"))
        }
        if let desktop = attr(element, "AXDesktop"),
           CFGetTypeID(desktop as CFTypeRef) == AXUIElementGetTypeID() {
            surfaces.append(desktop as! AXUIElement)
        }
        var budget = 100
        var nodes: [[String: Any]] = []
        for node in surfaces {
            if budget <= 0 { break }
            nodes.append(tree(node, depth: 4, remaining: &budget))
        }
        entry["surfaces"] = nodes
    }
    return entry
}
// Requested menu
if trusted {
    result["contextMenu"] = inspectMenu(requestedMenu, in: applications)
}
let encoded = try JSONSerialization.data(withJSONObject: result, options: [.sortedKeys])
print(String(decoding: encoded, as: UTF8.self))

