// Copyright 2026 The Rio Authors. All rights reserved.

// Rio's App Intents for Shortcuts and Siri (beta.shortcuts) and its Focus filter (beta.focusFilters), compiled into
// the browser by build_intents.py. The browser answers every intent through
// RioIntents.handler (CluIntentsHandler in clu_system_mac.mm), which checks the switch; with it off an intent fails
// with a line that says where to turn it on. macOS lists the intents from the bundle's metadata either way.

import AppIntents
import Foundation

@objc public protocol RioIntentsHandler: NSObjectProtocol {
  @objc(isOn:) func isOn(_ key: String) -> Bool
  // [id, name] per space, in switcher order.
  @objc(spaces) func spaces() -> [[String]]
  @objc(openSpace:) func openSpace(_ spaceId: String) -> Bool
  @objc(openURL:inSpace:) func openURL(_ url: String, inSpace spaceId: String) -> Bool
  // [url, title], or empty without a web page.
  @objc(currentTab) func currentTab() -> [String]
  @objc(savePage) func savePage() -> Bool
  @objc(tidyToday:) func tidyToday(_ completion: @escaping (Bool) -> Void) -> Bool
  @objc(setFocusSpace:hideOthers:) func setFocusSpace(_ spaceId: String?, hideOthers: Bool)
}

@objc(RioIntents) public final class RioIntents: NSObject {
  // Set by the browser at launch. A Focus filter macOS ran before that is replayed once it is set.
  @MainActor @objc public static var handler: RioIntentsHandler? {
    didSet {
      guard let handler, let focus = pendingFocus else { return }
      pendingFocus = nil
      handler.setFocusSpace(focus.space, hideOthers: focus.hideOthers)
    }
  }

  @MainActor static var pendingFocus: (space: String?, hideOthers: Bool)?

  // The filter of the Focus that is on now goes to the browser (no space without one): Rio launched during a Focus,
  // or the switch turned on during one.
  @MainActor @objc public static func readFocusFilter() {
    Task { @MainActor in
      let filter = try? await RioFocusFilter.current
      handler?.setFocusSpace(filter?.space?.id, hideOthers: filter?.hideOthers ?? false)
    }
  }

  // Siri learns the space names for "Open <space> in Rio" (beta.shortcuts on, and after each change to the spaces).
  @MainActor @objc public static func updateShortcutParameters() {
    RioShortcuts.updateAppShortcutParameters()
  }
}

enum RioIntentError: Error, CustomLocalizedStringResourceConvertible {
  case off(String)
  case failed(String)

  var localizedStringResource: LocalizedStringResource {
    switch self {
    case .off(let row): return "Turn on \(row) in Rio Settings, New features (beta)."
    case .failed(let line): return "\(line)"
    }
  }
}

@MainActor
private func handler(_ key: String, _ row: String) throws -> RioIntentsHandler {
  guard let handler = RioIntents.handler, handler.isOn(key) else {
    throw RioIntentError.off(row)
  }
  return handler
}

// ---- spaces ------------------------------------------------------------------------------------------------------

struct SpaceEntity: AppEntity {
  static var typeDisplayRepresentation: TypeDisplayRepresentation = "Space"
  static var defaultQuery = SpaceQuery()

  var id: String
  var name: String

  var displayRepresentation: DisplayRepresentation { DisplayRepresentation(title: "\(name)") }
}

struct SpaceQuery: EntityQuery {
  @MainActor
  private func all() -> [SpaceEntity] {
    let rows = RioIntents.handler?.spaces() ?? []
    return rows.compactMap { row in row.count == 2 ? SpaceEntity(id: row[0], name: row[1]) : nil }
  }

  @MainActor
  func entities(for identifiers: [SpaceEntity.ID]) async throws -> [SpaceEntity] {
    all().filter { identifiers.contains($0.id) }
  }

  @MainActor
  func suggestedEntities() async throws -> [SpaceEntity] {
    all()
  }
}

// ---- Shortcuts and Siri (beta.shortcuts) -------------------------------------------------------------------------

private let shortcutsKey = "beta.shortcuts"
private let shortcutsRow = "Shortcuts and Siri"

struct OpenSpaceIntent: AppIntent {
  static var title: LocalizedStringResource = "Open Space"
  static var description: IntentDescription? = IntentDescription("Shows a space in Rio.")
  static var openAppWhenRun = true

  @Parameter(title: "Space") var space: SpaceEntity

  static var parameterSummary: some ParameterSummary { Summary("Open \(\.$space)") }

  @MainActor
  func perform() async throws -> some IntentResult {
    guard try handler(shortcutsKey, shortcutsRow).openSpace(space.id) else {
      throw RioIntentError.failed("Rio could not open that space.")
    }
    return .result()
  }
}

struct OpenURLInSpaceIntent: AppIntent {
  static var title: LocalizedStringResource = "Open URL in Space"
  static var description: IntentDescription? = IntentDescription("Opens a web page as a new tab in a space.")
  static var openAppWhenRun = true

  @Parameter(title: "URL") var url: URL
  @Parameter(title: "Space") var space: SpaceEntity?

  static var parameterSummary: some ParameterSummary { Summary("Open \(\.$url) in \(\.$space)") }

  @MainActor
  func perform() async throws -> some IntentResult {
    let scheme = url.scheme?.lowercased() ?? ""
    guard scheme == "http" || scheme == "https" else {
      throw RioIntentError.failed("Rio opens web addresses only.")
    }
    guard try handler(shortcutsKey, shortcutsRow).openURL(url.absoluteString, inSpace: space?.id ?? "") else {
      throw RioIntentError.failed("Rio could not open that page.")
    }
    return .result()
  }
}

struct GetCurrentTabIntent: AppIntent {
  static var title: LocalizedStringResource = "Get Current Tab"
  static var description: IntentDescription? = IntentDescription("The address of the tab Rio shows now.")

  @MainActor
  func perform() async throws -> some IntentResult & ReturnsValue<URL> & ProvidesDialog {
    let tab = try handler(shortcutsKey, shortcutsRow).currentTab()
    guard tab.count == 2, let url = URL(string: tab[0]) else {
      throw RioIntentError.failed("Rio shows no web page now.")
    }
    return .result(value: url, dialog: "\(tab[1])")
  }
}

struct SavePageToLibraryIntent: AppIntent {
  static var title: LocalizedStringResource = "Save Page to Library"
  static var description: IntentDescription? = IntentDescription("Saves the current page as one file in Downloads, shown in the Library.")

  @MainActor
  func perform() async throws -> some IntentResult {
    guard try handler(shortcutsKey, shortcutsRow).savePage() else {
      throw RioIntentError.failed("Rio shows no page to save.")
    }
    return .result()
  }
}

struct TidyTodayTabsIntent: AppIntent {
  static var title: LocalizedStringResource = "Tidy Today Tabs"
  static var description: IntentDescription? = IntentDescription("Groups the current space's Today tabs by site.")

  @MainActor
  func perform() async throws -> some IntentResult {
    let rio = try handler(shortcutsKey, shortcutsRow)
    let started: Bool = await withCheckedContinuation { continuation in
      var resumed = false
      let ok = rio.tidyToday { _ in
        if !resumed {
          resumed = true
          continuation.resume(returning: true)
        }
      }
      if !ok && !resumed {
        resumed = true
        continuation.resume(returning: false)
      }
    }
    guard started else {
      throw RioIntentError.failed("Rio has no window to tidy.")
    }
    return .result()
  }
}

struct RioShortcuts: AppShortcutsProvider {
  static var appShortcuts: [AppShortcut] {
    AppShortcut(
      intent: OpenSpaceIntent(),
      phrases: ["Open \(\.$space) in \(.applicationName)", "Show \(.applicationName) space"])
    AppShortcut(
      intent: GetCurrentTabIntent(),
      phrases: ["Get current tab in \(.applicationName)"])
    AppShortcut(
      intent: TidyTodayTabsIntent(),
      phrases: ["Tidy \(.applicationName) tabs"])
  }
}

// ---- Focus filters (beta.focusFilters) ---------------------------------------------------------------------------

struct RioFocusFilter: SetFocusFilterIntent {
  static var title: LocalizedStringResource = "Set Rio Space"
  static var description: IntentDescription? = IntentDescription("Shows a space while this Focus is on.")

  @Parameter(title: "Space") var space: SpaceEntity?
  @Parameter(title: "Hide other spaces", default: false) var hideOthers: Bool

  var displayRepresentation: DisplayRepresentation {
    guard let space else { return DisplayRepresentation(title: "No space") }
    return DisplayRepresentation(
      title: "Space: \(space.name)", subtitle: hideOthers ? "Hide other spaces" : nil)
  }

  // macOS runs it when the Focus starts (with the parameters) and when it ends (with none).
  @MainActor
  func perform() async throws -> some IntentResult {
    guard let rio = RioIntents.handler else {
      // Before the browser started: kept for the handler (the browser still checks the switch).
      RioIntents.pendingFocus = (space?.id, hideOthers)
      return .result()
    }
    guard rio.isOn("beta.focusFilters") else {
      return .result()
    }
    rio.setFocusSpace(space?.id, hideOthers: hideOthers)
    return .result()
  }
}
