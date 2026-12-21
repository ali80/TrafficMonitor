#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

// Credits the traffic of local proxy programs (xray, Proxifier, ...) to the programs that use them.
//
// A program that uses a local proxy only talks to 127.0.0.1; the proxy does the talking to the internet, so counting
// by process shows the whole traffic under the proxy. This class matches the bytes a proxy exchanges with the network
// against the bytes it exchanges with other programs over loopback connections:
//
//   firefox  <-- loopback -->  xray  <-- network
//   claude   <-- loopback -->  Proxifier  <-- loopback -->  xray  <-- network
//
// Bytes are only moved, never made up: what is credited to the programs and what stays with the proxy (protocol
// overhead, its own traffic) always add up to what the proxies exchanged with the network.
//
// Only the standard library is used here, see tests/ProxyAttributionTests.cpp. Not thread safe.
class ProxyAttribution
{
public:
    using Pid = std::uint32_t;

    struct Bytes
    {
        std::uint64_t down{};
        std::uint64_t up{};
        bool Empty() const { return down == 0 && up == 0; }
    };
    using PidBytes = std::unordered_map<Pid, Bytes>;

    // A loopback connection, identified by its two ports in either order: both ends report events for it, and the
    // process at an end is only known from the events of that end
    struct FlowKey
    {
        std::uint16_t port_low{};
        std::uint16_t port_high{};
        bool udp{};

        FlowKey() = default;
        FlowKey(std::uint16_t a, std::uint16_t b, bool is_udp) : port_low((std::min)(a, b)), port_high((std::max)(a, b)), udp(is_udp) {}
        bool operator==(const FlowKey& other) const { return port_low == other.port_low && port_high == other.port_high && udp == other.udp; }
    };
    struct FlowKeyHash
    {
        std::size_t operator()(const FlowKey& key) const
        {
            return std::hash<std::uint64_t>()((std::uint64_t(key.port_low) << 17) | (std::uint64_t(key.port_high) << 1) | std::uint64_t(key.udp));
        }
    };

    // Loopback bytes since the last Tick
    struct FlowEnd
    {
        Pid pid{};
        std::uint64_t sent{};
        std::uint64_t received{};
    };
    using Loopback = std::unordered_map<FlowKey, std::vector<FlowEnd>, FlowKeyHash>;

    static void Add(Loopback& loopback, const FlowKey& key, Pid pid, bool send, std::uint64_t size)
    {
        auto& ends = loopback[key];
        auto it = std::find_if(ends.begin(), ends.end(), [&](const FlowEnd& end) { return end.pid == pid; });
        if (it == ends.end())
        {
            ends.push_back(FlowEnd{ pid });
            it = ends.end() - 1;
        }
        (send ? it->sent : it->received) += size;
    }

    // Call once per update.
    // network: what every process exchanged with the network since the last call
    // is_proxy: whether a process is a proxy program
    // server_of: which process of a connection between two proxies accepts connections on one of its ports (0: unknown)
    // Returns the traffic by process after crediting.
    PidBytes Tick(const PidBytes& network, const Loopback& loopback,
        const std::function<bool(Pid)>& is_proxy, const std::function<Pid(const FlowKey&, Pid, Pid)>& server_of)
    {
        PidBytes result;
        for (const auto& [pid, bytes] : network)
        {
            if (is_proxy(pid))
            {
                Proxy& proxy = m_proxies[pid];
                proxy.pool.down += bytes.down;
                proxy.pool.up += bytes.up;
                proxy.idle_ticks = 0;
            }
            else
            {
                Move(result[pid], bytes);
            }
        }
        ReadFlows(loopback, is_proxy, server_of);
        Match(result);
        Release(result);
        return result;
    }

    void Clear()
    {
        m_flows.clear();
        m_proxies.clear();
    }

    std::size_t FlowCount() const { return m_flows.size(); }

private:
    static constexpr int MAX_CHAIN = 4;             // proxies behind each other
    static constexpr int UNRESOLVED_TICKS = 5;      // how long to wait for the other end of a connection to show up
    static constexpr int FLOW_KEEP_TICKS = 600;
    static constexpr int PROXY_KEEP_TICKS = 60;

    struct Flow
    {
        Pid pids[2]{};
        int known{};                // number of entries used in pids
        std::uint64_t to[2]{};      // bytes that arrived at pids[i] and are not used yet
        std::uint64_t from[2]{};    // bytes that pids[i] sent and are not used yet
        int idle_ticks{};
        int unresolved_ticks{};
    };

    struct Proxy
    {
        Bytes pool;                             // exchanged with the network, not credited yet
        std::unordered_map<Pid, Bytes> claims;  // exchanged with its clients, not matched yet
        int idle_ticks{};
    };

    std::unordered_map<FlowKey, Flow, FlowKeyHash> m_flows;
    std::unordered_map<Pid, Proxy> m_proxies;

    static void Move(Bytes& to, const Bytes& bytes)
    {
        to.down += bytes.down;
        to.up += bytes.up;
    }

    void ReadFlows(const Loopback& loopback, const std::function<bool(Pid)>& is_proxy,
        const std::function<Pid(const FlowKey&, Pid, Pid)>& server_of)
    {
        for (auto it = m_flows.begin(); it != m_flows.end();)
        {
            if (++it->second.idle_ticks > FLOW_KEEP_TICKS)
                it = m_flows.erase(it);
            else
                ++it;
        }

        for (const auto& [key, ends] : loopback)
        {
            Flow& flow = m_flows[key];
            flow.idle_ticks = 0;
            const bool reused = flow.known == 2 && std::any_of(ends.begin(), ends.end(),
                [&](const FlowEnd& end) { return end.pid != flow.pids[0] && end.pid != flow.pids[1]; });
            if (reused)
                flow = Flow();      // the ports are used by other processes now
            for (const FlowEnd& end : ends)
            {
                int index = 0;
                while (index < flow.known && flow.pids[index] != end.pid)
                    index++;
                if (index == 2)
                    continue;       // reused since the last tick: a third process
                if (index == flow.known)
                {
                    flow.pids[index] = end.pid;
                    flow.known++;
                }
                flow.from[index] += end.sent;
                flow.to[index] += end.received;
            }

            if (flow.known < 2)
            {
                // The other end has not reported anything yet, or both ends are the same process
                if (++flow.unresolved_ticks > UNRESOLVED_TICKS)
                    flow.from[0] = flow.to[0] = 0;
                continue;
            }
            flow.unresolved_ticks = 0;

            const bool proxy0 = is_proxy(flow.pids[0]);
            const bool proxy1 = is_proxy(flow.pids[1]);
            // Both ends report the same bytes; take the larger number in case an end missed some
            const std::uint64_t bytes01 = (std::max)(flow.from[0], flow.to[1]);
            const std::uint64_t bytes10 = (std::max)(flow.from[1], flow.to[0]);
            flow.from[0] = flow.from[1] = flow.to[0] = flow.to[1] = 0;
            if (!proxy0 && !proxy1)
                continue;

            int server = proxy0 ? 0 : 1;
            if (proxy0 && proxy1)
            {
                const Pid server_pid = server_of(key, flow.pids[0], flow.pids[1]);
                if (server_pid == flow.pids[0])
                    server = 0;
                else if (server_pid == flow.pids[1])
                    server = 1;
                else
                    continue;
            }
            Bytes& claim = m_proxies[flow.pids[server]].claims[flow.pids[1 - server]];
            claim.down += (server == 0 ? bytes01 : bytes10);
            claim.up += (server == 0 ? bytes10 : bytes01);
        }
    }

    // Gives the clients of a proxy their share of one direction of its traffic
    template<std::uint64_t Bytes::* Direction>
    bool MatchDirection(Pid pid, PidBytes& result)
    {
        Proxy& proxy = m_proxies[pid];
        std::uint64_t total{};
        for (const auto& claim : proxy.claims)
            total += claim.second.*Direction;
        const std::uint64_t matched = (std::min)(total, proxy.pool.*Direction);
        if (matched == 0)
            return false;

        std::uint64_t left = matched;       // still to be handed out
        std::uint64_t claims_left = total;
        std::vector<std::pair<Pid, std::uint64_t>> shares;
        for (auto& claim : proxy.claims)
        {
            const std::uint64_t claimed = claim.second.*Direction;
            if (claimed == 0)
                continue;
            // The last one gets exactly what is left, so nothing is lost to rounding
            const std::uint64_t share = (claimed == claims_left) ? left :
                (std::min)((std::min)(left, claimed), static_cast<std::uint64_t>(static_cast<double>(left) * claimed / claims_left));
            claims_left -= claimed;
            left -= share;
            claim.second.*Direction -= (std::min)(claimed, share);
            shares.emplace_back(claim.first, share);
        }
        proxy.pool.*Direction -= matched - left;
        for (const auto& [client, share] : shares)
        {
            auto client_proxy = m_proxies.find(client);
            if (client_proxy != m_proxies.end() && client != pid)
                client_proxy->second.pool.*Direction += share;      // a proxy behind this one: goes on to its clients
            else
                result[client].*Direction += share;
        }
        return true;
    }

    void Match(PidBytes& result)
    {
        std::vector<Pid> pids;
        for (const auto& proxy : m_proxies)
            pids.push_back(proxy.first);
        for (int i = 0; i < MAX_CHAIN; i++)
        {
            bool moved = false;
            for (Pid pid : pids)
            {
                moved |= MatchDirection<&Bytes::down>(pid, result);
                moved |= MatchDirection<&Bytes::up>(pid, result);
            }
            if (!moved)
                break;
        }
    }

    // What could not be matched may only be early or late: a quarter of it is settled at every tick. Network bytes
    // stay with the proxy, claims without network bytes (local or LAN destinations) are dropped.
    void Release(PidBytes& result)
    {
        auto quarter = [](std::uint64_t value) { return (value + 3) / 4; };
        for (auto it = m_proxies.begin(); it != m_proxies.end();)
        {
            Proxy& proxy = it->second;
            const Bytes own{ quarter(proxy.pool.down), quarter(proxy.pool.up) };
            if (!own.Empty())
                Move(result[it->first], own);
            proxy.pool.down -= own.down;
            proxy.pool.up -= own.up;
            for (auto claim = proxy.claims.begin(); claim != proxy.claims.end();)
            {
                claim->second.down -= quarter(claim->second.down);
                claim->second.up -= quarter(claim->second.up);
                claim = claim->second.Empty() ? proxy.claims.erase(claim) : std::next(claim);
            }
            if (proxy.claims.empty() && proxy.pool.Empty() && ++proxy.idle_ticks > PROXY_KEEP_TICKS)
                it = m_proxies.erase(it);
            else
                ++it;
        }
    }
};
