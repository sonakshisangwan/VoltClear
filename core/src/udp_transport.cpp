#include "udp_transport.hpp"

#include <cerrno>
#include <cstring>

namespace voltclear {

#ifdef _WIN32
WinsockSession::WinsockSession() noexcept {
    WSADATA wsa{};
    initialized_ = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
}

WinsockSession::~WinsockSession() noexcept {
    if (initialized_) {
        WSACleanup();
    }
}
#endif

UdpSocket::~UdpSocket() noexcept {
    close();
}

UdpSocket::UdpSocket(UdpSocket&& other) noexcept
    : sock_(other.sock_) {
    other.sock_ = kInvalidHandle;
}

UdpSocket& UdpSocket::operator=(UdpSocket&& other) noexcept {
    if (this != &other) {
        close();
        sock_ = other.sock_;
        other.sock_ = kInvalidHandle;
    }
    return *this;
}

void UdpSocket::close() noexcept {
    if (sock_ != kInvalidHandle) {
#ifdef _WIN32
        closesocket(sock_);
#else
        ::close(sock_);
#endif
        sock_ = kInvalidHandle;
    }
}

bool UdpSocket::bind_local(
    const std::string& ip,
    uint16_t port,
    uint32_t recv_timeout_ms) noexcept {
    close();

    sock_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock_ == kInvalidHandle) {
        return false;
    }

    // Generous receive buffer to prevent burst drops on local loopback simulations.
    const int rcvbuf_bytes = 1024 * 1024;
#ifdef _WIN32
    setsockopt(sock_, SOL_SOCKET, SO_RCVBUF,
               reinterpret_cast<const char*>(&rcvbuf_bytes),
               static_cast<int>(sizeof(rcvbuf_bytes)));
#else
    setsockopt(sock_, SOL_SOCKET, SO_RCVBUF, &rcvbuf_bytes, sizeof(rcvbuf_bytes));
#endif

#ifdef _WIN32
    const DWORD timeout_ms = static_cast<DWORD>(recv_timeout_ms);
    if (setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&timeout_ms),
                   static_cast<int>(sizeof(timeout_ms))) == SOCKET_ERROR) {
        close();
        return false;
    }
#else
    struct timeval tv{};
    tv.tv_sec = static_cast<long>(recv_timeout_ms / 1000U);
    tv.tv_usec = static_cast<long>((recv_timeout_ms % 1000U) * 1000U);
    if (setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        close();
        return false;
    }
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
        close();
        return false;
    }

    if (bind(sock_, reinterpret_cast<const sockaddr*>(&addr),
             static_cast<int>(sizeof(addr))) != 0) {
        close();
        return false;
    }

    return true;
}

int UdpSocket::recv_datagram(
    uint8_t* buf,
    std::size_t max_len,
    sockaddr_in& sender_out) noexcept {
    if (sock_ == kInvalidHandle || buf == nullptr || max_len == 0) {
        return -1;
    }

    std::memset(&sender_out, 0, sizeof(sender_out));
#ifdef _WIN32
    int sender_len = static_cast<int>(sizeof(sender_out));
    const int n = recvfrom(
        sock_,
        reinterpret_cast<char*>(buf),
        static_cast<int>(max_len),
        0,
        reinterpret_cast<sockaddr*>(&sender_out),
        &sender_len);
    if (n == SOCKET_ERROR) {
        const int err = WSAGetLastError();
        if (err == WSAETIMEDOUT || err == WSAECONNRESET) {
            return 0;
        }
        return -1;
    }
    return n;
#else
    socklen_t sender_len = static_cast<socklen_t>(sizeof(sender_out));
    const ssize_t n = recvfrom(
        sock_,
        buf,
        max_len,
        0,
        reinterpret_cast<sockaddr*>(&sender_out),
        &sender_len);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return 0;
        }
        return -1;
    }
    return static_cast<int>(n);
#endif
}

bool UdpSocket::send_datagram(
    const uint8_t* buf,
    std::size_t len,
    const sockaddr_in& dest) noexcept {
    if (sock_ == kInvalidHandle || buf == nullptr || len == 0) {
        return false;
    }

#ifdef _WIN32
    const int sent = sendto(
        sock_,
        reinterpret_cast<const char*>(buf),
        static_cast<int>(len),
        0,
        reinterpret_cast<const sockaddr*>(&dest),
        static_cast<int>(sizeof(dest)));
    return sent == static_cast<int>(len);
#else
    const ssize_t sent = sendto(
        sock_,
        buf,
        len,
        0,
        reinterpret_cast<const sockaddr*>(&dest),
        static_cast<socklen_t>(sizeof(dest)));
    return sent == static_cast<ssize_t>(len);
#endif
}

}  // namespace voltclear
