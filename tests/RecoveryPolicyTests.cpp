// Run from a Visual Studio developer prompt with cl /EHsc tests/RecoveryPolicyTests.cpp
#include "../TrafficMonitor/RecoveryPolicy.h"
#include <cassert>

int main()
{
    using Action = RecoveryPolicy::Action;
    RecoveryPolicy policy(false);

    // Even the 30-second sampling interval must not trigger a restart.
    for (unsigned i = 0; i < 120; ++i)
        assert(policy.Observe(true, i / 3, false) == Action::None);

    // A responsive probe after a transient hang resets the UI counter.
    for (unsigned i = 1; i < 10; ++i)
        assert(policy.Observe(false, 40, false) == Action::None);
    assert(policy.Observe(true, 41, false) == Action::None);
    for (unsigned i = 1; i < 10; ++i)
        assert(policy.Observe(false, 41 + i, false) == Action::None);
    assert(policy.Observe(false, 51, false) == Action::RestartUI);

    // Suppress recovery during updates and shutdown, even if both threads stall.
    for (unsigned i = 0; i < 30; ++i)
        assert(policy.Observe(false, 51, true) == Action::None);
    for (unsigned i = 1; i < 15; ++i)
        assert(policy.Observe(true, 51, false) == Action::None);
    assert(policy.Observe(true, 51, false) == Action::RestartMonitor);

    // A replacement must demonstrate healthy operation before it can restart.
    RecoveryPolicy recovered(true);
    for (unsigned i = 0; i < 120; ++i)
        assert(recovered.Observe(false, 0, false) == Action::None);
    for (unsigned i = 0; i < 9; ++i)
        assert(recovered.Observe(true, 1 + i / 3, false) == Action::None);
    for (unsigned i = 0; i < 9; ++i)
        assert(recovered.Observe(false, 4, false) == Action::None);
    assert(recovered.Observe(false, 4, false) == Action::RestartUI);
}
