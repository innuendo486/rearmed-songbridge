import Foundation

// "Re-ARMed Song Bridge.app/Contents/MacOS/Re-ARMed Song Bridge" --install [--home DIR]: what Install does, with no
// window, for RS Re-ARMed's installer. DIR is RS Re-ARMed's folder, with the Mac edition's game/ and Learn & Play's
// learn-play/game/ (default ~/Library/Application Support/RS Re-ARMed). A newer mod than the app's stays.
// It exits with 0 when every edition there has the mod, the app's version or a newer one; 1 when not, with why on
// stderr; 2 for arguments it doesn't know. RS Re-ARMed's installer rests on these: keep them.
struct CommandLineInstall: Equatable {
    let status: Int32
    let text: String

    // nil: the arguments are not --install's, and the app opens
    @MainActor static func run(_ arguments: [String], installer make: (URL) -> Installer) -> CommandLineInstall? {
        guard arguments.first == "--install" else { return nil }
        var home = Installer.defaultHome
        switch arguments.count {
        case 1: break
        case 3 where arguments[1] == "--home" && !arguments[2].isEmpty:
            home = URL(fileURLWithPath: arguments[2], isDirectory: true)
        default: return CommandLineInstall(status: 2, text: "usage: --install [--home DIR]")
        }
        let installer = make(home)
        installer.refresh()
        switch installer.state {
        case .noRearmed: return CommandLineInstall(status: 1, text: "RS Re-ARMed is not installed in \(home.path).")
        case .noBundledLibrary: return CommandLineInstall(status: 1, text: "This app was built without the mod.")
        default: break
        }
        guard installer.install() else {
            return CommandLineInstall(status: 1, text: installer.message ?? "Install failed.")
        }
        if case .newerInstalled(let version) = installer.state {
            return CommandLineInstall(status: 0, text: "Version \(version) is installed, newer than this app's: it stays.")
        }
        return CommandLineInstall(status: 0, text: installer.message ?? "Installed.")
    }

    func exit() -> Never {
        FileHandle(fileDescriptor: status == 0 ? STDOUT_FILENO : STDERR_FILENO).write(Data((text + "\n").utf8))
        Foundation.exit(status)
    }
}
