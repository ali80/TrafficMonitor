#pragma once
#include <string>
#include <vector>

// Per-program network usage, from a real-time ETW session on the Microsoft-Windows-Kernel-Network provider
// (its TCP/UDP send and receive events carry the process ID and the payload size).
//
// - Starting an ETW session needs administrator rights, so this only runs when the process is elevated
//   (the full edition runs as administrator; the Lite edition normally does not).
// - The ETW consumer runs on its own thread. Start() returns at once; Stop() waits at most a few seconds.
// - Traffic is grouped by program (executable path). Programs running as Windows services inside svchost.exe
//   are shown with the names of their services.
// - Sizes are TCP/UDP payload bytes (no IP/TCP headers), so the totals are a little lower than the adapter
//   counters. Loopback traffic (127.0.0.0/8, ::1) is ignored.
//
// Built without the MFC precompiled header (see AppNetMonitor.cpp), so this header only uses the standard library.
class CAppNetMonitor
{
public:
    enum class State
    {
        Stopped,        // not started (or turned off)
        NeedsAdmin,     // the process is not elevated
        Starting,
        Running,
        Failed,         // the ETW session could not be started (see GetLastErrorCode)
    };

    struct AppInfo
    {
        std::wstring key;               // grouping key (executable path, plus service names for svchost)
        std::wstring name;              // display name (executable file name, or "svchost.exe (service)")
        std::wstring path;              // full path of the executable (empty when it could not be found)
        unsigned __int64 down_speed{};  // bytes per second, over the last second
        unsigned __int64 up_speed{};
        unsigned __int64 avg_down_speed{};  // bytes per second, averaged over the last AVERAGE_SECONDS seconds
        unsigned __int64 avg_up_speed{};    // (steadier: used to rank programs and to show their speed)
        unsigned __int64 today_down{};  // bytes since midnight (local time)
        unsigned __int64 today_up{};
        unsigned __int64 TotalSpeed() const { return down_speed + up_speed; }
        unsigned __int64 AvgTotalSpeed() const { return avg_down_speed + avg_up_speed; }
        unsigned __int64 TodayTotal() const { return today_down + today_up; }
    };

    static CAppNetMonitor& Instance();

    // Starts monitoring in the background. today_file_path: where the totals of today are kept between runs.
    void Start(const std::wstring& today_file_path);
    // Stops the ETW session and its thread, and saves the totals of today.
    void Stop();
    // Call about once a second (from the monitor thread): computes the speeds and the totals of today.
    void Update();
    // Writes the totals of today to the file given to Start (also done every few minutes by Update and by Stop).
    void SaveToday();

    State GetState() const;
    unsigned long GetLastErrorCode() const;

    static const int AVERAGE_SECONDS = 5;

    // All programs seen today, sorted by average speed (download + upload), then by today's total.
    std::vector<AppInfo> GetApps() const;

private:
    CAppNetMonitor() = default;
    struct Impl;
    Impl* GetImpl() const;
};
