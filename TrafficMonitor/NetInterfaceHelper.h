#pragma once

// Network interface queries that need the Winsock2/IP Helper headers.
// They live in their own source file (built without the MFC precompiled header),
// because MFC's headers pull in the old winsock.h, which conflicts with winsock2.h.
namespace NetInterfaceHelper
{
    // Gets the interface index (as in MIB_IFROW::dwIndex / IP_ADAPTER_INFO::Index) of the adapter
    // Windows uses to reach the internet, i.e. the one the default route goes through.
    // This is a routing-table lookup only: nothing is sent on the network.
    // Returns false when there is no route (no network connected).
    bool GetInternetInterfaceIndex(unsigned long& if_index);

    // Gets the 64-bit received/sent byte counters of an interface.
    // MIB_IFROW only has 32-bit counters, which wrap around every 4 GB.
    bool GetInterfaceOctets(unsigned long if_index, unsigned __int64& in_octets, unsigned __int64& out_octets);
}
