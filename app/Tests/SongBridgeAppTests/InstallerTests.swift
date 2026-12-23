import XCTest
@testable import SongBridgeApp

// The installer on a made-up RS Re-ARMed folder: what it finds, installs, updates and removes.
@MainActor
final class InstallerTests: XCTestCase {
    private var root: URL!
    private var home: URL { root.appendingPathComponent("home") }
    private let fm = FileManager.default

    override func setUp() async throws {
        root = fm.temporaryDirectory.appendingPathComponent("songbridge-app-\(UUID().uuidString)")
        try fm.createDirectory(at: home, withIntermediateDirectories: true)
    }

    override func tearDown() async throws { try? fm.removeItem(at: root) }

    private func library(_ version: String?, _ name: String = "lib") throws -> URL {
        let url = root.appendingPathComponent(name + ".dylib")
        var data = Data([0xcf, 0xfa, 0xed, 0xfe]) + Data(repeating: 7, count: 100)
        if let version { data += Data("songbridge-version:\(version)".utf8) + Data([0]) + Data(repeating: 9, count: 20) }
        try data.write(to: url)
        return url
    }

    private func edition(_ path: String) throws {
        try fm.createDirectory(at: home.appendingPathComponent(path).appendingPathComponent("game/dlc"), withIntermediateDirectories: true)
    }

    private func installed(_ path: String) -> URL { home.appendingPathComponent(path).appendingPathComponent("mods/songbridge.dylib") }

    func testExtendedTonesSetting() throws {
        try edition("")
        let i = Installer(bundled: try library("1.2.3"), home: home, gameIsRunning: { false })
        i.refresh()
        XCTAssertFalse(i.extendedTones)
        i.setExtendedTones(true)
        XCTAssertTrue(i.extendedTones)
        XCTAssertEqual(try String(contentsOf: i.settingsURL, encoding: .utf8),
                       "# Re-ARMed Song Bridge's settings: the game reads them when it starts\nextended_tones = on\n")
        // other lines stay as they are; the mod's reading of a value
        try "# mine\nother = 1\n  Extended_Tones=yes # comment\n".write(to: i.settingsURL, atomically: true, encoding: .utf8)
        i.refresh()
        XCTAssertTrue(i.extendedTones)
        i.setExtendedTones(false)
        XCTAssertEqual(try String(contentsOf: i.settingsURL, encoding: .utf8), "# mine\nother = 1\nextended_tones = off\n")
        i.refresh()
        XCTAssertFalse(i.extendedTones)
    }

    func testHideDuplicatesSetting() throws {
        try edition("")
        let i = Installer(bundled: try library("1.2.3"), home: home, gameIsRunning: { false })
        i.refresh()
        XCTAssertTrue(i.hideDuplicates)  // on without the line, as the mod reads it
        i.setHideDuplicates(false)
        XCTAssertFalse(i.hideDuplicates)
        XCTAssertEqual(try String(contentsOf: i.settingsURL, encoding: .utf8),
                       "# Re-ARMed Song Bridge's settings: the game reads them when it starts\nhide_duplicate_feedpaks = off\n")
        i.refresh()
        XCTAssertFalse(i.hideDuplicates)
        // beside the other setting, which stays as it is
        i.setExtendedTones(true)
        i.setHideDuplicates(true)
        XCTAssertEqual(try String(contentsOf: i.settingsURL, encoding: .utf8),
                       "# Re-ARMed Song Bridge's settings: the game reads them when it starts\n"
                       + "hide_duplicate_feedpaks = on\nextended_tones = on\n")
        i.refresh()
        XCTAssertTrue(i.hideDuplicates && i.extendedTones)
        try "Hide_Duplicate_Feedpaks = no # comment\n".write(to: i.settingsURL, atomically: true, encoding: .utf8)
        i.refresh()
        XCTAssertFalse(i.hideDuplicates)
        try "hide_duplicate_feedpaks =\n".write(to: i.settingsURL, atomically: true, encoding: .utf8)
        i.refresh()
        XCTAssertFalse(i.hideDuplicates)  // (no value: not on, as the mod reads it)
    }

    func testNoGame() throws {
        let i = Installer(bundled: try library("1.2.3"), home: home, gameIsRunning: { false })
        i.refresh()
        XCTAssertEqual(i.state, .noRearmed)
        XCTAssertNil(i.songsFolder)
    }

    func testInstallIntoBothEditionsThenRemove() throws {
        try edition("")
        try edition("learn-play")
        let lib = try library("1.2.3")
        let i = Installer(bundled: lib, home: home, gameIsRunning: { false })
        i.refresh()
        XCTAssertEqual(i.state, .notInstalled)
        XCTAssertEqual(i.editionNames, ["Mac edition", "Learn & Play"])
        i.install()
        XCTAssertEqual(i.state, .installed("1.2.3"))
        XCTAssertTrue(fm.contentsEqual(atPath: installed("").path, andPath: lib.path))
        XCTAssertTrue(fm.contentsEqual(atPath: installed("learn-play").path, andPath: lib.path))
        XCTAssertFalse(fm.fileExists(atPath: installed("").path + ".new"))
        XCTAssertEqual(i.songsFolder?.path, home.appendingPathComponent("game/dlc").path)
        i.uninstall()
        XCTAssertEqual(i.state, .notInstalled)
        XCTAssertFalse(fm.fileExists(atPath: installed("").path))
        XCTAssertTrue(fm.fileExists(atPath: home.appendingPathComponent("game/dlc").path))  // the songs stay
    }

    func testOnlyLearnAndPlay() throws {
        try edition("learn-play")
        let i = Installer(bundled: try library("1.0.0"), home: home, gameIsRunning: { false })
        i.install()
        XCTAssertEqual(i.state, .installed("1.0.0"))
        XCTAssertFalse(fm.fileExists(atPath: installed("").path))
        XCTAssertEqual(i.songsFolder?.path, home.appendingPathComponent("learn-play/game/dlc").path)
    }

    func testUpdateAndNewer() throws {
        try edition("")
        try edition("learn-play")
        let old = Installer(bundled: try library("1.0.0", "old"), home: home, gameIsRunning: { false })
        old.install()
        let new = Installer(bundled: try library("1.10.0", "new"), home: home, gameIsRunning: { false })
        new.refresh()
        XCTAssertEqual(new.state, .updateAvailable("1.0.0"))  // 1.10.0 is newer than 1.0.0, by numbers
        new.install()
        XCTAssertEqual(new.state, .installed("1.10.0"))
        old.refresh()
        XCTAssertEqual(old.state, .newerInstalled("1.10.0"))  // never put the older over it
    }

    func testOneEditionLacksIt() throws {
        try edition("")
        let lib = try library("2.0.0")
        let i = Installer(bundled: lib, home: home, gameIsRunning: { false })
        i.install()
        try edition("learn-play")  // installed afterwards
        i.refresh()
        XCTAssertEqual(i.state, .partlyInstalled(have: ["Mac edition"], lack: ["Learn & Play"]))
        i.install()
        XCTAssertEqual(i.state, .installed("2.0.0"))
        try fm.removeItem(at: installed(""))
        i.refresh()
        XCTAssertEqual(i.state, .partlyInstalled(have: ["Learn & Play"], lack: ["Mac edition"]))
        let new = Installer(bundled: try library("2.1.0", "new"), home: home, gameIsRunning: { false })
        new.refresh()
        XCTAssertEqual(new.state, .updateAvailable("2.0.0"))  // the one there is older: an update, for both
        new.install()
        XCTAssertEqual(new.state, .installed("2.1.0"))
        try fm.removeItem(at: installed(""))
        i.refresh()
        XCTAssertEqual(i.state, .newerInstalled("2.1.0"))
    }

    func testAModFromBeforeVersions() throws {
        try edition("")
        try fm.createDirectory(at: installed("").deletingLastPathComponent(), withIntermediateDirectories: true)
        try fm.copyItem(at: try library(nil, "plain"), to: installed(""))
        let i = Installer(bundled: try library("0.1.0"), home: home, gameIsRunning: { false })
        i.refresh()
        XCTAssertEqual(i.state, .updateAvailable("unknown"))
    }

    func testNotWhileTheGameRuns() throws {
        try edition("")
        let i = Installer(bundled: try library("1.0.0"), home: home, gameIsRunning: { true })
        i.install()
        XCTAssertEqual(i.state, .notInstalled)
        XCTAssertEqual(i.message, "Quit RS Re-ARMed first.")
    }

    // --install [--home DIR], as RS Re-ARMed's installer runs it
    private func commandLine(_ bundled: URL?, running: Bool = false, _ arguments: [String]? = nil) -> CommandLineInstall? {
        CommandLineInstall.run(arguments ?? ["--install", "--home", home.path]) {
            Installer(bundled: bundled, home: $0, gameIsRunning: { running })
        }
    }

    func testCommandLineInstall() throws {
        try edition("")
        try edition("learn-play")
        let mod = try library("1.2.3")
        XCTAssertNil(commandLine(mod, []), "the app opens")
        XCTAssertNil(commandLine(mod, ["-NSShowNonLocalizedStrings", "YES"]))
        for wrong in [["--install", "--home"], ["--install", "--home", ""], ["--install", "--hom", "x"], ["--install", "x"]] {
            XCTAssertEqual(commandLine(mod, wrong)?.status, 2)
        }
        XCTAssertFalse(fm.fileExists(atPath: installed("").path))
        XCTAssertEqual(commandLine(mod), CommandLineInstall(
            status: 0, text: "Installed in Mac edition and Learn & Play. Start RS Re-ARMed to use it."))
        XCTAssertTrue(fm.contentsEqual(atPath: installed("").path, andPath: mod.path))
        XCTAssertTrue(fm.contentsEqual(atPath: installed("learn-play").path, andPath: mod.path))
        XCTAssertEqual(commandLine(mod)?.status, 0, "again: the same")
    }

    func testCommandLineInstallRefuses() throws {
        let mod = try library("1.2.3")
        XCTAssertEqual(commandLine(mod), CommandLineInstall(status: 1, text: "RS Re-ARMed is not installed in \(home.path)."))
        try edition("")
        XCTAssertEqual(commandLine(mod, running: true), CommandLineInstall(status: 1, text: "Quit RS Re-ARMed first."))
        XCTAssertEqual(commandLine(nil)?.status, 1)
        XCTAssertFalse(fm.fileExists(atPath: installed("").path))
    }

    func testANewerModStays() throws {
        try edition("")
        try edition("learn-play")
        let newer = try library("1.10.0", "newer"), mod = try library("1.9.0")
        try fm.createDirectory(at: installed("").deletingLastPathComponent(), withIntermediateDirectories: true)
        try fm.copyItem(at: newer, to: installed(""))
        XCTAssertEqual(commandLine(mod), CommandLineInstall(status: 0, text: "Version 1.10.0 is installed, newer than this app's: it stays."))
        XCTAssertEqual(Installer.version(of: installed("")), "1.10.0")
        XCTAssertEqual(Installer.version(of: installed("learn-play")), "1.9.0", "the edition without one gets the app's")
    }

    func testBuiltWithoutTheMod() throws {
        try edition("")
        let i = Installer(bundled: nil, home: home, gameIsRunning: { false })
        i.refresh()
        XCTAssertEqual(i.state, .noBundledLibrary)
    }
}
