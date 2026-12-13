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
    if (theApp.m_cfg_data.m_app_net_enable)
        CAppNetMonitor::Instance().Start(theApp.m_config_dir + L"app_traffic_today.dat");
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

    CString text;
    int count{};
    for (const auto& app : CAppNetMonitor::Instance().GetApps())   // sorted by current speed
    {
        if (app.TotalSpeed() == 0 || count >= MAX_TOOLTIP_APPS)
            break;
        if (count == 0)
            text.Format(_T("\r\n%s:"), CCommon::LoadText(IDS_APP_NET_TOP_APPS).GetString());
        CString name = GetAppDisplayName(app);
        if (name.GetLength() > MAX_TOOLTIP_NAME_LENGTH)
            name = name.Left(MAX_TOOLTIP_NAME_LENGTH - 1) + L"…";
        CString line;
        line.Format(_T("\r\n    %s: ↓ %s/s  ↑ %s/s"), name.GetString(),
            CCommon::DataSizeToString(app.down_speed, cfg).GetString(),
            CCommon::DataSizeToString(app.up_speed, cfg).GetString());
        text += line;
        count++;
    }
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
}

BEGIN_MESSAGE_MAP(CAppNetUsageDlg, CBaseDialog)
    ON_WM_TIMER()
    ON_WM_DESTROY()
    ON_NOTIFY(LVN_GETDISPINFO, IDC_APP_NET_LIST, &CAppNetUsageDlg::OnLvnGetdispinfoList)
    ON_NOTIFY(LVN_COLUMNCLICK, IDC_APP_NET_LIST, &CAppNetUsageDlg::OnLvnColumnclickList)
    ON_NOTIFY(NM_DBLCLK, IDC_APP_NET_LIST, &CAppNetUsageDlg::OnNMDblclkList)
    ON_BN_CLICKED(IDC_APP_NET_ENABLE_CHECK, &CAppNetUsageDlg::OnBnClickedEnableCheck)
    ON_BN_CLICKED(IDC_APP_NET_TOOLTIP_CHECK, &CAppNetUsageDlg::OnBnClickedTooltipCheck)
END_MESSAGE_MAP()


BOOL CAppNetUsageDlg::OnInitDialog()
{
    CBaseDialog::OnInitDialog();

    SetIcon(theApp.GetMenuIcon(IDI_TASK_MANAGER), FALSE);

    CheckDlgButton(IDC_APP_NET_ENABLE_CHECK, theApp.m_cfg_data.m_app_net_enable ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(IDC_APP_NET_TOOLTIP_CHECK, theApp.m_cfg_data.m_app_net_show_in_tooltip ? BST_CHECKED : BST_UNCHECKED);

    m_list.SetExtendedStyle(m_list.GetExtendedStyle() | LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP | LVS_EX_DOUBLEBUFFER);
    m_list.InsertColumn(COL_NAME, CCommon::LoadText(IDS_APP_NET_APP), LVCFMT_LEFT, theApp.DPI(170));
    m_list.InsertColumn(COL_DOWN, CCommon::LoadText(IDS_DOWNLOAD), LVCFMT_RIGHT, theApp.DPI(85));
    m_list.InsertColumn(COL_UP, CCommon::LoadText(IDS_UPLOAD), LVCFMT_RIGHT, theApp.DPI(85));
    m_list.InsertColumn(COL_TODAY, CCommon::LoadText(IDS_APP_NET_TODAY), LVCFMT_RIGHT, theApp.DPI(85));
    m_list.InsertColumn(COL_PATH, CCommon::LoadText(IDS_APP_NET_PATH), LVCFMT_LEFT, theApp.DPI(300));

    m_icons.Create(theApp.DPI(16), theApp.DPI(16), ILC_COLOR32 | ILC_MASK, 16, 16);
    m_icons.Add(::LoadIcon(nullptr, IDI_APPLICATION));     // index 0: programs without a known path
    m_list.SetImageList(&m_icons, LVSIL_SMALL);

    UpdateSortArrow();
    RefreshData();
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

void CAppNetUsageDlg::SortApps()
{
    const int column = m_sort_column;
    const bool desc = m_sort_desc;
    std::stable_sort(m_apps.begin(), m_apps.end(), [&](const CAppNetMonitor::AppInfo& a, const CAppNetMonitor::AppInfo& b)
    {
        int result{};
        switch (column)
        {
        case COL_NAME:
            result = GetAppDisplayName(a).CompareNoCase(GetAppDisplayName(b));
            break;
        case COL_DOWN:
            result = (a.down_speed < b.down_speed) ? -1 : (a.down_speed > b.down_speed ? 1 : 0);
            break;
        case COL_UP:
            result = (a.up_speed < b.up_speed) ? -1 : (a.up_speed > b.up_speed ? 1 : 0);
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
            return false;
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
    case COL_DOWN:
        return app.down_speed == 0 ? CString() : CCommon::DataSizeToString(app.down_speed) + _T("/s");
    case COL_UP:
        return app.up_speed == 0 ? CString() : CCommon::DataSizeToString(app.up_speed) + _T("/s");
    case COL_TODAY:
        return CCommon::DataSizeToString(app.TodayTotal());
    case COL_PATH:
        return CString(app.path.c_str());
    }
    return CString();
}

void CAppNetUsageDlg::RefreshData()
{
    // Keep the selected program selected while the rows move
    std::wstring selected_key;
    int selected = m_list.GetNextItem(-1, LVNI_SELECTED);
    if (selected >= 0 && selected < static_cast<int>(m_apps.size()))
        selected_key = m_apps[selected].key;

    m_apps = CAppNetMonitor::Instance().GetApps();
    SortApps();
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
        RefreshData();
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
    RefreshData();
}

void CAppNetUsageDlg::OnBnClickedTooltipCheck()
{
    theApp.m_cfg_data.m_app_net_show_in_tooltip = (IsDlgButtonChecked(IDC_APP_NET_TOOLTIP_CHECK) == BST_CHECKED);
    theApp.SaveConfig();
}
