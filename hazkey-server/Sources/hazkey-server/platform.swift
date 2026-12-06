import Foundation

/// Windows / POSIX の差分をまとめる薄いレイヤー。
/// Linux 版の挙動は変えず、Windows では既存の XDG 相当の場所を
/// %APPDATA% / %LOCALAPPDATA% 配下に置き換える。
enum HazkeyPlatform {
    static var isWindows: Bool {
        #if os(Windows)
        return true
        #else
        return false
        #endif
    }

    static func environment(_ key: String) -> String? {
        let value = ProcessInfo.processInfo.environment[key]
        return (value?.isEmpty ?? true) ? nil : value
    }

    static func directory(_ key: String, fallback: String) -> URL {
        if let value = environment(key) {
            return URL(fileURLWithPath: value, isDirectory: true)
        }
        return URL(fileURLWithPath: fallback, isDirectory: true)
    }

    static func configDirectory() -> URL {
        #if os(Windows)
        return directory("XDG_CONFIG_HOME", fallback: environment("APPDATA")
            ?? FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("AppData/Roaming").path)
            .appendingPathComponent("hazkey", isDirectory: true)
        #else
        return directory("XDG_CONFIG_HOME", fallback: FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent(".config").path)
            .appendingPathComponent("hazkey", isDirectory: true)
        #endif
    }

    static func dataDirectory() -> URL {
        #if os(Windows)
        return directory("XDG_DATA_HOME", fallback: environment("LOCALAPPDATA")
            ?? FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("AppData/Local").path)
            .appendingPathComponent("hazkey", isDirectory: true)
        #else
        return directory("XDG_DATA_HOME", fallback: FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent(".local/share").path)
            .appendingPathComponent("hazkey", isDirectory: true)
        #endif
    }

    static func stateDirectory() -> URL {
        #if os(Windows)
        return directory("XDG_STATE_HOME", fallback: environment("LOCALAPPDATA")
            ?? FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("AppData/Local").path)
            .appendingPathComponent("hazkey/state", isDirectory: true)
        #else
        return directory("XDG_STATE_HOME", fallback: FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent(".local/state").path)
            .appendingPathComponent("hazkey", isDirectory: true)
        #endif
    }

    static func cacheDirectory() -> URL {
        #if os(Windows)
        return directory("XDG_CACHE_HOME", fallback: environment("LOCALAPPDATA")
            ?? FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("AppData/Local").path)
            .appendingPathComponent("hazkey/cache", isDirectory: true)
        #else
        return directory("XDG_CACHE_HOME", fallback: FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent(".cache").path)
            .appendingPathComponent("hazkey", isDirectory: true)
        #endif
    }

    /// ソケット / ロックファイル / ポート番号ファイルを置くディレクトリ。
    static func runtimeDirectory() -> URL {
        #if os(Windows)
        // IME / 設定アプリと同じ場所を参照するため XDG ではなく LOCALAPPDATA を直接使う。
        let base = environment("LOCALAPPDATA")
            ?? FileManager.default.homeDirectoryForCurrentUser
                .appendingPathComponent("AppData/Local").path
        return URL(fileURLWithPath: base, isDirectory: true)
            .appendingPathComponent("hazkey/runtime", isDirectory: true)
        #else
        let uid = getuid()
        return directory("XDG_RUNTIME_DIR", fallback: "/tmp/hazkey-runtime-\(uid)")
        #endif
    }

    /// Windows では Unix ソケットの代わりに「ポート番号を書いたファイル」を使う。
    /// ファイル名は引数互換のため socketPath という名前のまま渡す。
    static func portFilePath() -> String {
        #if os(Windows)
        return runtimeDirectory().appendingPathComponent("hazkey-server.port").path
        #else
        return ""
        #endif
    }

    static func userIdentifier() -> String {
        #if os(Windows)
        return "windows"
        #else
        return String(getuid())
        #endif
    }
}
