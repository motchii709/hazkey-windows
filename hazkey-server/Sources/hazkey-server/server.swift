import Foundation

class HazkeyServer: SocketManagerDelegate {
    private let processManager: ProcessManager
    private var socketManager: SocketManager
    private var protocolHandler: ProtocolHandler?
    private var state: HazkeyServerState?

    private let runtimeDir: URL
    private let socketPath: String
    private let lockFilePath: String

    init() {
        let uid = HazkeyPlatform.userIdentifier()
        self.runtimeDir = HazkeyPlatform.runtimeDirectory()

        #if os(Windows)
        // Windows では AF_UNIX の代わりに TCP ポートをファイルで共有する。
        self.socketPath = HazkeyPlatform.portFilePath()
        #else
        self.socketPath = "\(runtimeDir.path)/hazkey-server.\(uid).sock"
        #endif
        self.lockFilePath = "\(runtimeDir.path)/hazkey-server.\(uid).lock"

        self.processManager = ProcessManager(lockFilePath: lockFilePath)
        self.socketManager = SocketManager(socketPath: socketPath)
        socketManager.delegate = self
    }

    func parseCommandLineArguments() -> Bool {
        let arguments = CommandLine.arguments
        for arg in arguments {
            if arg == "-r" || arg == "--replace" {
                return true
            }
        }
        return false
    }

    func start() throws {
        let forceRestart = parseCommandLineArguments()
        if !FileManager.default.fileExists(atPath: runtimeDir.path) {
            try FileManager.default.createDirectory(
                at: runtimeDir, withIntermediateDirectories: true,
                attributes: [FileAttributeKey.posixPermissions: 0o700])
        }
        do {
            try processManager.tryLock(force: forceRestart)
        } catch ProcessManagerError.anotherInstanceRunning {
            // already logged; expected exit
            return
        } catch {
            NSLog("Failed to start hazkey-server: \(error)")
            exit(1)
        }
        self.state = HazkeyServerState()
        self.protocolHandler = ProtocolHandler(state: self.state!)
        try socketManager.setupSocket()
        NSLog("start listening...")
        socketManager.startListening()
        let _ = state?.saveLearningData()
    }

    func socketManager(_ manager: SocketManager, didReceiveData data: Data, from clientFd: Int32)
        -> Data
    {
        guard let handler = protocolHandler else {
            NSLog("protocolHandler is nil! exiting...")
            exit(1)
        }
        return handler.processProto(data: data)
    }

    func socketManager(_ manager: SocketManager, clientDidConnect clientFd: Int32) {}

    func socketManager(_ manager: SocketManager, clientDidDisconnect clientFd: Int32) {}
}
