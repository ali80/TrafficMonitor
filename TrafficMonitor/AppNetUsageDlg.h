#pragma once
#include "BaseDialog.h"
#include "AppNetMonitor.h"
#include <map>

// "App Network Usage" dialog: the programs using the network, with their current speed and today's total
// (data from CAppNetMonitor)
class CAppNetUsageDlg : public CBaseDialog
{
    DECLARE_DYNAMIC(CAppNetUsageDlg)

public:
    CAppNetUsageDlg(CWnd* pParent = nullptr);
    virtual ~CAppNetUsageDlg();

#ifdef AFX_DESIGN_TIME
    enum { IDD = IDD_APP_NET_USAGE_DIALOG };
#endif

    // Starts or stops CAppNetMonitor according to the setting
    static void ApplyMonitorSetting();
    // Lines for the mouse tooltips with the programs using the network most right now
    // (empty when there are none, or when this is turned off or not available)
    static CString GetTooltipText(const PublicSettingData& cfg);
    static CString GetAppDisplayName(const CAppNetMonitor::AppInfo& app);

protected:
    enum Column { COL_NAME, COL_DOWN, COL_UP, COL_TODAY, COL_PATH, COL_MAX };
    // What the totals are about
    enum Period { PERIOD_TODAY, PERIOD_7_DAYS, PERIOD_THIS_MONTH, PERIOD_30_DAYS, PERIOD_ALL, PERIOD_MAX };

    CListCtrl m_list;
    CImageList m_icons;
    std::map<std::wstring, int> m_icon_index;   // executable path -> image index
    CComboBox m_period_combo;
    std::vector<CAppNetMonitor::AppInfo> m_apps;    // in the order of the rows; today_down/today_up are for the selected period
    std::vector<CAppNetMonitor::AppInfo> m_history; // the part of the selected period before today
    int m_history_date{};       // the day on which m_history was read (yyyymmdd; 0: read it again)
    CString m_search;           // lower case
    CString m_total_text;
    int m_sort_column{ COL_DOWN };
    bool m_sort_desc{ true };
    ULONGLONG m_last_sort_tick{};
    CString m_status_text;

    // Gets the new data. The rows are sorted again only when resort is true or every few seconds (and not while
    // the mouse is over the list); in between they keep their places and new programs are added at the end.
    void RefreshData(bool resort = false);
    void SortApps(std::vector<CAppNetMonitor::AppInfo>& apps) const;
    // The programs for the selected period that match the search and the "hide idle" option; also updates the total line
    std::vector<CAppNetMonitor::AppInfo> GetVisibleApps();
    static CString GetPeriodName(int period);
    bool IsMouseOverList() const;
    void UpdateSortArrow();
    void UpdateStatus();
    int GetIconIndex(const std::wstring& path);
    CString GetCellText(const CAppNetMonitor::AppInfo& app, int column) const;

    virtual CString GetDialogName() const override;
    virtual void DoDataExchange(CDataExchange* pDX);

    DECLARE_MESSAGE_MAP()

public:
    virtual BOOL OnInitDialog();
    afx_msg void OnTimer(UINT_PTR nIDEvent);
    afx_msg void OnDestroy();
    afx_msg void OnLvnGetdispinfoList(NMHDR* pNMHDR, LRESULT* pResult);
    afx_msg void OnLvnColumnclickList(NMHDR* pNMHDR, LRESULT* pResult);
    afx_msg void OnNMDblclkList(NMHDR* pNMHDR, LRESULT* pResult);
    afx_msg void OnBnClickedEnableCheck();
    afx_msg void OnBnClickedTooltipCheck();
    afx_msg void OnBnClickedProxyCheck();
    afx_msg void OnBnClickedHideIdleCheck();
    afx_msg void OnEnChangeSearchEdit();
    afx_msg void OnCbnSelchangePeriodCombo();
};
