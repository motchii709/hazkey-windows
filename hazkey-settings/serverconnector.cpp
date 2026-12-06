#include "serverconnector.h"

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#include <qcontainerfwd.h>

#include <QCoreApplication>
#include <QDir>
#include <QMessageBox>
#include <QProcess>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

#include "qdir.h"
#include "qlogging.h"

static std::mutex transact_mutex;

#ifdef _WIN32
static std::wstring utf8ToWide(const std::string& value) {
    if (value.empty()) return {};
    int length = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, nullptr, 0);
    std::wstring result(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, result.data(), length);
    if (!result.empty() && result.back() == L'\0') result.pop_back();
    return result;
}

static bool ensureWsa() {
    static bool initialized = []() {
        WSADATA data = {};
        return WSAStartup(0x0202, &data) == 0;
    }();
    return initialized;
}

static void closeSocket(intptr_t socket) {
    closesocket(static_cast<SOCKET>(socket));
}
#else
static void closeSocket(intptr_t socket) {
    close(static_cast<int>(socket));
}
#endif

ServerConnector::ServerConnector() : session_socket_(-1) {}

ServerConnector::~ServerConnector() { endSession(); }

std::string ServerConnector::getSocketPath() {
#ifdef _WIN32
    wchar_t buffer[MAX_PATH] = {};
    DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
    std::wstring root;
    if (length > 0 && length < MAX_PATH) {
        root = buffer;
    } else {
        root = QDir::homePath().toStdWString() + L"\\AppData\\Local";
    }
    std::wstring path = root + L"\\hazkey\\runtime\\hazkey-server.port";
    int size = WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, nullptr, 0,
                                   nullptr, nullptr);
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, result.data(), size,
                        nullptr, nullptr);
    if (!result.empty() && result.back() == '\0') result.pop_back();
    return result;
#else
    const char* xdg_runtime_dir = std::getenv("XDG_RUNTIME_DIR");
    uid_t uid = getuid();
    std::string sockname = "hazkey-server." + std::to_string(uid) + ".sock";
    if (xdg_runtime_dir && xdg_runtime_dir[0] != '\0') {
        return std::string(xdg_runtime_dir) + "/" + sockname;
    } else {
        return "/tmp/" + sockname;
    }
#endif
}

bool writeAll(intptr_t sock, const void* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
#ifdef _WIN32
        int n = send(static_cast<SOCKET>(sock), (const char*)data + sent,
                     static_cast<int>(len - sent), 0);
        if (n == SOCKET_ERROR) return false;
#else
        ssize_t n = write(static_cast<int>(sock), (const char*)data + sent,
                          len - sent);
        if (n < 0) return false;
#endif
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool readAll(intptr_t sock, void* data, size_t len) {
    size_t received = 0;
    while (received < len) {
#ifdef _WIN32
        int n = recv(static_cast<SOCKET>(sock), (char*)data + received,
                     static_cast<int>(len - received), 0);
        if (n == SOCKET_ERROR || n == 0) return false;
#else
        ssize_t n = read(static_cast<int>(sock), (char*)data + received,
                         len - received);
        if (n < 0 || n == 0) return false;
#endif
        received += static_cast<size_t>(n);
    }
    return true;
}

intptr_t ServerConnector::createConnection() {
    constexpr int MAX_RETRIES = 8;
    constexpr int RETRY_INTERVAL_MS = 250;

#ifdef _WIN32
    if (!ensureWsa()) return -1;
    for (int attempt = 0; attempt < MAX_RETRIES; ++attempt) {
        std::string portText;
        const std::string portPath = getSocketPath();
        if (portPath.empty()) return -1;
        FILE* file = _wfopen(utf8ToWide(portPath).c_str(), L"rt");
        if (file) {
            char buffer[32] = {};
            if (fgets(buffer, sizeof(buffer), file)) portText = buffer;
            fclose(file);
        }
        if (!portText.empty()) {
            int port = std::atoi(portText.c_str());
            if (port > 0 && port <= 65535) {
                SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                if (sock != INVALID_SOCKET) {
                    sockaddr_in address = {};
                    address.sin_family = AF_INET;
                    address.sin_port = htons(static_cast<u_short>(port));
                    address.sin_addr.s_addr = inet_addr("127.0.0.1");
                    if (connect(sock, reinterpret_cast<sockaddr*>(&address),
                                sizeof(address)) == 0) {
                        return static_cast<intptr_t>(sock);
                    }
                    closesocket(sock);
                }
            }
        }
        if (attempt == 0) {
            QProcess::startDetached("hazkey-server.exe", {},
                                    QCoreApplication::applicationDirPath());
        } else if (attempt == 3) {
            QProcess::startDetached("hazkey-server.exe", {"-r"},
                                    QCoreApplication::applicationDirPath());
        }
        std::this_thread::sleep_for(
            std::chrono::milliseconds(RETRY_INTERVAL_MS));
    }
    return -1;
#else
    constexpr int ATTEMPT_TRY_START = 0;
    constexpr int ATTEMPT_TRY_START_FORCE = 3;
    for (int attempt = 0; attempt < MAX_RETRIES; ++attempt) {
        int sock = socket(AF_UNIX, SOCK_STREAM, 0);
        if (sock < 0) {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(RETRY_INTERVAL_MS));
            continue;
        }
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::string socketPath = getSocketPath();
        strncpy(addr.sun_path, socketPath.c_str(), sizeof(addr.sun_path) - 1);
        if (connect(sock, (sockaddr*)&addr, sizeof(addr)) == 0) {
            return static_cast<intptr_t>(sock);
        }
        closeSocket(sock);
        if (attempt == ATTEMPT_TRY_START) {
            QProcess::startDetached("hazkey-server", {}, "/");
        } else if (attempt == ATTEMPT_TRY_START_FORCE) {
            QProcess::startDetached("hazkey-server", {"-r"}, "/");
        }
        std::this_thread::sleep_for(
            std::chrono::milliseconds(RETRY_INTERVAL_MS));
    }
    return -1;
#endif
}

std::optional<hazkey::ResponseEnvelope> ServerConnector::transactOnSocket(
    intptr_t sock, const hazkey::RequestEnvelope& send_data) {
    std::string msg;
    if (!send_data.SerializeToString(&msg)) {
        return std::nullopt;
    }

    // write length
    uint32_t writeLen = htonl(msg.size());
    if (!writeAll(sock, &writeLen, 4)) {
        return std::nullopt;
    }

    // write data
    if (!writeAll(sock, msg.c_str(), msg.size())) {
        return std::nullopt;
    }

    // read response length
    uint32_t readLenBuf;
    if (!readAll(sock, &readLenBuf, 4)) {
        return std::nullopt;
    }

    uint32_t readLen = ntohl(readLenBuf);

    if (readLen > 2 * 1024 * 1024) {  // 2MB limit
        return std::nullopt;
    }

    // read response
    std::vector<char> buf(readLen);
    if (!readAll(sock, buf.data(), readLen)) {
        return std::nullopt;
    }

    hazkey::ResponseEnvelope resp;
    if (!resp.ParseFromArray(buf.data(), readLen)) {
        return std::nullopt;
    }

    return resp;
}

std::optional<hazkey::ResponseEnvelope> ServerConnector::transact(
    const hazkey::RequestEnvelope& send_data) {
    std::lock_guard<std::mutex> lock(transact_mutex);

    // Create new connection for each transaction
    intptr_t sock = createConnection();
    if (sock == -1) {
        return std::nullopt;
    }

    auto resp = transactOnSocket(sock, send_data);

    // Close connection after transaction
    closeSocket(sock);
    return resp;
}

bool ServerConnector::beginSession() {
    std::lock_guard<std::mutex> lock(transact_mutex);

    // Close existing session if any
    if (session_socket_ != -1) {
        closeSocket(session_socket_);
        session_socket_ = -1;
    }

    session_socket_ = createConnection();
    return session_socket_ != -1;
}

void ServerConnector::endSession() {
    std::lock_guard<std::mutex> lock(transact_mutex);

    if (session_socket_ != -1) {
        closeSocket(session_socket_);
        session_socket_ = -1;
    }
}

std::optional<hazkey::config::CurrentConfig>
ServerConnector::getConfigInSession() {
    std::lock_guard<std::mutex> lock(transact_mutex);

    if (session_socket_ == -1) {
        return std::nullopt;
    }

    hazkey::RequestEnvelope request;
    auto _ = request.mutable_get_config();
    auto response = transactOnSocket(session_socket_, request);
    if (response == std::nullopt) {
        return std::nullopt;
    }
    auto responseVal = response.value();
    if (responseVal.status() != hazkey::SUCCESS) {
        return std::nullopt;
    }
    if (!responseVal.has_current_config()) {
        return std::nullopt;
    }
    return responseVal.current_config();
}

bool ServerConnector::reloadZenzaiModelInSession() {
    std::lock_guard<std::mutex> lock(transact_mutex);

    if (session_socket_ == -1) {
        return false;
    }

    hazkey::RequestEnvelope request;
    auto _ = request.mutable_reload_zenzai_model();
    auto response = transactOnSocket(session_socket_, request);
    if (response == std::nullopt) {
        return false;
    }
    auto responseVal = response.value();
    return responseVal.status() == hazkey::SUCCESS;
}

std::optional<hazkey::config::CurrentConfig> ServerConnector::getConfig() {
    hazkey::RequestEnvelope request;
    auto _ = request.mutable_get_config();
    auto response = transact(request);
    if (response == std::nullopt) {
        return std::nullopt;
    }
    auto responseVal = response.value();
    if (responseVal.status() != hazkey::SUCCESS) {
        return std::nullopt;
    }
    if (!responseVal.has_current_config()) {
        return std::nullopt;
    }
    return responseVal.current_config();
}

void ServerConnector::setCurrentConfig(
    hazkey::config::CurrentConfig currentConfig) {
    hazkey::RequestEnvelope request;
    auto props = request.mutable_set_config();
    *props->mutable_profiles() = currentConfig.profiles();
    auto response = transact(request);
    if (response == std::nullopt) {
        return;
    }
    auto responseVal = response.value();
    if (responseVal.status() != hazkey::SUCCESS) {
        return;
    }
}

bool ServerConnector::clearAllHistory(const std::string& profileId) {
    hazkey::RequestEnvelope request;
    auto clearRequest = request.mutable_clear_all_history();
    clearRequest->set_profile_id(profileId);
    auto response = transact(request);
    if (response == std::nullopt) {
        return false;
    }
    auto responseVal = response.value();
    return responseVal.status() == hazkey::SUCCESS;
}

bool ServerConnector::reloadZenzaiModel() {
    hazkey::RequestEnvelope request;
    auto _ = request.mutable_reload_zenzai_model();
    auto response = transact(request);
    if (response == std::nullopt) {
        return false;
    }
    auto responseVal = response.value();
    return responseVal.status() == hazkey::SUCCESS;
}
