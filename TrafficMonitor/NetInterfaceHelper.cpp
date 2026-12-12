// Built without the precompiled header: see NetInterfaceHelper.h
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <cstring>
#include "NetInterfaceHelper.h"

#pragma comment(lib, "iphlpapi.lib")

bool NetInterfaceHelper::GetInternetInterfaceIndex(unsigned long& if_index)
{
    DWORD index{};

    // IPv4: a public address (8.8.8.8), only used to look up the route
    sockaddr_in addr4{};
    addr4.sin_family = AF_INET;
    addr4.sin_addr.S_un.S_addr = 0x08080808;    // same in either byte order
    if (GetBestInterfaceEx(reinterpret_cast<sockaddr*>(&addr4), &index) == NO_ERROR && index != 0)
    {
        if_index = index;
        return true;
    }

    // IPv6-only networks: 2001:4860:4860::8888
    sockaddr_in6 addr6{};
    addr6.sin6_family = AF_INET6;
    const unsigned char v6[16] = { 0x20, 0x01, 0x48, 0x60, 0x48, 0x60, 0, 0, 0, 0, 0, 0, 0, 0, 0x88, 0x88 };
    std::memcpy(&addr6.sin6_addr, v6, sizeof(v6));
    if (GetBestInterfaceEx(reinterpret_cast<sockaddr*>(&addr6), &index) == NO_ERROR && index != 0)
    {
        if_index = index;
        return true;
    }
    return false;
}

bool NetInterfaceHelper::GetInterfaceOctets(unsigned long if_index, unsigned __int64& in_octets, unsigned __int64& out_octets)
{
    if (if_index == 0)
        return false;
    MIB_IF_ROW2 row{};
    row.InterfaceIndex = if_index;
    if (GetIfEntry2(&row) != NO_ERROR)
        return false;
    in_octets = row.InOctets;
    out_octets = row.OutOctets;
    return true;
}
