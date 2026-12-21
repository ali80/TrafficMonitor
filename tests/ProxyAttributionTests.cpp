// Built and run by tests/run.cmd
#undef NDEBUG
#include "../TrafficMonitor/ProxyAttribution.h"
#include <cassert>
#include <cstdio>
#include <random>

using A = ProxyAttribution;

namespace
{
    const A::Pid XRAY = 10, PROXIFIER = 20, FIREFOX = 30, CLAUDE = 40, SSH = 50;

    bool IsProxy(A::Pid pid) { return pid == XRAY || pid == PROXIFIER; }
    A::Pid ServerOf(const A::FlowKey&, A::Pid, A::Pid) { return XRAY; }

    // Bytes sent from one process to another over a loopback connection, as both ends report them
    void Send(A::Loopback& loopback, const A::FlowKey& flow, A::Pid from, A::Pid to, std::uint64_t size)
    {
        A::Add(loopback, flow, from, true, size);
        A::Add(loopback, flow, to, false, size);
    }

    struct Totals
    {
        A::PidBytes sum;
        void Add(const A::PidBytes& tick)
        {
            for (const auto& [pid, bytes] : tick)
            {
                sum[pid].down += bytes.down;
                sum[pid].up += bytes.up;
            }
        }
        std::uint64_t Down() const { std::uint64_t n{}; for (const auto& i : sum) n += i.second.down; return n; }
        std::uint64_t Up() const { std::uint64_t n{}; for (const auto& i : sum) n += i.second.up; return n; }
    };

    void Settle(A& a, Totals& totals)
    {
        for (int i = 0; i < 100; i++)
            totals.Add(a.Tick({}, {}, IsProxy, ServerOf));
    }
}

int main()
{
    const A::FlowKey firefox_xray(5000, 10808, false), claude_proxifier(6000, 6001, false), proxifier_xray(7000, 10808, false);

    {   // Without a proxy nothing changes
        A a;
        auto r = a.Tick({ { SSH, { 100, 200 } } }, {}, IsProxy, ServerOf);
        assert(r.size() == 1 && r[SSH].down == 100 && r[SSH].up == 200);
    }
    {   // Direct client: gets its bytes, the overhead stays with the proxy
        A a;
        Totals t;
        A::Loopback l;
        Send(l, firefox_xray, XRAY, FIREFOX, 1000);
        Send(l, firefox_xray, FIREFOX, XRAY, 100);
        t.Add(a.Tick({ { XRAY, { 1050, 120 } }, { FIREFOX, { 7, 3 } } }, l, IsProxy, ServerOf));
        assert(t.sum[FIREFOX].down == 1007 && t.sum[FIREFOX].up == 103);    // with what it did without the proxy
        Settle(a, t);
        assert(t.sum[XRAY].down == 50 && t.sum[XRAY].up == 20);
    }
    {   // Proxy behind a proxy
        A a;
        Totals t;
        A::Loopback l;
        Send(l, proxifier_xray, XRAY, PROXIFIER, 5000);
        Send(l, claude_proxifier, PROXIFIER, CLAUDE, 5000);
        Send(l, claude_proxifier, CLAUDE, PROXIFIER, 300);
        Send(l, proxifier_xray, PROXIFIER, XRAY, 300);
        Send(l, firefox_xray, XRAY, FIREFOX, 2000);
        t.Add(a.Tick({ { XRAY, { 7000, 300 } } }, l, IsProxy, ServerOf));
        Settle(a, t);
        assert(t.sum[CLAUDE].down == 5000 && t.sum[CLAUDE].up == 300);
        assert(t.sum[FIREFOX].down == 2000);
        assert(t.sum[PROXIFIER].Empty() && t.sum[XRAY].Empty());
    }
    {   // Nothing is made up: a client that got more than came from the network (local destination) is capped
        A a;
        Totals t;
        A::Loopback l;
        Send(l, firefox_xray, XRAY, FIREFOX, 1'000'000);
        t.Add(a.Tick({ { XRAY, { 10, 0 } } }, l, IsProxy, ServerOf));
        Settle(a, t);
        assert(t.Down() == 10 && t.sum[FIREFOX].down == 10);
    }
    {   // The other end of a connection reports a tick later
        A a;
        Totals t;
        A::Loopback l1, l2;
        A::Add(l1, firefox_xray, XRAY, true, 1000);
        t.Add(a.Tick({ { XRAY, { 1000, 0 } } }, l1, IsProxy, ServerOf));
        A::Add(l2, firefox_xray, FIREFOX, false, 1000);
        t.Add(a.Tick({}, l2, IsProxy, ServerOf));
        Settle(a, t);
        assert(t.sum[FIREFOX].down == 750 && t.sum[XRAY].down == 250);
    }
    {   // Reused ports: the new process is not credited with the old one's traffic
        A a;
        A::Loopback l1, l2;
        Send(l1, firefox_xray, XRAY, FIREFOX, 1000);
        a.Tick({ { XRAY, { 1000, 0 } } }, l1, IsProxy, ServerOf);
        Send(l2, firefox_xray, XRAY, CLAUDE, 500);
        auto r = a.Tick({ { XRAY, { 500, 0 } } }, l2, IsProxy, ServerOf);
        assert(r[CLAUDE].down == 500 && r[FIREFOX].down == 0);
    }
    {   // Loopback traffic between ordinary programs is ignored
        A a;
        A::Loopback l;
        Send(l, firefox_xray, CLAUDE, FIREFOX, 1000);
        auto r = a.Tick({}, l, IsProxy, ServerOf);
        assert(r.empty());
    }
    {   // Random traffic: what goes in comes out, and nearly all of it lands on the clients
        A a;
        Totals t;
        std::mt19937 random(1);
        std::uint64_t in_down{}, in_up{}, claude_down{};
        for (int tick = 0; tick < 5000; tick++)
        {
            A::Loopback l;
            const std::uint64_t c = random() % 3 ? random() % 5'000'000 : 0, f = random() % 100'000, up = random() % 10'000;
            Send(l, proxifier_xray, XRAY, PROXIFIER, c);
            Send(l, claude_proxifier, PROXIFIER, CLAUDE, c);
            Send(l, firefox_xray, XRAY, FIREFOX, f);
            Send(l, firefox_xray, FIREFOX, XRAY, up);
            const std::uint64_t down = c + f + (c + f) / 50, sent = up + 40;
            in_down += down;
            in_up += sent;
            claude_down += c;
            t.Add(a.Tick({ { XRAY, { down, sent } } }, l, IsProxy, ServerOf));
        }
        Settle(a, t);
        assert(t.Down() == in_down && t.Up() == in_up);
        assert(t.sum[CLAUDE].down <= claude_down && t.sum[CLAUDE].down > claude_down * 99 / 100);
    }
    {   // Old connections are forgotten
        A a;
        A::Loopback l;
        Send(l, firefox_xray, XRAY, FIREFOX, 1);
        a.Tick({}, l, IsProxy, ServerOf);
        assert(a.FlowCount() == 1);
        for (int i = 0; i < 700; i++)
            a.Tick({}, {}, IsProxy, ServerOf);
        assert(a.FlowCount() == 0);
    }
    puts("ProxyAttribution: ok");
}
