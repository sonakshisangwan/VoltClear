#ifndef VOLTCLEAR_UDP_TRANSPORT_HPP
#define VOLTCLEAR_UDP_TRANSPORT_HPP

#include <cstddef>
#include <cstdint>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace voltclear {

#ifdef _WIN32
class WinsockSession {
public:
    WinsockSession() noexcept;
    ~WinsockSession() noexcept;

    WinsockSession(const WinsockSession&) = delete;
    WinsockSession& operator=(const WinsockSession&) = delete;
    WinsockSession(WinsockSession&&) = delete;
    WinsockSession& operator=(WinsockSession&&) = delete;

    bool ok() const noexcept { return initialized_; }

private:
    bool initialized_ = false;
};
#else
class WinsockSession {
public:
    WinsockSession() noexcept = default;
    ~WinsockSession() noexcept = default;

    WinsockSession(const WinsockSession&) = delete;
    WinsockSession& operator=(const WinsockSession&) = delete;

    bool ok() const noexcept { return true; }
};
#endif

class UdpSocket {
public:
#ifdef _WIN32
    using NativeHandle = SOCKET;
    static constexpr NativeHandle kInvalidHandle = INVALID_SOCKET;
#else
    using NativeHandle = int;
    static constexpr NativeHandle kInvalidHandle = -1;
#endif

    UdpSocket() noexcept = default;
    ~UdpSocket() noexcept;

    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    UdpSocket(UdpSocket&& other) noexcept;
    UdpSocket& operator=(UdpSocket&& other) noexcept;

    bool bind_local(
        const std::string& ip,
        uint16_t port,
        uint32_t recv_timeout_ms) noexcept;

    // Returns bytes received (>0), 0 on timeout/benign reset, or -1 on fatal error.
    int recv_datagram(
        uint8_t* buf,
        std::size_t max_len,
        sockaddr_in& sender_out) noexcept;

    bool send_datagram(
        const uint8_t* buf,
        std::size_t len,
        const sockaddr_in& dest) noexcept;

    void close() noexcept;
    bool is_open() const noexcept { return sock_ != kInvalidHandle; }

private:
    NativeHandle sock_ = kInvalidHandle;
};

}  // namespace voltclear

#endif  // VOLTCLEAR_UDP_TRANSPORT_HPP
