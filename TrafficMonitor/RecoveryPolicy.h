#pragma once

// Each observation follows a separate 10-second wait. A long sleep or one
// delayed callback can never count as several failed probes.
class RecoveryPolicy
{
public:
    enum class Action { None, RestartUI, RestartMonitor };

    explicit RecoveryPolicy(bool recovered) : m_armed(!recovered) {}

    Action Observe(bool responsive, unsigned samples, bool paused)
    {
        const bool progress = samples != m_samples;
        m_samples = samples;
        if (paused)
        {
            m_ui_failures = m_idle_checks = m_healthy_checks = 0;
            return Action::None;
        }
        m_ui_failures = responsive ? 0 : m_ui_failures + 1;
        m_idle_checks = progress ? 0 : m_idle_checks + 1;
        if (!m_armed)
        {
            // Require a minute of healthy operation before another automatic
            // restart. The longest configurable sampling interval is 30 seconds.
            if (!responsive || m_idle_checks >= 4 || !samples)
                m_healthy_checks = 0;
            else if (++m_healthy_checks >= 6)
                m_armed = true;
            return Action::None;
        }
        if (m_ui_failures >= 10)
            return Action::RestartUI;
        if (m_idle_checks >= 15)
            return Action::RestartMonitor;
        return Action::None;
    }

private:
    bool m_armed;
    unsigned m_samples{}, m_ui_failures{}, m_idle_checks{}, m_healthy_checks{};
};
