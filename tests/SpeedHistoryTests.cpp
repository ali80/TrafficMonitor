// Built and run by tests/run.cmd
#undef NDEBUG
#include "../TrafficMonitor/SpeedHistory.h"
#include <cassert>
#include <cstdio>

using H = SpeedHistory;

int main()
{
    {   // One sample a second
        H h;
        std::uint64_t now = 1'000'000;
        for (int i = 0; i < 1000; i++)
            h.Add(now += 1000, i, 2 * i);
        auto s = h.Get(H::RANGE_5_MINUTES, now);
        assert(s.size() == 300 && s.back().valid && s.back().down == 999 && s.back().up == 1998);
        assert(s.front().valid && s.front().down == 700);
        auto hour = h.Get(H::RANGE_HOUR, now);
        assert(hour.size() == 360 && !hour.front().valid && hour[358].valid);
        assert(hour[358].down > 970 && hour[358].down < 999);       // the average of 10 seconds
    }
    {   // Samples every 30 seconds: no holes in between
        H h;
        std::uint64_t now = 5'000'000;
        for (int i = 0; i < 20; i++)
            h.Add(now += 30'000, 500, 5);
        for (const auto& sample : h.Get(H::RANGE_5_MINUTES, now))
            assert(sample.valid && sample.down == 500);
    }
    {   // Two samples a second are averaged
        H h;
        h.Add(10'000, 100, 0);
        h.Add(10'500, 300, 0);
        assert(h.Get(H::RANGE_5_MINUTES, 10'900).back().down == 200);
    }
    {   // A sleep leaves a gap, and old values do not come back a round later
        H h;
        std::uint64_t now = 2'000'000;
        for (int i = 0; i < 300; i++)
            h.Add(now += 1000, 7, 7);
        now += 290'000;
        h.Add(now, 9, 9);
        auto s = h.Get(H::RANGE_5_MINUTES, now);
        assert(s.back().down == 9 && !s[298].valid && !s[100].valid && s[0].valid && s[0].down == 7);
        for (const auto& sample : h.Get(H::RANGE_5_MINUTES, now + 400'000))
            assert(!sample.valid);
    }
    {   // Just after the clock started
        H h;
        h.Add(500, 1, 1);
        assert(h.Get(H::RANGE_DAY, 600).back().valid && !h.Get(H::RANGE_DAY, 600).front().valid);
    }
    puts("SpeedHistory: ok");
}
