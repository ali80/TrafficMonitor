#pragma once

// Decides when the watchdog restarts the program.
// The taskbar window is a child of Explorer's taskbar, so while our UI thread hangs the taskbar hangs with it:
// a hang has to be noticed in seconds, not minutes.
//
// Each observation follows a separate wait of PROBE_INTERVAL_MS. A long sleep or one delayed callback can never
// count as several failed probes.
class RecoveryPolicy
{
public:
    enum class Action { None, RestartUI, RestartMonitor };

    static constexpr unsigned PROBE_INTERVAL_MS = 2000;
    static constexpr unsigned PROBE_TIMEOUT_MS = 1500;
    // Windows answers probes for a window at once after it has not responded for 5 seconds, so 6 failures in a row
    // take about 15 seconds
    static constexpr unsigned UI_FAILURES = 6;
    // Just after the computer wakes up everything is slow: allow twice as long for a minute
    static constexpr unsigned UI_FAILURES_AFTER_RESUME = 12;
    static constexpr unsigned RESUME_CHECKS = 30;
    // The longest configurable sampling interval is 30 seconds
    static constexpr unsigned IDLE_CHECKS = 75;             // 150 seconds without a new sample
    static constexpr unsigned HEALTHY_IDLE_CHECKS = 20;     // 40 seconds
    static constexpr unsigned HEALTHY_CHECKS = 30;          // a minute

    explicit RecoveryPolicy(bool recovered) : m_armed(!recovered) {}

    // The computer has just woken up (or this process was suspended)
    void Resumed()
    {
        m_ui_failures = m_idle_checks = m_healthy_checks = 0;
        m_resume_checks = RESUME_CHECKS;
    }

    Action Observe(bool responsive, unsigned samples, bool paused)
    {
        const bool progress = samples != m_samples;
        m_samples = samples;
        if (paused)
        {
            m_ui_failures = m_idle_checks = m_healthy_checks = 0;
            return Action::None;
        }
        const unsigned ui_limit = m_resume_checks > 0 ? UI_FAILURES_AFTER_RESUME : UI_FAILURES;
        if (m_resume_checks > 0)
            --m_resume_checks;
        m_ui_failures = responsive ? 0 : m_ui_failures + 1;
        m_idle_checks = progress ? 0 : m_idle_checks + 1;
        if (!m_armed)
        {
            // Require a minute of healthy operation before another automatic restart
            if (!responsive || m_idle_checks >= HEALTHY_IDLE_CHECKS || !samples)
                m_healthy_checks = 0;
            else if (++m_healthy_checks >= HEALTHY_CHECKS)
                m_armed = true;
            return Action::None;
        }
        if (m_ui_failures >= ui_limit)
            return Action::RestartUI;
        if (m_idle_checks >= IDLE_CHECKS)
            return Action::RestartMonitor;
        return Action::None;
    }

private:
    bool m_armed;
    unsigned m_samples{}, m_ui_failures{}, m_idle_checks{}, m_healthy_checks{}, m_resume_checks{};
};
