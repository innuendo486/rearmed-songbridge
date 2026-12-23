import AppKit
import SwiftUI

// "Re-ARMed Song Bridge": puts the mod into RS Re-ARMed's mods folders, brings it up to date, takes it out again.
// With --install it does the install alone, with no window (CommandLineInstall.swift).
@main
enum Main {
    @MainActor static func main() {
        let arguments = Array(CommandLine.arguments.dropFirst())
        if let done = CommandLineInstall.run(arguments, installer: { Installer(home: $0) }) { done.exit() }
        SongBridgeApp.main()
    }
}

struct SongBridgeApp: App {
    @NSApplicationDelegateAdaptor private var delegate: AppDelegate
    @StateObject private var installer = Installer()

    var body: some Scene {
        Window("Re-ARMed Song Bridge", id: "main") {
            ContentView().environmentObject(installer)
        }
        .windowResizability(.contentSize)
    }
}

final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationDidFinishLaunching(_ notification: Notification) {
        // Run from `swift run` (no app bundle) as a regular app with a Dock icon and a key window
        NSApp.setActivationPolicy(.regular)
        NSApp.activate(ignoringOtherApps: true)
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

struct ContentView: View {
    @EnvironmentObject var installer: Installer

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text("Song Bridge").font(.title2.weight(.semibold))
            Text("Each edition of RS Re-ARMed plays the other platform's songs, and feedpak song packages (experimental), "
                + "straight from its dlc folder. Needs RS Re-ARMed 1.14.0 or later.")
                .fixedSize(horizontal: false, vertical: true)
                .foregroundStyle(.secondary)
            Divider()
            HStack(alignment: .firstTextBaseline) {
                Image(systemName: icon).foregroundStyle(tint)
                VStack(alignment: .leading, spacing: 4) {
                    Text(status)
                    if !installer.editionNames.isEmpty {
                        Text("Found: " + installer.editionNames.joined(separator: ", ")).font(.callout).foregroundStyle(.secondary)
                    }
                }
            }
            if installer.state != .noRearmed {
                Toggle(isOn: Binding(get: { installer.hideDuplicates }, set: { installer.setHideDuplicates($0) })) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Hide duplicate feedpaks")
                        Text("A feedpak is left out when the game already has a song with the same artist and title.")
                            .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                    }
                }
                Toggle(isOn: Binding(get: { installer.extendedTones }, set: { installer.setExtendedTones($0) })) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Feedpak tones past four (Tone_E to Tone_Z)")
                        Text("Needs rearmed-mods' Seven-String Guitar on RS Re-ARMed 1.22.0 or later; without it those "
                            + "tone changes are left out, as when this is off.")
                            .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                    }
                }
            }
            if let message = installer.message {
                Text(message).font(.callout).fixedSize(horizontal: false, vertical: true)
            }
            HStack {
                if let label = installLabel {
                    Button(label) { installer.install() }.keyboardShortcut(.defaultAction)
                }
                if canRemove {
                    Button("Remove") { installer.uninstall() }
                }
                Spacer()
                if let songs = installer.songsFolder {
                    Button("Show Songs Folder") { NSWorkspace.shared.open(songs) }
                        .help("Put .psarc archives and .feedpak packages here, or in a folder inside it.")
                }
            }
        }
        .padding(20)
        .frame(width: 520)
        .onAppear { installer.refresh() }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
            let message = installer.message
            installer.refresh()
            if message != nil { /* a result just shown stays until the next action */ }
        }
    }

    private var status: String {
        switch installer.state {
        case .noRearmed: return "RS Re-ARMed is not installed (no game in ~/Library/Application Support/RS Re-ARMed)."
        case .notInstalled: return "Not installed." + version(" This app has ")
        case .installed(let v): return "Installed, version \(v)."
        case .partlyInstalled(let have, let lack):
            return "Installed in \(have.joined(separator: " and ")), but not yet in \(lack.joined(separator: " and "))."
        case .updateAvailable(let v): return "Version \(v) is installed." + version(" This app has ")
        case .newerInstalled(let v): return "A newer version (\(v)) is installed than this app has." + version(" (", ")")
        case .noBundledLibrary: return "This app was built without the mod."
        }
    }

    private func version(_ before: String, _ after: String = ".") -> String {
        installer.bundledVersion.map { before + $0 + after } ?? ""
    }

    private var icon: String {
        switch installer.state {
        case .installed: return "checkmark.circle.fill"
        case .notInstalled, .partlyInstalled, .updateAvailable: return "arrow.down.circle.fill"
        default: return "exclamationmark.triangle.fill"
        }
    }

    private var tint: Color {
        switch installer.state {
        case .installed: return .green
        case .notInstalled, .partlyInstalled, .updateAvailable: return .accentColor
        default: return .orange
        }
    }

    private var installLabel: String? {
        switch installer.state {
        case .notInstalled, .partlyInstalled: return "Install"
        case .updateAvailable: return "Update"
        default: return nil
        }
    }

    private var canRemove: Bool {
        switch installer.state {
        case .installed, .partlyInstalled, .updateAvailable, .newerInstalled: return true
        default: return false
        }
    }
}
