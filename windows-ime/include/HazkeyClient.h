#pragma once

#include <winsock2.h>
#include <windows.h>

#include <chrono>
#include <mutex>
#include <string>

#include "HazkeyProtocol.h"

namespace hazkey_win {

class HazkeyClient {
public:
    static HazkeyClient& instance();

    bool transact(const std::string& request, Response& response);
    void reset();

    HazkeyClient(const HazkeyClient&) = delete;
    HazkeyClient& operator=(const HazkeyClient&) = delete;

private:
    HazkeyClient() = default;

    bool ensureConnected();
    bool connectToServer();
    // Spawns hazkey-server.exe at most once per cooldown window so a dead
    // server cannot turn into a process-spawning storm; false while cooling.
    bool trySpawnServer();
    // Opens a TCP connection to 127.0.0.1:port; INVALID_SOCKET on failure.
    static SOCKET tryConnect(int port);
    void startServer();
    static std::wstring portFilePath();
    static std::wstring serverExecutablePath();

    std::mutex mutex_;
    SOCKET socket_ = INVALID_SOCKET;
    bool wsaStarted_ = false;
    std::chrono::steady_clock::time_point lastServerSpawn_{};
    bool haveLastSpawn_ = false;
    // Consecutive failures to connect to the same published port. The port
    // file is only removed after several of them, so a server that is still
    // between bind and listen does not lose its port file.
    std::wstring failedPortText_;
    int samePortFailureCount_ = 0;
};

}  // namespace hazkey_win
