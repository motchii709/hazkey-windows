#include "HazkeyClient.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <thread>

#pragma comment(lib, "Ws2_32.lib")

namespace hazkey_win {
namespace {

constexpr int kMaxResponseSize = 2 * 1024 * 1024;

bool sendAll(SOCKET socket, const char* data, size_t length) {
    size_t sent = 0;
    while (sent < length) {
        int result = send(socket, data + sent, static_cast<int>(length - sent), 0);
        if (result == SOCKET_ERROR) return false;
        sent += static_cast<size_t>(result);
    }
    return true;
}

bool recvAll(SOCKET socket, char* data, size_t length) {
    size_t received = 0;
    while (received < length) {
        int result = recv(socket, data + received, static_cast<int>(length - received), 0);
        if (result == SOCKET_ERROR || result == 0) return false;
        received += static_cast<size_t>(result);
    }
    return true;
}

std::wstring registryString(HKEY root, const wchar_t* key, const wchar_t* value) {
    HKEY handle = nullptr;
    if (RegOpenKeyExW(root, key, 0, KEY_READ, &handle) != ERROR_SUCCESS) return {};
    wchar_t buffer[MAX_PATH * 2] = {};
    DWORD size = sizeof(buffer);
    DWORD type = REG_SZ;
    std::wstring result;
    if (RegQueryValueExW(handle, value, nullptr, &type,
                         reinterpret_cast<LPBYTE>(buffer), &size) == ERROR_SUCCESS && type == REG_SZ) {
        result.assign(buffer, size / sizeof(wchar_t));
        if (!result.empty() && result.back() == L'\0') result.pop_back();
    }
    RegCloseKey(handle);
    return result;
}

// Reads the port file and strips line endings so the content can be compared
// across reads; empty when the file is missing or unreadable.
std::wstring readTrimmedFile(const std::wstring& path) {
    std::wstring text;
    FILE* file = _wfopen(path.c_str(), L"rt");
    if (!file) return text;
    wchar_t buffer[32] = {};
    if (fgetws(buffer, 32, file)) {
        text = buffer;
        while (!text.empty() &&
               (text.back() == L'\n' || text.back() == L'\r')) {
            text.pop_back();
        }
    }
    fclose(file);
    return text;
}

}  // namespace

HazkeyClient& HazkeyClient::instance() {
    static HazkeyClient client;
    return client;
}

std::wstring HazkeyClient::portFilePath() {
    wchar_t buffer[MAX_PATH] = {};
    DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
    std::wstring root;
    if (length > 0 && length < MAX_PATH) root = buffer;
    else {
        length = GetEnvironmentVariableW(L"TEMP", buffer, MAX_PATH);
        if (length > 0 && length < MAX_PATH) root = buffer;
    }
    if (root.empty()) return {};
    return root + L"\\hazkey\\runtime\\hazkey-server.port";
}

std::wstring HazkeyClient::serverExecutablePath() {
    std::wstring configured = registryString(HKEY_CURRENT_USER,
                                              L"Software\\Hazkey", L"ServerPath");
    if (!configured.empty()) return configured;

    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&HazkeyClient::instance), &module);
    wchar_t modulePath[MAX_PATH] = {};
    if (module && GetModuleFileNameW(module, modulePath, MAX_PATH) > 0) {
        std::wstring path(modulePath);
        size_t slash = path.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            return path.substr(0, slash + 1) + L"hazkey-server.exe";
        }
    }
    return L"hazkey-server.exe";
}

void HazkeyClient::startServer() {
    std::wstring executable = serverExecutablePath();
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    std::wstring command = L"\"" + executable + L"\"";
    if (CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

bool HazkeyClient::trySpawnServer() {
    auto now = std::chrono::steady_clock::now();
    // One spawn per cooldown: while the previously spawned server may still be
    // starting up, repeated CreateProcess calls only stack duplicate processes.
    if (haveLastSpawn_ && now - lastServerSpawn_ < std::chrono::seconds(10)) {
        return false;
    }
    startServer();
    lastServerSpawn_ = now;
    haveLastSpawn_ = true;
    return true;
}

bool HazkeyClient::connectToServer() {
    std::wstring portPath = portFilePath();
    if (portPath.empty()) return false;

    for (int attempt = 0; attempt < 20; ++attempt) {
        std::wstring portText = readTrimmedFile(portPath);

        if (portText.empty()) {
            // Nothing published yet: start the server (cooldown-limited) and
            // give it time to write the port file.
            if (!trySpawnServer()) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            continue;
        }

        // Parse defensively: a corrupt or partially written port file must not
        // crash the TSF keyboard thread (std::stoi would throw).
        errno = 0;
        wchar_t* end = nullptr;
        long parsedPort = std::wcstol(portText.c_str(), &end, 10);
        if (errno == 0 && end != portText.c_str()) {
            while (end && std::iswspace(*end)) ++end;
            if (!end || *end == L'\0') {
                if (parsedPort > 0 && parsedPort <= 65535) {
                    SOCKET socket = tryConnect(static_cast<int>(parsedPort));
                    if (socket != INVALID_SOCKET) {
                        socket_ = socket;
                        failedPortText_.clear();
                        samePortFailureCount_ = 0;
                        return true;
                    }
                    // A port was published but nothing is listening. Track
                    // consecutive failures of the same port before deleting
                    // the file: a server between bind and listen must not
                    // lose its freshly written port file.
                    if (portText == failedPortText_) {
                        ++samePortFailureCount_;
                    } else {
                        failedPortText_ = portText;
                        samePortFailureCount_ = 1;
                    }
                    if (samePortFailureCount_ >= 3 &&
                        readTrimmedFile(portPath) == portText &&
                        DeleteFileW(portPath.c_str())) {
                        if (!trySpawnServer()) return false;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(150));
                    continue;
                }
            }
        }

        // Unparsable port file: drop it so the next attempt restarts cleanly.
        if (DeleteFileW(portPath.c_str())) {
            if (!trySpawnServer()) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        } else {
            // Undeletable garbage will parse the same way every time.
            return false;
        }
    }
    return false;
}

SOCKET HazkeyClient::tryConnect(int port) {
    SOCKET socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket == INVALID_SOCKET) return INVALID_SOCKET;
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<u_short>(port));
    address.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (::connect(socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR) {
        closesocket(socket);
        return INVALID_SOCKET;
    }

    int timeout = 5000;
    setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    return socket;
}

bool HazkeyClient::ensureConnected() {
    if (socket_ != INVALID_SOCKET) return true;
    if (!wsaStarted_) {
        WSADATA data = {};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
        wsaStarted_ = true;
    }
    return connectToServer();
}

bool HazkeyClient::transact(const std::string& request, Response& response) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!ensureConnected()) {
            // A second connectToServer right after a failed one cannot
            // succeed faster; leave the retry for send/recv failures only.
            return false;
        }

        uint32_t length = htonl(static_cast<uint32_t>(request.size()));
        // A failed sendAll leaves at most a partial frame, which the server
        // discards when the socket is reset, so retrying on a fresh
        // connection cannot duplicate the request.
        if (!sendAll(socket_, reinterpret_cast<const char*>(&length), sizeof(length)) ||
            !sendAll(socket_, request.data(), request.size())) {
            reset();
            continue;
        }

        // The request was fully transmitted. Requests such as InputChar,
        // DeleteLeft and PrefixComplete are not idempotent, so a retry after
        // a mid-transaction timeout could duplicate input; fail instead.
        uint32_t responseLength = 0;
        if (!recvAll(socket_, reinterpret_cast<char*>(&responseLength), sizeof(responseLength))) {
            reset();
            return false;
        }
        responseLength = ntohl(responseLength);
        if (responseLength == 0 || responseLength > kMaxResponseSize) {
            reset();
            return false;
        }

        std::string bytes(responseLength, '\0');
        if (!recvAll(socket_, bytes.data(), bytes.size())) {
            reset();
            return false;
        }
        response = decodeResponse(bytes);
        return true;
    }
    return false;
}

void HazkeyClient::reset() {
    if (socket_ != INVALID_SOCKET) {
        closesocket(socket_);
        socket_ = INVALID_SOCKET;
    }
}

}  // namespace hazkey_win
