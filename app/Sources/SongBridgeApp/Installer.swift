import Foundation

// Installs the mod the app carries (Contents/Resources/songbridge.dylib, put there by build-app.sh) into RS Re-ARMed's
// mods folders: <home>/mods for the Mac edition, <home>/learn-play/mods for Learn & Play, the same file in both. RS
// Re-ARMed loads what is there when the game starts. <home> is ~/Library/Application Support/RS Re-ARMed; an edition is
// installed when its folder has a game/.
@MainActor
final class Installer: ObservableObject {
    enum State: Equatable {
        case noRearmed                // neither edition is installed
        case notInstalled
        case installed(String)        // up to date (version)
        // this version is installed in one edition, and the other lacks the mod (their names)
        case partlyInstalled(have: [String], lack: [String])
        case updateAvailable(String)  // another version is installed
        case newerInstalled(String)   // a newer mod than the app's (a newer release or a local build)
        case noBundledLibrary         // the app was built without it (swift run)
    }

    @Published private(set) var state: State = .notInstalled
    @Published private(set) var message: String?
    @Published private(set) var editionNames: [String] = []
    // songbridge.ini's extended_tones: a feedpak arrangement's tone changes past Tone_D (Tone_E to Tone_Z), which
    // rearmed-mods' Seven-String Guitar plays. The mod reads the file when the game starts.
    @Published private(set) var extendedTones = false
    // songbridge.ini's hide_duplicate_feedpaks (on without the line): a feedpak whose song an archive has, by artist and
    // title, is left out
    @Published private(set) var hideDuplicates = true

    static let fileName = "songbridge.dylib"
    private static let versionMarker = Data("songbridge-version:".utf8)

    let bundled: URL?
    let home: URL
    private let gameIsRunning: () -> Bool

    init(bundled: URL? = Bundle.main.url(forResource: "songbridge", withExtension: "dylib"),
         home: URL = Installer.defaultHome,
         gameIsRunning: @escaping () -> Bool = Installer.gameRunning) {
        self.bundled = bundled
        self.home = home
        self.gameIsRunning = gameIsRunning
    }

    nonisolated static var defaultHome: URL {
        URL(fileURLWithPath: NSHomeDirectory()).appendingPathComponent("Library/Application Support/RS Re-ARMed", isDirectory: true)
    }

    var bundledVersion: String? { bundled.flatMap(Self.version(of:)) }

    // The installed editions: (name, folder), each folder with its game/ and mods/
    private var editions: [(name: String, folder: URL)] {
        [("Mac edition", home), ("Learn & Play", home.appendingPathComponent("learn-play"))].filter {
            FileManager.default.fileExists(atPath: $0.1.appendingPathComponent("game").path)
        }
    }

    private func installedURL(_ edition: URL) -> URL {
        edition.appendingPathComponent("mods").appendingPathComponent(Self.fileName)
    }

    // The edition has a newer mod than the app's: the app leaves it alone
    private func hasNewer(_ edition: URL) -> Bool {
        guard let bundledVersion, let there = Self.version(of: installedURL(edition)) else { return false }
        return Self.isNewer(there, than: bundledVersion)
    }

    // Where songs go: the Mac edition's dlc when it is there (Learn & Play sees it through a link, when one is made),
    // else Learn & Play's
    var songsFolder: URL? {
        editions.first.map { $0.folder.appendingPathComponent("game/dlc", isDirectory: true) }
    }

    // The mod's settings, one file for both editions (songbridge.c reads it)
    var settingsURL: URL { home.appendingPathComponent("songbridge.ini") }

    func refresh() {
        message = nil
        let fm = FileManager.default
        editionNames = editions.map(\.name)
        let settings = (try? String(contentsOf: settingsURL, encoding: .utf8)) ?? ""
        extendedTones = Self.setting("extended_tones", in: settings)
        hideDuplicates = Self.setting("hide_duplicate_feedpaks", in: settings, default: true)
        guard !editions.isEmpty else { state = .noRearmed; return }
        guard let bundled, let bundledVersion else { state = .noBundledLibrary; return }
        let have = editions.filter { fm.fileExists(atPath: installedURL($0.folder).path) }.map(\.name)
        let lack = editionNames.filter { !have.contains($0) }
        let installed = editions.filter { have.contains($0.name) }.map { installedURL($0.folder) }
        guard let first = installed.first else { state = .notInstalled; return }
        if lack.isEmpty, installed.allSatisfy({ fm.contentsEqual(atPath: $0.path, andPath: bundled.path) }) {
            state = .installed(bundledVersion)
            return
        }
        let versions = installed.map { Self.version(of: $0) ?? "unknown" }
        // Never offered as an update, in any edition: it would put the older mod over the newer
        if let newer = versions.first(where: { Self.isNewer($0, than: bundledVersion) }) {
            state = .newerInstalled(newer)
        } else if !lack.isEmpty, versions.allSatisfy({ $0 == bundledVersion }) {
            state = .partlyInstalled(have: have, lack: lack)
        } else {
            state = .updateAvailable(Self.version(of: first) ?? "unknown")
        }
    }

    // Whether every edition has the mod after it: the app's, or a newer one, which stays
    @discardableResult
    func install() -> Bool {
        guard let bundled else { return false }
        guard !gameIsRunning() else { message = "Quit RS Re-ARMed first."; return false }
        let fm = FileManager.default
        var result: String
        var done = false
        do {
            for edition in editions where !hasNewer(edition.folder) {
                let target = installedURL(edition.folder)
                let dir = target.deletingLastPathComponent()
                let temp = dir.appendingPathComponent(Self.fileName + ".new")
                try fm.createDirectory(at: dir, withIntermediateDirectories: true)
                try? fm.removeItem(at: temp)
                try fm.copyItem(at: bundled, to: temp)
                // A file copied out of a downloaded app keeps its quarantine flag, and the game would not load it
                removexattr(temp.path, "com.apple.quarantine", 0)
                // A new file renamed over the old one: overwriting a library in place leaves macOS with the old code
                // signature cached for the file
                if fm.fileExists(atPath: target.path) {
                    _ = try fm.replaceItemAt(target, withItemAt: temp)
                } else {
                    try fm.moveItem(at: temp, to: target)
                }
            }
            result = "Installed in " + editions.map(\.name).joined(separator: " and ") + ". Start RS Re-ARMed to use it."
            done = true
        } catch {
            result = "Install failed: \(error.localizedDescription)"
        }
        refresh()
        message = result
        return done
    }

    func uninstall() {
        guard !gameIsRunning() else { message = "Quit RS Re-ARMed first."; return }
        let fm = FileManager.default
        var result: String
        do {
            for edition in editions where fm.fileExists(atPath: installedURL(edition.folder).path) {
                try fm.removeItem(at: installedURL(edition.folder))
            }
            result = "Removed. RS Re-ARMed starts without the mod; your songs are untouched."
        } catch {
            result = "Remove failed: \(error.localizedDescription)"
        }
        refresh()
        message = result
    }

    func setExtendedTones(_ on: Bool) {
        if saveSetting("extended_tones", on) { extendedTones = on }
    }

    func setHideDuplicates(_ on: Bool) {
        if saveSetting("hide_duplicate_feedpaks", on) { hideDuplicates = on }
    }

    // The setting written into the file, its other lines kept: true, or false with the message why not
    private func saveSetting(_ name: String, _ on: Bool) -> Bool {
        let old = (try? String(contentsOf: settingsURL, encoding: .utf8)) ?? ""
        do {
            try FileManager.default.createDirectory(at: home, withIntermediateDirectories: true)
            try Self.setting(name, on ? "on" : "off", in: old).write(to: settingsURL, atomically: true, encoding: .utf8)
            message = "RS Re-ARMed uses this from its next start."
            return true
        } catch {
            message = "The setting could not be saved: \(error.localizedDescription)"
            return false
        }
    }

    // A "name = value" line's value is on (on, 1, true, yes), as the mod reads it; `default` without the line
    nonisolated static func setting(_ name: String, in text: String, default otherwise: Bool = false) -> Bool {
        for line in text.split(whereSeparator: \.isNewline) {
            // (an empty value is a value, as the mod reads it: off)
            let parts = line.split(separator: "=", maxSplits: 1, omittingEmptySubsequences: false)
            guard parts.count == 2, parts[0].trimmingCharacters(in: .whitespaces).lowercased() == name else { continue }
            let value = parts[1].split(whereSeparator: { " \t#;".contains($0) }).first.map { $0.lowercased() } ?? ""
            return ["on", "1", "true", "yes"].contains(value)
        }
        return otherwise
    }

    // text with the setting's line set to value (added when there is none), the other lines as they are
    nonisolated static func setting(_ name: String, _ value: String, in text: String) -> String {
        var lines = text.split(omittingEmptySubsequences: false, whereSeparator: \.isNewline).map(String.init)
        if lines.last == "" { lines.removeLast() }
        let line = "\(name) = \(value)"
        if let i = lines.firstIndex(where: {
            $0.split(separator: "=", maxSplits: 1).first?.trimmingCharacters(in: .whitespaces).lowercased() == name && $0.contains("=")
        }) {
            lines[i] = line
        } else {
            if lines.isEmpty { lines.append("# Re-ARMed Song Bridge's settings: the game reads them when it starts") }
            lines.append(line)
        }
        return lines.joined(separator: "\n") + "\n"
    }

    // Versions are major.minor.patch (VERSION); one that doesn't parse is never newer
    static func isNewer(_ version: String, than other: String) -> Bool {
        guard version.first?.isNumber == true else { return false }
        return version.compare(other, options: .numeric) == .orderedDescending
    }

    // The version tag the mod carries (sb_version_tag in src/songbridge.c); a mod from before it had one has none
    nonisolated static func version(of url: URL) -> String? {
        guard let data = try? Data(contentsOf: url, options: .mappedIfSafe),
              let r = data.range(of: versionMarker) else { return nil }
        let bytes = data[r.upperBound...].prefix(32).prefix { $0 != 0 }
        return String(decoding: bytes, as: UTF8.self)
    }

    nonisolated static func gameRunning() -> Bool {
        ["Rocksmith2014", "rs2014_lp"].contains { name in
            let p = Process()
            p.executableURL = URL(fileURLWithPath: "/usr/bin/pgrep")
            p.arguments = ["-x", name]
            p.standardOutput = FileHandle.nullDevice
            guard (try? p.run()) != nil else { return false }  // waiting for a process that never ran would raise
            p.waitUntilExit()
            return p.terminationStatus == 0
        }
    }
}
