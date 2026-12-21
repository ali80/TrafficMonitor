// Built without the precompiled header: see AppNetMonitor.h
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#include <tlhelp32.h>
#include <winsvc.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <mutex>
#include <atomic>
#include <unordered_map>
#include <map>
#include <algorithm>
#include "AppNetMonitor.h"

#pragma comment(lib, "advapi32.lib")

namespace
{
    // Microsoft-Windows-Kernel-Network {7DD42A49-5329-4832-8DFD-43D979153A88}
    const GUID KERNEL_NETWORK_PROVIDER = { 0x7dd42a49, 0x5329, 0x4832, { 0x8d, 0xfd, 0x43, 0xd9, 0x79, 0x15, 0x3a, 0x88 } };
    const ULONGLONG KERNEL_NETWORK_KEYWORD_IPV4 = 0x10;
    const ULONGLONG KERNEL_NETWORK_KEYWORD_IPV6 = 0x20;

    // One fixed name, so a session left behind by a crashed instance can be found and stopped
    const wchar_t SESSION_NAME[] = L"TrafficMonitor-AppNetworkUsage";

    const ULONGLONG SAVE_INTERVAL_MS = 5 * 60 * 1000;   // the totals of today are saved every 5 minutes
    const ULONGLONG PID_KEEP_MS = 10 * 1000;            // an exited process is forgotten 10 s after its last event
    const DWORD STOP_WAIT_MS = 3000;

    // Session properties with room for the session name after the struct, as StartTrace/ControlTrace want it
    struct SessionProperties
    {
        EVENT_TRACE_PROPERTIES props;
        wchar_t name[ARRAYSIZE(SESSION_NAME) + 1];

        void Init()
        {
            std::memset(this, 0, sizeof(*this));
            props.Wnode.BufferSize = sizeof(SessionProperties);
            props.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
            props.Wnode.ClientContext = 1;          // QueryPerformanceCounter time stamps
            props.LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
            props.BufferSize = 64;                  // KB
            props.MinimumBuffers = 4;
            props.MaximumBuffers = 32;
            props.FlushTimer = 1;                   // seconds
            props.LoggerNameOffset = offsetof(SessionProperties, name);
        }
    };

    std::wstring ToLower(std::wstring str)
    {
        for (auto& ch : str)
            ch = static_cast<wchar_t>(std::towlower(ch));
        return str;
    }

    std::wstring FileNameOf(const std::wstring& path)
    {
        size_t pos = path.find_last_of(L"\\/");
        return pos == std::wstring::npos ? path : path.substr(pos + 1);
    }

    bool IsProcessElevated()
    {
        bool elevated = false;
        HANDLE token = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        {
            TOKEN_ELEVATION elevation{};
            DWORD size = 0;
            if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size))
                elevated = (elevation.TokenIsElevated != 0);
            CloseHandle(token);
        }
        return elevated;
    }

    void GetToday(int& year, int& month, int& day)
    {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        year = st.wYear;
        month = st.wMonth;
        day = st.wDay;
    }
}

struct CAppNetMonitor::Impl
{
    struct Bytes
    {
        unsigned __int64 down{};
        unsigned __int64 up{};
    };

    struct App
    {
        std::wstring name;
        std::wstring path;
        Bytes today;
        Bytes interval;         // bytes since the previous Update
        Bytes speed;
        Bytes recent[CAppNetMonitor::AVERAGE_SECONDS];  // the last speeds (ring buffer), for avg_speed
        int recent_pos{};
        Bytes avg_speed;
    };

    struct PidEntry
    {
        HANDLE process{};       // kept open so that the PID cannot be reused while it is in this table
        std::wstring app_key;
        ULONGLONG last_seen{};
    };

    // ---- control (Start/Stop and the ETW thread) ----
    mutable std::mutex ctrl_mutex;
    HANDLE thread{};
    TRACEHANDLE session{};
    TRACEHANDLE trace{ INVALID_PROCESSTRACE_HANDLE };
    bool trace_closed{ true };
    bool stop_requested{ false };
    std::atomic<State> state{ State::Stopped };
    std::atomic<unsigned long> error_code{};

    // ---- written by the ETW callback, read by Update ----
    std::mutex pending_mutex;
    std::unordered_map<DWORD, Bytes> pending;     // PID -> bytes since the last Update

    // ---- the list for the UI ----
    // Has its own lock, only held while the list is copied. Update holds data_mutex while it asks the service manager
    // for names, flushes the ETW session and writes files; the UI thread must never wait for those (the taskbar
    // window is a child of Explorer's taskbar, which would hang with it).
    mutable std::mutex snapshot_mutex;
    std::vector<CAppNetMonitor::AppInfo> snapshot;

    // ---- owned by Update (monitor thread) ----
    mutable std::mutex data_mutex;
    std::map<std::wstring, App> apps;               // key -> app, everything seen today
    std::wstring today_file_path;
    int today_year{}, today_month{}, today_day{};
    bool today_loaded{ false };
    bool today_dirty{ false };
    ULONGLONG last_update{};
    ULONGLONG last_save{};

    std::unordered_map<DWORD, PidEntry> pids;       // only used by Update

    // ETW thread
    static DWORD WINAPI ThreadProc(LPVOID param);
    static VOID WINAPI OnEvent(PEVENT_RECORD record);
    void RunSession();
    void CloseTraceLocked();

    // Update helpers
    std::wstring ResolvePid(DWORD pid, ULONGLONG now, std::map<DWORD, std::wstring>* services, bool& services_loaded);
    static void LoadServiceNames(std::map<DWORD, std::wstring>& services);
    void CheckDateLocked();
    void LoadTodayLocked();
    void SaveTodayLocked();
    void BuildSnapshotLocked();
};

CAppNetMonitor& CAppNetMonitor::Instance()
{
    static CAppNetMonitor instance;
    return instance;
}

CAppNetMonitor::Impl* CAppNetMonitor::GetImpl() const
{
    // Never deleted: if the ETW thread does not stop in time at exit it is left running,
    // and it must still find this object (it lives until the process exits)
    static Impl* impl = new Impl();
    return impl;
}

////////////////////////////////////////////////////////////////////////////////////////
// ETW session

VOID WINAPI CAppNetMonitor::Impl::OnEvent(PEVENT_RECORD record)
{
    if (record == nullptr || record->UserContext == nullptr)
        return;
    if (!IsEqualGUID(record->EventHeader.ProviderId, KERNEL_NETWORK_PROVIDER))
        return;

    bool send{};
    bool ipv6{};
    switch (record->EventHeader.EventDescriptor.Id)
    {
    case 10: send = true;  ipv6 = false; break;     // TCPv4 data sent
    case 11: send = false; ipv6 = false; break;     // TCPv4 data received
    case 26: send = true;  ipv6 = true;  break;     // TCPv6 data sent
    case 27: send = false; ipv6 = true;  break;     // TCPv6 data received
    case 42: send = true;  ipv6 = false; break;     // UDPv4 datagram sent
    case 43: send = false; ipv6 = false; break;     // UDPv4 datagram received
    case 58: send = true;  ipv6 = true;  break;     // UDPv6 datagram sent
    case 59: send = false; ipv6 = true;  break;     // UDPv6 datagram received
    default: return;
    }

    // All of these events start with: UInt32 PID, UInt32 size, daddr, saddr (IPv4: 4 bytes each, IPv6: 16 bytes each)
    const unsigned char* data = static_cast<const unsigned char*>(record->UserData);
    const size_t addr_size = ipv6 ? 16 : 4;
    if (data == nullptr || record->UserDataLength < 8 + 2 * addr_size)
        return;
    DWORD pid{}, size{};
    std::memcpy(&pid, data, 4);
    std::memcpy(&size, data + 4, 4);
    if (size == 0)
        return;

    // Loopback traffic never reaches a network adapter: leave it out
    const unsigned char* daddr = data + 8;
    const unsigned char* saddr = data + 8 + addr_size;
    if (ipv6)
    {
        static const unsigned char loopback6[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
        if (std::memcmp(daddr, loopback6, 16) == 0 || std::memcmp(saddr, loopback6, 16) == 0)
            return;
    }
    else
    {
        if (daddr[0] == 127 || saddr[0] == 127)     // network byte order: first octet first
            return;
    }

    Impl* impl = static_cast<Impl*>(record->UserContext);
    std::lock_guard<std::mutex> lock(impl->pending_mutex);
    Bytes& bytes = impl->pending[pid];
    if (send)
        bytes.up += size;
    else
        bytes.down += size;
}

DWORD WINAPI CAppNetMonitor::Impl::ThreadProc(LPVOID param)
{
    static_cast<Impl*>(param)->RunSession();
    return 0;
}

void CAppNetMonitor::Impl::CloseTraceLocked()
{
    if (!trace_closed && trace != INVALID_PROCESSTRACE_HANDLE)
        CloseTrace(trace);      // makes a running ProcessTrace return
    trace_closed = true;
    trace = INVALID_PROCESSTRACE_HANDLE;
}

void CAppNetMonitor::Impl::RunSession()
{
    auto fail = [&](ULONG err)
    {
        error_code = err;
        state = State::Failed;
    };

    SessionProperties props;
    {
        std::lock_guard<std::mutex> lock(ctrl_mutex);
        if (stop_requested)
            return;

        // A session with this name can only be left over from an earlier run that did not exit cleanly
        props.Init();
        ControlTraceW(0, SESSION_NAME, &props.props, EVENT_TRACE_CONTROL_STOP);

        props.Init();
        TRACEHANDLE new_session{};
        ULONG err = StartTraceW(&new_session, SESSION_NAME, &props.props);
        if (err == ERROR_ALREADY_EXISTS)
        {
            props.Init();
            ControlTraceW(0, SESSION_NAME, &props.props, EVENT_TRACE_CONTROL_STOP);
            props.Init();
            err = StartTraceW(&new_session, SESSION_NAME, &props.props);
        }
        if (err != ERROR_SUCCESS)
        {
            fail(err);
            return;
        }
        session = new_session;

        err = EnableTraceEx2(session, &KERNEL_NETWORK_PROVIDER, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
            TRACE_LEVEL_VERBOSE, KERNEL_NETWORK_KEYWORD_IPV4 | KERNEL_NETWORK_KEYWORD_IPV6, 0, 0, nullptr);
        if (err != ERROR_SUCCESS)
        {
            props.Init();
            ControlTraceW(session, nullptr, &props.props, EVENT_TRACE_CONTROL_STOP);
            session = 0;
            fail(err);
            return;
        }

        EVENT_TRACE_LOGFILEW logfile{};
        logfile.LoggerName = const_cast<LPWSTR>(SESSION_NAME);
        logfile.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
        logfile.EventRecordCallback = &Impl::OnEvent;
        logfile.Context = this;
        trace = OpenTraceW(&logfile);
        if (trace == INVALID_PROCESSTRACE_HANDLE)
        {
            ULONG open_err = GetLastError();
            props.Init();
            ControlTraceW(session, nullptr, &props.props, EVENT_TRACE_CONTROL_STOP);
            session = 0;
            fail(open_err != ERROR_SUCCESS ? open_err : ERROR_GEN_FAILURE);
            return;
        }
        trace_closed = false;
        error_code = 0;
        state = State::Running;
    }

    // Blocks until the session is stopped or the trace is closed (by Stop)
    TRACEHANDLE handle = trace;
    ULONG err = ProcessTrace(&handle, 1, nullptr, nullptr);

    std::lock_guard<std::mutex> lock(ctrl_mutex);
    CloseTraceLocked();
    if (session != 0)
    {
        props.Init();
        ControlTraceW(session, nullptr, &props.props, EVENT_TRACE_CONTROL_STOP);
        session = 0;
    }
    if (stop_requested)
    {
        state = State::Stopped;
    }
    else
    {
        // The session ended by itself (for example someone stopped it with logman)
        fail(err != ERROR_SUCCESS ? err : ERROR_CANCELLED);
    }
}

void CAppNetMonitor::Start(const std::wstring& today_file_path)
{
    Impl* impl = GetImpl();
    {
        std::lock_guard<std::mutex> lock(impl->data_mutex);
        impl->today_file_path = today_file_path;
        if (!impl->today_loaded)
        {
            impl->today_loaded = true;
            impl->LoadTodayLocked();
        }
    }

    std::lock_guard<std::mutex> lock(impl->ctrl_mutex);
    if (impl->thread != nullptr)
    {
        if (WaitForSingleObject(impl->thread, 0) == WAIT_TIMEOUT)
            return;     // already running (or an earlier session is still stopping)
        CloseHandle(impl->thread);
        impl->thread = nullptr;
    }
    if (!IsProcessElevated())
    {
        impl->state = State::NeedsAdmin;
        return;
    }
    impl->stop_requested = false;
    impl->error_code = 0;
    impl->state = State::Starting;
    impl->thread = CreateThread(nullptr, 0, &Impl::ThreadProc, impl, 0, nullptr);
    if (impl->thread == nullptr)
    {
        impl->error_code = GetLastError();
        impl->state = State::Failed;
    }
}

void CAppNetMonitor::Stop()
{
    Impl* impl = GetImpl();
    HANDLE thread{};
    {
        std::lock_guard<std::mutex> lock(impl->ctrl_mutex);
        impl->stop_requested = true;
        if (impl->session != 0)
        {
            SessionProperties props;
            props.Init();
            ControlTraceW(impl->session, nullptr, &props.props, EVENT_TRACE_CONTROL_STOP);
            impl->session = 0;
        }
        impl->CloseTraceLocked();
        thread = impl->thread;
        impl->thread = nullptr;
        if (impl->state != State::NeedsAdmin)
            impl->state = State::Stopped;
    }
    if (thread != nullptr)
    {
        // If the thread does not end in time it is left alone; it only uses Impl, which is never deleted
        WaitForSingleObject(thread, STOP_WAIT_MS);
        CloseHandle(thread);
    }

    {
        std::lock_guard<std::mutex> lock(impl->pending_mutex);
        impl->pending.clear();
    }
    std::lock_guard<std::mutex> lock(impl->data_mutex);
    for (auto& pid : impl->pids)
    {
        if (pid.second.process != nullptr)
            CloseHandle(pid.second.process);
    }
    impl->pids.clear();
    for (auto& app : impl->apps)
    {
        app.second.speed = {};
        app.second.interval = {};
    }
    impl->BuildSnapshotLocked();
    impl->SaveTodayLocked();
}

CAppNetMonitor::State CAppNetMonitor::GetState() const
{
    return GetImpl()->state;
}

unsigned long CAppNetMonitor::GetLastErrorCode() const
{
    return GetImpl()->error_code;
}

std::vector<CAppNetMonitor::AppInfo> CAppNetMonitor::GetApps() const
{
    Impl* impl = GetImpl();
    std::lock_guard<std::mutex> lock(impl->snapshot_mutex);
    return impl->snapshot;
}

void CAppNetMonitor::SaveToday()
{
    Impl* impl = GetImpl();
    std::lock_guard<std::mutex> lock(impl->data_mutex);
    impl->SaveTodayLocked();
}

////////////////////////////////////////////////////////////////////////////////////////
// Aggregation

void CAppNetMonitor::Impl::LoadServiceNames(std::map<DWORD, std::wstring>& services)
{
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
    if (scm == nullptr)
        return;
    std::vector<BYTE> buffer;
    DWORD needed{}, count{}, resume{};
    BOOL ok = EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, nullptr, 0, &needed, &count, &resume, nullptr);
    if (!ok && GetLastError() == ERROR_MORE_DATA && needed > 0)
    {
        buffer.resize(needed + 4096);
        resume = 0;
        ok = EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, buffer.data(), static_cast<DWORD>(buffer.size()), &needed, &count, &resume, nullptr);
        if (ok)
        {
            // Several services can share one svchost process: keep the display name when there is one service,
            // the short names when there are several
            std::map<DWORD, std::vector<const ENUM_SERVICE_STATUS_PROCESSW*>> by_pid;
            auto* items = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buffer.data());
            for (DWORD i = 0; i < count; i++)
            {
                if (items[i].ServiceStatusProcess.dwProcessId != 0)
                    by_pid[items[i].ServiceStatusProcess.dwProcessId].push_back(&items[i]);
            }
            for (const auto& entry : by_pid)
            {
                std::wstring names;
                if (entry.second.size() == 1)
                {
                    const auto* svc = entry.second.front();
                    names = (svc->lpDisplayName != nullptr && svc->lpDisplayName[0] != L'\0') ? svc->lpDisplayName : svc->lpServiceName;
                }
                else
                {
                    for (const auto* svc : entry.second)
                    {
                        if (!names.empty())
                            names += L", ";
                        names += svc->lpServiceName;
                    }
                }
                services[entry.first] = names;
            }
        }
    }
    CloseServiceHandle(scm);
}

std::wstring CAppNetMonitor::Impl::ResolvePid(DWORD pid, ULONGLONG now, std::map<DWORD, std::wstring>* services, bool& services_loaded)
{
    auto found = pids.find(pid);
    if (found != pids.end())
    {
        found->second.last_seen = now;
        return found->second.app_key;
    }

    PidEntry entry;
    entry.last_seen = now;
    std::wstring name;
    std::wstring path;
    if (pid == 0 || pid == 4)
    {
        // Kernel-mode traffic (file sharing, http.sys, ...) is reported as the System process
        name = L"System";
    }
    else
    {
        entry.process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (entry.process != nullptr)
        {
            wchar_t buffer[MAX_PATH * 2]{};
            DWORD size = ARRAYSIZE(buffer);
            if (QueryFullProcessImageNameW(entry.process, 0, buffer, &size))
                path.assign(buffer, size);
        }
        if (!path.empty())
        {
            name = FileNameOf(path);
        }
        else
        {
            // Processes we cannot open (for example "Secure System"): take the name from a process snapshot
            HANDLE process_snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (process_snapshot != INVALID_HANDLE_VALUE)
            {
                PROCESSENTRY32W pe{};
                pe.dwSize = sizeof(pe);
                for (BOOL ok = Process32FirstW(process_snapshot, &pe); ok; ok = Process32NextW(process_snapshot, &pe))
                {
                    if (pe.th32ProcessID == pid)
                    {
                        name = pe.szExeFile;
                        break;
                    }
                }
                CloseHandle(process_snapshot);
            }
        }
    }

    std::wstring key;
    if (name.empty())
    {
        // The process has already exited (events arrive up to a second late)
        key = L"*exited";
        name.clear();       // the UI shows a translated name for this key
    }
    else
    {
        key = path.empty() ? (L"*" + ToLower(name)) : ToLower(path);
        if (ToLower(name) == L"svchost.exe" && services != nullptr)
        {
            if (!services_loaded)
            {
                LoadServiceNames(*services);
                services_loaded = true;
            }
            auto svc = services->find(pid);
            if (svc != services->end())
            {
                name += L" (" + svc->second + L")";
                key += L"|" + ToLower(svc->second);
            }
        }
    }

    App& app = apps[key];
    if (app.name.empty())
        app.name = name;
    if (app.path.empty())
        app.path = path;

    // Without a process handle the PID could be reused by another program; such entries are dropped quickly
    entry.app_key = key;
    pids[pid] = entry;
    return key;
}

void CAppNetMonitor::Update()
{
    Impl* impl = GetImpl();
    const ULONGLONG now = GetTickCount64();
    State state = impl->state;

    std::lock_guard<std::mutex> lock(impl->data_mutex);
    ULONGLONG elapsed = now - impl->last_update;
    if (impl->last_update != 0 && elapsed < 900)
        return;     // the monitor interval can be shorter than a second; speeds are computed once a second
    bool first = (impl->last_update == 0);
    impl->last_update = now;
    impl->CheckDateLocked();

    if (state == State::Running)
    {
        // Deliver the buffered events now instead of at the next flush timer tick;
        // they are counted at the next Update
        SessionProperties props;
        props.Init();
        ControlTraceW(0, SESSION_NAME, &props.props, EVENT_TRACE_CONTROL_FLUSH);
    }

    std::unordered_map<DWORD, Impl::Bytes> pending;
    {
        std::lock_guard<std::mutex> pending_lock(impl->pending_mutex);
        pending.swap(impl->pending);
    }

    for (auto& app : impl->apps)
        app.second.interval = {};

    std::map<DWORD, std::wstring> services;
    bool services_loaded = false;
    for (const auto& item : pending)
    {
        std::wstring key = impl->ResolvePid(item.first, now, &services, services_loaded);
        Impl::App& app = impl->apps[key];
        app.interval.down += item.second.down;
        app.interval.up += item.second.up;
        app.today.down += item.second.down;
        app.today.up += item.second.up;
        impl->today_dirty = true;
    }

    for (auto& app : impl->apps)
    {
        if (first || elapsed == 0 || state != State::Running)
        {
            app.second.speed = {};
        }
        else
        {
            app.second.speed.down = app.second.interval.down * 1000 / elapsed;
            app.second.speed.up = app.second.interval.up * 1000 / elapsed;
        }

        // Average of the last AVERAGE_SECONDS speeds: programs that send in bursts do not jump up and down the lists
        Impl::App& a = app.second;
        a.recent[a.recent_pos] = a.speed;
        a.recent_pos = (a.recent_pos + 1) % CAppNetMonitor::AVERAGE_SECONDS;
        Impl::Bytes sum;
        for (const auto& sample : a.recent)
        {
            sum.down += sample.down;
            sum.up += sample.up;
        }
        a.avg_speed.down = sum.down / CAppNetMonitor::AVERAGE_SECONDS;
        a.avg_speed.up = sum.up / CAppNetMonitor::AVERAGE_SECONDS;
    }

    // Forget processes that have exited (after a grace period for late events), and PIDs without a handle
    for (auto it = impl->pids.begin(); it != impl->pids.end();)
    {
        bool idle = now - it->second.last_seen > PID_KEEP_MS;
        bool exited = true;
        if (it->second.process != nullptr)
        {
            DWORD exit_code{};
            exited = (GetExitCodeProcess(it->second.process, &exit_code) && exit_code != STILL_ACTIVE);
        }
        bool system = (it->first == 0 || it->first == 4);
        if (idle && exited && !system)
        {
            if (it->second.process != nullptr)
                CloseHandle(it->second.process);
            it = impl->pids.erase(it);
        }
        else
        {
            ++it;
        }
    }

    impl->BuildSnapshotLocked();

    if (impl->today_dirty && now - impl->last_save > SAVE_INTERVAL_MS)
        impl->SaveTodayLocked();
}

void CAppNetMonitor::Impl::CheckDateLocked()
{
    int year{}, month{}, day{};
    GetToday(year, month, day);
    if (year == today_year && month == today_month && day == today_day)
        return;
    bool had_date = (today_year != 0);
    today_year = year;
    today_month = month;
    today_day = day;
    if (had_date)
    {
        // A new day: start the totals again. Keep the entries of running processes (they hold the names),
        // drop the others
        std::map<std::wstring, bool> in_use;
        for (const auto& pid : pids)
            in_use[pid.second.app_key] = true;
        for (auto it = apps.begin(); it != apps.end();)
        {
            if (in_use.count(it->first) == 0)
            {
                it = apps.erase(it);
            }
            else
            {
                it->second.today = {};
                ++it;
            }
        }
        today_dirty = true;
    }
}

void CAppNetMonitor::Impl::BuildSnapshotLocked()
{
    std::vector<CAppNetMonitor::AppInfo> list;
    list.reserve(apps.size());
    for (const auto& item : apps)
    {
        const App& app = item.second;
        if (app.today.down == 0 && app.today.up == 0 && app.speed.down == 0 && app.speed.up == 0
            && app.avg_speed.down == 0 && app.avg_speed.up == 0)
            continue;
        CAppNetMonitor::AppInfo info;
        info.key = item.first;
        info.name = app.name;
        info.path = app.path;
        info.down_speed = app.speed.down;
        info.up_speed = app.speed.up;
        info.avg_down_speed = app.avg_speed.down;
        info.avg_up_speed = app.avg_speed.up;
        info.today_down = app.today.down;
        info.today_up = app.today.up;
        list.push_back(std::move(info));
    }
    std::sort(list.begin(), list.end(), [](const CAppNetMonitor::AppInfo& a, const CAppNetMonitor::AppInfo& b)
    {
        if (a.AvgTotalSpeed() != b.AvgTotalSpeed())
            return a.AvgTotalSpeed() > b.AvgTotalSpeed();
        if (a.TodayTotal() != b.TodayTotal())
            return a.TodayTotal() > b.TodayTotal();
        return a.key < b.key;
    });
    std::lock_guard<std::mutex> lock(snapshot_mutex);
    snapshot.swap(list);
}

// File format (UTF-8): first line "date=YYYY-MM-DD", then one line per program:
// <download bytes>\t<upload bytes>\t<key>\t<name>\t<path>
void CAppNetMonitor::Impl::LoadTodayLocked()
{
    if (today_file_path.empty())
        return;
    FILE* file = nullptr;
    if (_wfopen_s(&file, today_file_path.c_str(), L"rt, ccs=UTF-8") != 0 || file == nullptr)
        return;

    int year{}, month{}, day{};
    GetToday(year, month, day);
    today_year = year;
    today_month = month;
    today_day = day;

    wchar_t line[4096];
    bool same_day = false;
    if (fgetws(line, ARRAYSIZE(line), file) != nullptr)
    {
        int y{}, m{}, d{};
        if (swscanf_s(line, L"date=%d-%d-%d", &y, &m, &d) == 3)
            same_day = (y == year && m == month && d == day);
    }
    while (same_day && fgetws(line, ARRAYSIZE(line), file) != nullptr)
    {
        std::wstring str(line);
        while (!str.empty() && (str.back() == L'\n' || str.back() == L'\r'))
            str.pop_back();
        std::vector<std::wstring> fields;
        size_t start = 0;
        while (true)
        {
            size_t tab = str.find(L'\t', start);
            fields.push_back(str.substr(start, tab == std::wstring::npos ? std::wstring::npos : tab - start));
            if (tab == std::wstring::npos)
                break;
            start = tab + 1;
        }
        if (fields.size() < 5 || fields[2].empty())
            continue;
        App& app = apps[fields[2]];
        app.today.down += _wcstoui64(fields[0].c_str(), nullptr, 10);
        app.today.up += _wcstoui64(fields[1].c_str(), nullptr, 10);
        if (app.name.empty())
            app.name = fields[3];
        if (app.path.empty())
            app.path = fields[4];
    }
    fclose(file);
    BuildSnapshotLocked();
}

void CAppNetMonitor::Impl::SaveTodayLocked()
{
    last_save = GetTickCount64();
    if (today_file_path.empty() || !today_dirty)
        return;
    if (today_year == 0)
    {
        GetToday(today_year, today_month, today_day);
    }
    // Write a temporary file first, so a crash while writing never leaves a half-written file
    std::wstring temp_path = today_file_path + L".tmp";
    FILE* file = nullptr;
    if (_wfopen_s(&file, temp_path.c_str(), L"wt, ccs=UTF-8") != 0 || file == nullptr)
        return;
    bool ok = fwprintf(file, L"date=%04d-%02d-%02d\n", today_year, today_month, today_day) > 0;
    for (const auto& item : apps)
    {
        const App& app = item.second;
        if (app.today.down == 0 && app.today.up == 0)
            continue;
        if (fwprintf(file, L"%llu\t%llu\t%s\t%s\t%s\n", app.today.down, app.today.up, item.first.c_str(), app.name.c_str(), app.path.c_str()) < 0)
            ok = false;
    }
    if (fclose(file) != 0)
        ok = false;
    if (ok && MoveFileExW(temp_path.c_str(), today_file_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        today_dirty = false;
    else
        DeleteFileW(temp_path.c_str());
}
