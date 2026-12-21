// AppNetUsageDlg.cpp: the "App Network Usage" dialog
//

#include "stdafx.h"
#include "TrafficMonitor.h"
#include "AppNetUsageDlg.h"
#include <algorithm>

namespace
{
    const UINT_PTR REFRESH_TIMER_ID = 1;
    const int MAX_TOOLTIP_APPS = 3;
    const int MAX_TOOLTIP_NAME_LENGTH = 40;
    const unsigned __int64 MIN_TOOLTIP_SPEED = 100;     // bytes per second: less than this is shown as 0.0x KB/s, which says nothing
    const ULONGLONG RESORT_INTERVAL_MS = 5000;  // the rows are sorted again at most this often
}

IMPLEMENT_DYNAMIC(CAppNetUsageDlg, CBaseDialog)

CAppNetUsageDlg::CAppNetUsageDlg(CWnd* pParent /*=nullptr*/)
    : CBaseDialog(IDD_APP_NET_USAGE_DIALOG, pParent)
{
}

CAppNetUsageDlg::~CAppNetUsageDlg()
{
}

void CAppNetUsageDlg::ApplyMonitorSetting()
{
    CAppNetMonitor::Instance().SetProxyOptions(theApp.m_cfg_data.m_app_net_credit_proxies, theApp.m_cfg_data.m_app_net_proxy_programs);
    if (theApp.m_cfg_data.m_app_net_enable)
        CAppNetMonitor::Instance().Start(theApp.m_config_dir + L"app_traffic_today.dat", theApp.m_config_dir + L"app_traffic_history.dat");
    else
        CAppNetMonitor::Instance().Stop();
}

CString CAppNetUsageDlg::GetAppDisplayName(const CAppNetMonitor::AppInfo& app)
{
    if (app.name.empty())
        return CCommon::LoadText(IDS_APP_NET_EXITED);
    return CString(app.name.c_str());
}

CString CAppNetUsageDlg::GetTooltipText(const PublicSettingData& cfg)
{
    if (!theApp.m_cfg_data.m_app_net_enable || !theApp.m_cfg_data.m_app_net_show_in_tooltip)
        return CString();
    if (CAppNetMonitor::Instance().GetState() != CAppNetMonitor::State::Running)
        return CString();

    // Always the heading and MAX_TOOLTIP_APPS lines (a dash when fewer programs are using the network),
    // so the tooltip keeps its size
    CString text;
    text.Format(_T("\r\n%s:"), CCommon::LoadText(IDS_TIP_APPS).GetString());
    int count{};
    // Sorted by the average speed of the last few seconds, which is also what is shown here,
    // so the lines do not change at every update
    for (const auto& app : CAppNetMonitor::Instance().GetApps())
    {
        if (app.AvgTotalSpeed() < MIN_TOOLTIP_SPEED || count >= MAX_TOOLTIP_APPS)
            break;
        CString name = GetAppDisplayName(app);
        if (name.GetLength() > MAX_TOOLTIP_NAME_LENGTH)
            name = name.Left(MAX_TOOLTIP_NAME_LENGTH - 1) + L"…";
        CString line;
        line.Format(_T("\r\n    %s: ↓ %s/s  ↑ %s/s"), name.GetString(),
            CCommon::DataSizeToString(app.avg_down_speed, cfg).GetString(),
            CCommon::DataSizeToString(app.avg_up_speed, cfg).GetString());
        text += line;
        count++;
    }
    for (; count < MAX_TOOLTIP_APPS; count++)
        text += _T("\r\n    —");
    return text;
}

CString CAppNetUsageDlg::GetDialogName() const
{
    return _T("AppNetUsageDlg");
}

void CAppNetUsageDlg::DoDataExchange(CDataExchange* pDX)
{
    CBaseDialog::DoDataExchange(pDX);
    DDX_Control(pDX, IDC_APP_NET_LIST, m_list);
    DDX_Control(pDX, IDC_APP_NET_PERIOD_COMBO, m_period_combo);
}

BEGIN_MESSAGE_MAP(CAppNetUsageDlg, CBaseDialog)
    ON_WM_TIMER()
    ON_WM_DESTROY()
    ON_NOTIFY(LVN_GETDISPINFO, IDC_APP_NET_LIST, &CAppNetUsageDlg::OnLvnGetdispinfoList)
    ON_NOTIFY(LVN_COLUMNCLICK, IDC_APP_NET_LIST, &CAppNetUsageDlg::OnLvnColumnclickList)
    ON_NOTIFY(NM_DBLCLK, IDC_APP_NET_LIST, &CAppNetUsageDlg::OnNMDblclkList)
    ON_BN_CLICKED(IDC_APP_NET_ENABLE_CHECK, &CAppNetUsageDlg::OnBnClickedEnableCheck)
    ON_BN_CLICKED(IDC_APP_NET_TOOLTIP_CHECK, &CAppNetUsageDlg::OnBnClickedTooltipCheck)
    ON_BN_CLICKED(IDC_APP_NET_PROXY_CHECK, &CAppNetUsageDlg::OnBnClickedProxyCheck)
    ON_BN_CLICKED(IDC_APP_NET_HIDE_IDLE_CHECK, &CAppNetUsageDlg::OnBnClickedHideIdleCheck)
    ON_EN_CHANGE(IDC_APP_NET_SEARCH_EDIT, &CAppNetUsageDlg::OnEnChangeSearchEdit)
    ON_CBN_SELCHANGE(IDC_APP_NET_PERIOD_COMBO, &CAppNetUsageDlg::OnCbnSelchangePeriodCombo)
END_MESSAGE_MAP()


BOOL CAppNetUsageDlg::OnInitDialog()
{
    CBaseDialog::OnInitDialog();

    SetIcon(theApp.GetMenuIcon(IDI_TASK_MANAGER), FALSE);

    CheckDlgButton(IDC_APP_NET_ENABLE_CHECK, theApp.m_cfg_data.m_app_net_enable ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(IDC_APP_NET_TOOLTIP_CHECK, theApp.m_cfg_data.m_app_net_show_in_tooltip ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(IDC_APP_NET_PROXY_CHECK, theApp.m_cfg_data.m_app_net_credit_proxies ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(IDC_APP_NET_HIDE_IDLE_CHECK, theApp.m_cfg_data.m_app_net_hide_idle ? BST_CHECKED : BST_UNCHECKED);
    SendDlgItemMessage(IDC_APP_NET_SEARCH_EDIT, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(CCommon::LoadText(IDS_APP_NET_SEARCH).GetString()));
    if (theApp.m_cfg_data.m_app_net_period < 0 || theApp.m_cfg_data.m_app_net_period >= PERIOD_MAX)
        theApp.m_cfg_data.m_app_net_period = PERIOD_TODAY;
    for (int i = 0; i < PERIOD_MAX; i++)
        m_period_combo.AddString(GetPeriodName(i));
    m_period_combo.SetCurSel(theApp.m_cfg_data.m_app_net_period);

    m_list.SetExtendedStyle(m_list.GetExtendedStyle() | LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP | LVS_EX_DOUBLEBUFFER);
    m_list.InsertColumn(COL_NAME, CCommon::LoadText(IDS_APP_NET_APP), LVCFMT_LEFT, theApp.DPI(170));
    m_list.InsertColumn(COL_DOWN, CCommon::LoadText(IDS_DOWNLOAD), LVCFMT_RIGHT, theApp.DPI(85));
    m_list.InsertColumn(COL_UP, CCommon::LoadText(IDS_UPLOAD), LVCFMT_RIGHT, theApp.DPI(85));
    m_list.InsertColumn(COL_TODAY, GetPeriodName(theApp.m_cfg_data.m_app_net_period), LVCFMT_RIGHT, theApp.DPI(85));
    m_list.InsertColumn(COL_PATH, CCommon::LoadText(IDS_APP_NET_PATH), LVCFMT_LEFT, theApp.DPI(300));

    m_icons.Create(theApp.DPI(16), theApp.DPI(16), ILC_COLOR32 | ILC_MASK, 16, 16);
    m_icons.Add(::LoadIcon(nullptr, IDI_APPLICATION));     // index 0: programs without a known path
    m_list.SetImageList(&m_icons, LVSIL_SMALL);

    UpdateSortArrow();
    RefreshData(true);
    SetTimer(REFRESH_TIMER_ID, 1000, nullptr);

    return TRUE;  // return TRUE unless you set the focus to a control
}

void CAppNetUsageDlg::OnDestroy()
{
    KillTimer(REFRESH_TIMER_ID);
    CBaseDialog::OnDestroy();
}

void CAppNetUsageDlg::OnTimer(UINT_PTR nIDEvent)
{
    if (nIDEvent == REFRESH_TIMER_ID)
        RefreshData();
    CBaseDialog::OnTimer(nIDEvent);
}

int CAppNetUsageDlg::GetIconIndex(const std::wstring& path)
{
    if (path.empty())
        return 0;
    auto found = m_icon_index.find(path);
    if (found != m_icon_index.end())
        return found->second;

    int index = 0;
    SHFILEINFOW info{};
    if (SHGetFileInfoW(path.c_str(), 0, &info, sizeof(info), SHGFI_ICON | SHGFI_SMALLICON) != 0 && info.hIcon != nullptr)
    {
        index = m_icons.Add(info.hIcon);
        ::DestroyIcon(info.hIcon);
        if (index < 0)
            index = 0;
    }
    m_icon_index[path] = index;
    return index;
}

void CAppNetUsageDlg::SortApps(std::vector<CAppNetMonitor::AppInfo>& apps) const
{
    const int column = m_sort_column;
    const bool desc = m_sort_desc;
    std::stable_sort(apps.begin(), apps.end(), [&](const CAppNetMonitor::AppInfo& a, const CAppNetMonitor::AppInfo& b)
    {
        int result{};
        switch (column)
        {
        case COL_NAME:
            result = GetAppDisplayName(a).CompareNoCase(GetAppDisplayName(b));
            break;
        case COL_DOWN:
            result = (a.avg_down_speed < b.avg_down_speed) ? -1 : (a.avg_down_speed > b.avg_down_speed ? 1 : 0);
            break;
        case COL_UP:
            result = (a.avg_up_speed < b.avg_up_speed) ? -1 : (a.avg_up_speed > b.avg_up_speed ? 1 : 0);
            break;
        case COL_TODAY:
            result = (a.TodayTotal() < b.TodayTotal()) ? -1 : (a.TodayTotal() > b.TodayTotal() ? 1 : 0);
            break;
        case COL_PATH:
            result = _wcsicmp(a.path.c_str(), b.path.c_str());
            break;
        }
        if (result == 0)
        {
            // Ties (for example all the idle programs when sorting by speed): most used today first
            if (a.TodayTotal() != b.TodayTotal())
                return a.TodayTotal() > b.TodayTotal();
            return a.key < b.key;
        }
        return desc ? (result > 0) : (result < 0);
    });
}

void CAppNetUsageDlg::UpdateSortArrow()
{
    CHeaderCtrl* header = m_list.GetHeaderCtrl();
    if (header == nullptr)
        return;
    for (int i = 0; i < header->GetItemCount(); i++)
    {
        HDITEM item{};
        item.mask = HDI_FORMAT;
        header->GetItem(i, &item);
        item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == m_sort_column)
            item.fmt |= (m_sort_desc ? HDF_SORTDOWN : HDF_SORTUP);
        header->SetItem(i, &item);
    }
}

void CAppNetUsageDlg::UpdateStatus()
{
    CString status;
    CAppNetMonitor& monitor = CAppNetMonitor::Instance();
    switch (monitor.GetState())
    {
    case CAppNetMonitor::State::Running:
        status = CCommon::LoadText(IDS_APP_NET_RUNNING);
        break;
    case CAppNetMonitor::State::Starting:
        status = CCommon::LoadText(IDS_APP_NET_STARTING);
        break;
    case CAppNetMonitor::State::NeedsAdmin:
        status = CCommon::LoadText(IDS_APP_NET_NEEDS_ADMIN);
        break;
    case CAppNetMonitor::State::Failed:
    {
        DWORD code = monitor.GetLastErrorCode();
        CString error;
        error.Format(_T("%u %s"), code, CCommon::GetErrorMessage(code).Trim().GetString());
        status = CCommon::LoadTextFormat(IDS_APP_NET_FAILED, { error });
        break;
    }
    default:
        status = theApp.m_cfg_data.m_app_net_enable ? CString() : CCommon::LoadText(IDS_APP_NET_STOPPED);
        break;
    }
    if (status != m_status_text)
    {
        m_status_text = status;
        SetDlgItemText(IDC_APP_NET_STATUS_STATIC, status);
    }
}

CString CAppNetUsageDlg::GetCellText(const CAppNetMonitor::AppInfo& app, int column) const
{
    switch (column)
    {
    case COL_NAME:
        return GetAppDisplayName(app);
    // Speeds: the average of the last few seconds, steadier to read than the speed of the last second
    case COL_DOWN:
        return app.avg_down_speed == 0 ? CString() : CCommon::DataSizeToString(app.avg_down_speed) + _T("/s");
    case COL_UP:
        return app.avg_up_speed == 0 ? CString() : CCommon::DataSizeToString(app.avg_up_speed) + _T("/s");
    case COL_TODAY:
        return CCommon::DataSizeToString(app.TodayTotal());
    case COL_PATH:
        return CString(app.path.c_str());
    }
    return CString();
}

bool CAppNetUsageDlg::IsMouseOverList() const
{
    // While the user points at a row (to read it, select it or double click it), the rows do not move
    CPoint point;
    if (!GetCursorPos(&point))
        return false;
    HWND hwnd = ::WindowFromPoint(point);
    return hwnd != nullptr && (hwnd == m_list.GetSafeHwnd() || ::IsChild(m_list.GetSafeHwnd(), hwnd));
}

CString CAppNetUsageDlg::GetPeriodName(int period)
{
    switch (period)
    {
    case PERIOD_7_DAYS: return CCommon::LoadText(IDS_APP_NET_7_DAYS);
    case PERIOD_THIS_MONTH: return CCommon::LoadText(IDS_APP_NET_THIS_MONTH);
    case PERIOD_30_DAYS: return CCommon::LoadText(IDS_APP_NET_30_DAYS);
    case PERIOD_ALL: return CCommon::LoadText(IDS_APP_NET_ALL_TIME);
    default: return CCommon::LoadText(IDS_APP_NET_TODAY);
    }
}

std::vector<CAppNetMonitor::AppInfo> CAppNetUsageDlg::GetVisibleApps()
{
    std::vector<CAppNetMonitor::AppInfo> apps = CAppNetMonitor::Instance().GetApps();

    const int period = theApp.m_cfg_data.m_app_net_period;
    if (period != PERIOD_TODAY)
    {
        // The days before today only change at midnight
        const CTime now = CTime::GetCurrentTime();
        auto to_date = [](const CTime& time) { return time.GetYear() * 10000 + time.GetMonth() * 100 + time.GetDay(); };
        if (m_history_date != to_date(now))
        {
            const CTime noon(now.GetYear(), now.GetMonth(), now.GetDay(), 12, 0, 0);
            int from = 0;
            if (period == PERIOD_7_DAYS)
                from = to_date(noon - CTimeSpan(6, 0, 0, 0));
            else if (period == PERIOD_30_DAYS)
                from = to_date(noon - CTimeSpan(29, 0, 0, 0));
            else if (period == PERIOD_THIS_MONTH)
                from = to_date(now) / 100 * 100 + 1;
            m_history = CAppNetMonitor::Instance().GetHistory(from);
            m_history_date = to_date(now);
        }
        std::map<std::wstring, size_t> index;
        for (size_t i = 0; i < apps.size(); i++)
            index[apps[i].key] = i;
        for (const auto& old : m_history)
        {
            auto found = index.find(old.key);
            if (found == index.end())
            {
                apps.push_back(old);
            }
            else
            {
                apps[found->second].today_down += old.today_down;
                apps[found->second].today_up += old.today_up;
            }
        }
    }

    // The search and "hide idle" choose the rows; the total is about the rows that are shown
    std::erase_if(apps, [&](const CAppNetMonitor::AppInfo& app)
    {
        if (theApp.m_cfg_data.m_app_net_hide_idle && app.AvgTotalSpeed() == 0)
            return true;
        if (m_search.IsEmpty())
            return false;
        CString text = GetAppDisplayName(app) + _T("\n") + app.path.c_str();
        return text.MakeLower().Find(m_search) < 0;
    });

    CAppNetMonitor::AppInfo total;
    for (const auto& app : apps)
    {
        total.avg_down_speed += app.avg_down_speed;
        total.avg_up_speed += app.avg_up_speed;
        total.today_down += app.today_down;
        total.today_up += app.today_up;
    }
    CString text;
    text.Format(_T("%s (%d): ↓ %s/s  ↑ %s/s    %s: %s (↓ %s  ↑ %s)"), CCommon::LoadText(IDS_APP_NET_TOTAL).GetString(),
        static_cast<int>(apps.size()), CCommon::DataSizeToString(total.avg_down_speed).GetString(),
        CCommon::DataSizeToString(total.avg_up_speed).GetString(), GetPeriodName(period).GetString(),
        CCommon::DataSizeToString(total.TodayTotal()).GetString(), CCommon::DataSizeToString(total.today_down).GetString(),
        CCommon::DataSizeToString(total.today_up).GetString());
    if (text != m_total_text)
    {
        m_total_text = text;
        SetDlgItemText(IDC_APP_NET_TOTAL_STATIC, text);
    }
    return apps;
}

void CAppNetUsageDlg::RefreshData(bool resort)
{
    // Keep the selected program selected while the rows move
    std::wstring selected_key;
    int selected = m_list.GetNextItem(-1, LVNI_SELECTED);
    if (selected >= 0 && selected < static_cast<int>(m_apps.size()))
        selected_key = m_apps[selected].key;

    std::vector<CAppNetMonitor::AppInfo> apps = GetVisibleApps();
    ULONGLONG now = GetTickCount64();
    if (resort || m_apps.empty() || (now - m_last_sort_tick >= RESORT_INTERVAL_MS && !IsMouseOverList()))
    {
        SortApps(apps);
        m_apps = std::move(apps);
        m_last_sort_tick = now;
    }
    else
    {
        // Keep the rows where they are and only update their values; programs not seen before go at the end
        std::map<std::wstring, size_t> new_index;
        for (size_t i = 0; i < apps.size(); i++)
            new_index[apps[i].key] = i;
        std::vector<bool> placed(apps.size());
        std::vector<CAppNetMonitor::AppInfo> rows;
        rows.reserve(apps.size());
        for (const auto& old_app : m_apps)
        {
            auto found = new_index.find(old_app.key);
            if (found == new_index.end())
                continue;       // gone (a new day started, or it is filtered out now)
            rows.push_back(apps[found->second]);
            placed[found->second] = true;
        }
        std::vector<CAppNetMonitor::AppInfo> added;
        for (size_t i = 0; i < apps.size(); i++)
        {
            if (!placed[i])
                added.push_back(apps[i]);
        }
        SortApps(added);
        rows.insert(rows.end(), added.begin(), added.end());
        m_apps = std::move(rows);
    }
    m_list.SetItemCountEx(static_cast<int>(m_apps.size()), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);

    if (!selected_key.empty())
    {
        int new_index = -1;
        for (size_t i = 0; i < m_apps.size(); i++)
        {
            if (m_apps[i].key == selected_key)
            {
                new_index = static_cast<int>(i);
                break;
            }
        }
        if (new_index != selected)
        {
            m_list.SetItemState(-1, 0, LVIS_SELECTED | LVIS_FOCUSED);
            if (new_index >= 0)
                m_list.SetItemState(new_index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        }
    }
    m_list.Invalidate(FALSE);
    UpdateStatus();
}

void CAppNetUsageDlg::OnLvnGetdispinfoList(NMHDR* pNMHDR, LRESULT* pResult)
{
    NMLVDISPINFO* pDispInfo = reinterpret_cast<NMLVDISPINFO*>(pNMHDR);
    LVITEM& item = pDispInfo->item;
    if (item.iItem >= 0 && item.iItem < static_cast<int>(m_apps.size()))
    {
        const auto& app = m_apps[item.iItem];
        if ((item.mask & LVIF_TEXT) && item.pszText != nullptr && item.cchTextMax > 0)
        {
            CString text = GetCellText(app, item.iSubItem);
            wcsncpy_s(item.pszText, item.cchTextMax, text.GetString(), _TRUNCATE);
        }
        if ((item.mask & LVIF_IMAGE) && item.iSubItem == COL_NAME)
            item.iImage = GetIconIndex(app.path);
    }
    *pResult = 0;
}

void CAppNetUsageDlg::OnLvnColumnclickList(NMHDR* pNMHDR, LRESULT* pResult)
{
    LPNMLISTVIEW pNMLV = reinterpret_cast<LPNMLISTVIEW>(pNMHDR);
    int column = pNMLV->iSubItem;
    if (column >= 0 && column < COL_MAX)
    {
        if (column == m_sort_column)
        {
            m_sort_desc = !m_sort_desc;
        }
        else
        {
            m_sort_column = column;
            // Numbers: largest first; text: A to Z
            m_sort_desc = (column == COL_DOWN || column == COL_UP || column == COL_TODAY);
        }
        UpdateSortArrow();
        RefreshData(true);
    }
    *pResult = 0;
}

void CAppNetUsageDlg::OnNMDblclkList(NMHDR* pNMHDR, LRESULT* pResult)
{
    // Double click: show the program in Explorer
    LPNMITEMACTIVATE pNMItemActivate = reinterpret_cast<LPNMITEMACTIVATE>(pNMHDR);
    int index = pNMItemActivate->iItem;
    if (index >= 0 && index < static_cast<int>(m_apps.size()) && !m_apps[index].path.empty())
    {
        CString params;
        params.Format(_T("/select,\"%s\""), m_apps[index].path.c_str());
        ShellExecute(NULL, _T("open"), _T("explorer.exe"), params, NULL, SW_SHOWNORMAL);
    }
    *pResult = 0;
}

void CAppNetUsageDlg::OnBnClickedEnableCheck()
{
    theApp.m_cfg_data.m_app_net_enable = (IsDlgButtonChecked(IDC_APP_NET_ENABLE_CHECK) == BST_CHECKED);
    theApp.SaveConfig();
    CWaitCursor wait_cursor;
    ApplyMonitorSetting();
    RefreshData(true);
}

void CAppNetUsageDlg::OnBnClickedTooltipCheck()
{
    theApp.m_cfg_data.m_app_net_show_in_tooltip = (IsDlgButtonChecked(IDC_APP_NET_TOOLTIP_CHECK) == BST_CHECKED);
    theApp.SaveConfig();
}

void CAppNetUsageDlg::OnBnClickedProxyCheck()
{
    theApp.m_cfg_data.m_app_net_credit_proxies = (IsDlgButtonChecked(IDC_APP_NET_PROXY_CHECK) == BST_CHECKED);
    theApp.SaveConfig();
    CAppNetMonitor::Instance().SetProxyOptions(theApp.m_cfg_data.m_app_net_credit_proxies, theApp.m_cfg_data.m_app_net_proxy_programs);
}

void CAppNetUsageDlg::OnBnClickedHideIdleCheck()
{
    theApp.m_cfg_data.m_app_net_hide_idle = (IsDlgButtonChecked(IDC_APP_NET_HIDE_IDLE_CHECK) == BST_CHECKED);
    theApp.SaveConfig();
    RefreshData(true);
}

void CAppNetUsageDlg::OnEnChangeSearchEdit()
{
    GetDlgItemText(IDC_APP_NET_SEARCH_EDIT, m_search);
    m_search.Trim().MakeLower();
    RefreshData(true);
}

void CAppNetUsageDlg::OnCbnSelchangePeriodCombo()
{
    theApp.m_cfg_data.m_app_net_period = m_period_combo.GetCurSel();
    theApp.SaveConfig();
    m_history_date = 0;
    LVCOLUMN column{};
    column.mask = LVCF_TEXT;
    CString name = GetPeriodName(theApp.m_cfg_data.m_app_net_period);
    column.pszText = name.GetBuffer();
    m_list.SetColumn(COL_TODAY, &column);
    name.ReleaseBuffer();
    RefreshData(true);
}
