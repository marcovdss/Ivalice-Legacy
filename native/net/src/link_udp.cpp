#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <string.h>

#include "link.h"

namespace iln {

bool parse_address(const char* text, Address& out)
{
    uint32_t parts[4] = {}, port = 0;
    const char* at = text;
    auto number = [&at](uint32_t& value, uint32_t limit) {
        if (*at < '0' || *at > '9')
            return false;
        value = 0;
        while (*at >= '0' && *at <= '9') {
            value = value * 10 + static_cast<uint32_t>(*at++ - '0');
            if (value > limit)
                return false;
        }
        return true;
    };
    for (int i = 0; i < 4; ++i) {
        if ((i && *at++ != '.') || !number(parts[i], 255))
            return false;
    }
    if (*at == ':') {
        ++at;
        if (!number(port, 65535) || !port)
            return false;
    }
    if (*at)
        return false;
    out.host = parts[0] << 24 | parts[1] << 16 | parts[2] << 8 | parts[3];
    out.port = port ? port : ILN_PORT;
    return out.host != 0;
}

namespace udp {
namespace {

constexpr uint32_t LOOPBACK = 0x7F000001;
constexpr uint32_t ADAPTERS = 64;
constexpr uint32_t TARGETS = ADAPTERS + 2;
constexpr DWORD CONNRESET = _WSAIOW(IOC_VENDOR, 12);   // SIO_UDP_CONNRESET, missing from the headers

SOCKET g_socket = INVALID_SOCKET;
bool g_started = false;
Address g_targets[TARGETS];
uint32_t g_target_count = 0;

void add_target(uint32_t host)
{
    for (uint32_t i = 0; i < g_target_count; ++i)
        if (g_targets[i].host == host)
            return;
    if (g_target_count < TARGETS)
        g_targets[g_target_count++] = {host, ILN_PORT};
}

void add_broadcasts()
{
    add_target(0xFFFFFFFF);
    INTERFACE_INFO list[ADAPTERS];
    DWORD bytes = 0;
    if (WSAIoctl(g_socket, SIO_GET_INTERFACE_LIST, nullptr, 0, list, sizeof list, &bytes, nullptr, nullptr) != 0)
        return;
    for (DWORD i = 0; i < bytes / sizeof list[0]; ++i) {
        if (!(list[i].iiFlags & IFF_UP) || (list[i].iiFlags & IFF_LOOPBACK))
            continue;
        const uint32_t ip = ntohl(list[i].iiAddress.AddressIn.sin_addr.s_addr);
        const uint32_t mask = ntohl(list[i].iiNetmask.AddressIn.sin_addr.s_addr);
        if (ip && mask && mask != 0xFFFFFFFF)
            add_target(ip | ~mask);
    }
}

iln_reason open(uint32_t host, uint16_t port)
{
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
        return ILN_SOCKET;
    g_started = true;
    g_socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_socket == INVALID_SOCKET)
        return ILN_SOCKET;
    u_long nonblocking = 1;
    if (ioctlsocket(g_socket, FIONBIO, &nonblocking) != 0)
        return ILN_SOCKET;
    const int on = 1, buffer = 1 << 20;
    setsockopt(g_socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);
    setsockopt(g_socket, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on);
    setsockopt(g_socket, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&buffer), sizeof buffer);
    setsockopt(g_socket, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buffer), sizeof buffer);
    // Without this a peer that is gone makes the next receive fail.
    BOOL report = FALSE;
    DWORD bytes = 0;
    WSAIoctl(g_socket, CONNRESET, &report, sizeof report, nullptr, 0, &bytes, nullptr, nullptr);
    sockaddr_in at = {};
    at.sin_family = AF_INET;
    at.sin_port = htons(port);
    at.sin_addr.s_addr = htonl(host);
    if (bind(g_socket, reinterpret_cast<const sockaddr*>(&at), sizeof at) != 0) {
        const int error = WSAGetLastError();
        return error == WSAEADDRINUSE || error == WSAEACCES ? ILN_PORT_TAKEN : ILN_SOCKET;
    }
    return ILN_NONE;
}

}  // namespace

iln_reason host(bool local)
{
    const iln_reason reason = open(local ? LOOPBACK : INADDR_ANY, ILN_PORT);
    if (reason != ILN_NONE)
        close();
    return reason;
}

iln_reason join(bool local, const Address* target)
{
    g_target_count = 0;
    const bool near_by = local || (target && target->host >> 24 == 127);
    const iln_reason reason = open(near_by ? LOOPBACK : INADDR_ANY, 0);
    if (reason != ILN_NONE) {
        close();
        return reason;
    }
    if (target) {
        g_targets[g_target_count++] = *target;
    } else {
        add_target(LOOPBACK);
        if (!local)
            add_broadcasts();
    }
    return ILN_NONE;
}

void close()
{
    if (g_socket != INVALID_SOCKET)
        closesocket(g_socket);
    g_socket = INVALID_SOCKET;
    if (g_started)
        WSACleanup();
    g_started = false;
    g_target_count = 0;
}

bool send(const Address& to, const uint8_t* bytes, uint32_t len)
{
    sockaddr_in at = {};
    at.sin_family = AF_INET;
    at.sin_port = htons(static_cast<uint16_t>(to.port));
    at.sin_addr.s_addr = htonl(static_cast<uint32_t>(to.host));
    return sendto(g_socket, reinterpret_cast<const char*>(bytes), static_cast<int>(len), 0, reinterpret_cast<const sockaddr*>(&at),
                  sizeof at) == static_cast<int>(len);
}

int32_t receive(uint8_t* bytes, uint32_t cap, Address& from)
{
    sockaddr_in at = {};
    int size = sizeof at;
    const int got = recvfrom(g_socket, reinterpret_cast<char*>(bytes), static_cast<int>(cap), 0, reinterpret_cast<sockaddr*>(&at), &size);
    from = {ntohl(at.sin_addr.s_addr), ntohs(at.sin_port)};
    if (got > 0)
        return got;
    return got == 0 || WSAGetLastError() != WSAEWOULDBLOCK ? -1 : 0;
}

bool target(uint32_t index, Address& out)
{
    if (index >= g_target_count)
        return false;
    out = g_targets[index];
    return true;
}

}  // namespace udp
}  // namespace iln
