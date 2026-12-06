import Foundation

#if os(Windows)
import WinSDK
#endif

enum SocketError: Error {
    case pollFailed(Int32)
    case clientDisconnected(String)
    case readFailed(String, Int32)
    case incompleteRead(String)
    case messageTooLarge(UInt32)
    case writeFailed(String, Int32)
    case incompleteWrite(String)
}

private func isWouldBlock(_ error: Int32) -> Bool {
    #if os(Windows)
    return error == WSAEWOULDBLOCK
    #else
    return error == EAGAIN || error == EWOULDBLOCK
    #endif
}

private func lastSocketError() -> Int32 {
    #if os(Windows)
    return Int32(WSAGetLastError())
    #else
    return errno
    #endif
}

private func waitShort() {
    #if os(Windows)
    Thread.sleep(forTimeInterval: 0.01)
    #else
    usleep(10_000)
    #endif
}

func readData(from fd: Int32, count: Int) throws -> Data {
    var buffer = Data(count: count)
    var bytesRead = 0

    try buffer.withUnsafeMutableBytes { bufPtr in
        let baseAddress = bufPtr.baseAddress!.assumingMemoryBound(to: UInt8.self)

        while bytesRead < count {
            #if os(Windows)
            let socket = SOCKET(bitPattern: Int64(fd))
            let n = recv(socket, baseAddress.advanced(by: bytesRead), Int32(count - bytesRead), 0)
            #else
            let n = read(fd, baseAddress.advanced(by: bytesRead), count - bytesRead)
            #endif

            if n < 0 {
                let error = lastSocketError()
                if isWouldBlock(error) {
                    waitShort()
                    continue
                }
                throw SocketError.readFailed("Read failed", error)
            }
            if n == 0 {
                throw SocketError.clientDisconnected("Client disconnected while reading")
            }
            bytesRead += Int(n)
        }
    }

    if bytesRead < count {
        throw SocketError.incompleteRead("Failed to read all bytes")
    }

    return buffer
}

func writeData(to fd: Int32, data: Data) throws {
    var bytesWritten = 0

    try data.withUnsafeBytes { bufPtr in
        let baseAddress = bufPtr.baseAddress!.assumingMemoryBound(to: UInt8.self)

        while bytesWritten < data.count {
            #if os(Windows)
            let socket = SOCKET(bitPattern: Int64(fd))
            let n = send(socket, baseAddress.advanced(by: bytesWritten), Int32(data.count - bytesWritten), 0)
            #else
            let n = write(fd, baseAddress.advanced(by: bytesWritten), data.count - bytesWritten)
            #endif

            if n < 0 {
                let error = lastSocketError()
                if isWouldBlock(error) {
                    waitShort()
                    continue
                }
                throw SocketError.writeFailed("Write failed", error)
            }
            if n == 0 {
                throw SocketError.clientDisconnected("Client disconnected while writing")
            }
            bytesWritten += Int(n)
        }
    }

    if bytesWritten < data.count {
        throw SocketError.incompleteWrite("Failed to write all bytes")
    }
}
