#pragma once

#include <winsock2.h>
#include <windows.h>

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
    void startServer();
    static std::wstring portFilePath();
    static std::wstring serverExecutablePath();

    std::mutex mutex_;
    SOCKET socket_ = INVALID_SOCKET;
    bool wsaStarted_ = false;
};

}  // namespace hazkey_win
