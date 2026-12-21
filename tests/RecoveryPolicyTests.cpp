// Run from a Visual Studio developer prompt with cl /EHsc /std:c++20 tests/RecoveryPolicyTests.cpp (CI runs it too)
#undef NDEBUG
#include "../TrafficMonitor/RecoveryPolicy.h"
#include <cassert>
#include <cstdio>

using Action = RecoveryPolicy::Action;
using P = RecoveryPolicy;

int main()
{
    {
        RecoveryPolicy policy(false);
        // Even the 30-second sampling interval (15 probes) must not trigger a restart
        unsigned samples = 0;
        for (unsigned i = 0; i < 600; ++i)
            assert(policy.Observe(true, samples = i / 15, false) == Action::None);

        // A responsive probe after a transient hang resets the UI counter
        for (unsigned i = 1; i < P::UI_FAILURES; ++i)
            assert(policy.Observe(false, ++samples, false) == Action::None);
        assert(policy.Observe(true, ++samples, false) == Action::None);
        for (unsigned i = 1; i < P::UI_FAILURES; ++i)
            assert(policy.Observe(false, ++samples, false) == Action::None);
        assert(policy.Observe(false, ++samples, false) == Action::RestartUI);

        // Suppress recovery during updates and shutdown, even if both threads stall
        for (unsigned i = 0; i < 200; ++i)
            assert(policy.Observe(false, samples, true) == Action::None);
        for (unsigned i = 1; i < P::IDLE_CHECKS; ++i)
            assert(policy.Observe(true, samples, false) == Action::None);
        assert(policy.Observe(true, samples, false) == Action::RestartMonitor);
    }
    {
        // After a resume the UI gets twice as long, but only for a minute
        RecoveryPolicy policy(false);
        unsigned samples = 1;
        policy.Observe(true, samples, false);
        for (unsigned i = 1; i < P::UI_FAILURES; ++i)
            assert(policy.Observe(false, ++samples, false) == Action::None);
        policy.Resumed();       // failures from before the sleep do not count
        for (unsigned i = 1; i < P::UI_FAILURES_AFTER_RESUME; ++i)
            assert(policy.Observe(false, ++samples, false) == Action::None);
        assert(policy.Observe(false, ++samples, false) == Action::RestartUI);

        policy.Resumed();
        for (unsigned i = 0; i < P::RESUME_CHECKS; ++i)
            assert(policy.Observe(true, ++samples, false) == Action::None);
        for (unsigned i = 1; i < P::UI_FAILURES; ++i)
            assert(policy.Observe(false, ++samples, false) == Action::None);
        assert(policy.Observe(false, ++samples, false) == Action::RestartUI);
    }
    {
        // A replacement must show a minute of healthy operation before it can restart
        RecoveryPolicy recovered(true);
        for (unsigned i = 0; i < 600; ++i)
            assert(recovered.Observe(false, 0, false) == Action::None);
        unsigned samples = 0;
        for (unsigned i = 0; i < P::HEALTHY_CHECKS; ++i)
            assert(recovered.Observe(true, ++samples, false) == Action::None);
        for (unsigned i = 1; i < P::UI_FAILURES; ++i)
            assert(recovered.Observe(false, ++samples, false) == Action::None);
        assert(recovered.Observe(false, ++samples, false) == Action::RestartUI);
    }
    puts("RecoveryPolicy: ok");
}
