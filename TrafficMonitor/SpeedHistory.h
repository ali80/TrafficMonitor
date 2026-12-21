#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

// The speeds of the last 5 minutes, hour and day, for the speed graph. Each range has a fixed number of slots that
// hold the average speed of their time. Only kept in memory. Times are milliseconds of a clock that includes the time
// the computer was asleep (GetTickCount64), so a sleep shows as a gap.
//
// Only the standard library is used here, see tests/SpeedHistoryTests.cpp. Not thread safe.
class SpeedHistory
{
public:
    enum Range { RANGE_5_MINUTES, RANGE_HOUR, RANGE_DAY, RANGE_COUNT };

    struct Sample
    {
        bool valid{};               // false: nothing was measured at this time
        std::uint64_t down{};       // bytes per second
        std::uint64_t up{};
    };

    static std::uint64_t SlotTime(Range range) { return SLOTS[range].step; }    // milliseconds
    static std::size_t SlotCount(Range range) { return SLOTS[range].count; }

    SpeedHistory()
    {
        for (int i = 0; i < RANGE_COUNT; i++)
            m_slots[i].resize(SLOTS[i].count);
    }

    void Add(std::uint64_t now, std::uint64_t down, std::uint64_t up)
    {
        // With a long monitoring interval a sample is about all the time since the previous one
        const bool continues = m_last != 0 && now > m_last && now - m_last <= MAX_INTERVAL;
        for (int i = 0; i < RANGE_COUNT; i++)
        {
            const std::uint64_t slot = now / SLOTS[i].step;
            const std::uint64_t first = continues ? (std::min)(slot, m_last / SLOTS[i].step + 1) : slot;
            for (std::uint64_t n = first; n <= slot; n++)
            {
                Slot& s = m_slots[i][n % SLOTS[i].count];
                if (s.number != n || s.samples == 0)
                    s = Slot{ n };
                s.down += down;
                s.up += up;
                s.samples++;
            }
        }
        m_last = now;
    }

    // Oldest first; the last one is the current slot
    std::vector<Sample> Get(Range range, std::uint64_t now) const
    {
        const std::size_t count = SLOTS[range].count;
        const std::uint64_t last = now / SLOTS[range].step;
        std::vector<Sample> samples(count);
        for (std::size_t i = 0; i < count; i++)
        {
            const std::uint64_t age = count - 1 - i;
            if (age > last)
                continue;
            const Slot& s = m_slots[range][(last - age) % count];
            if (s.number == last - age && s.samples > 0)
                samples[i] = Sample{ true, s.down / s.samples, s.up / s.samples };
        }
        return samples;
    }

private:
    struct SlotSize { std::uint64_t step; std::size_t count; };
    static constexpr SlotSize SLOTS[RANGE_COUNT] = { { 1000, 300 }, { 10 * 1000, 360 }, { 5 * 60 * 1000, 288 } };
    static constexpr std::uint64_t MAX_INTERVAL = 40 * 1000;    // the longest monitoring interval is 30 seconds

    struct Slot
    {
        std::uint64_t number{};     // time / step
        std::uint64_t down{};       // sums
        std::uint64_t up{};
        std::uint32_t samples{};
    };
    std::vector<Slot> m_slots[RANGE_COUNT];
    std::uint64_t m_last{};
};
