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

    CListCtrl m_list;
    CImageList m_icons;
    std::map<std::wstring, int> m_icon_index;   // executable path -> image index
    std::vector<CAppNetMonitor::AppInfo> m_apps;    // in the order of the rows
    int m_sort_column{ COL_DOWN };
    bool m_sort_desc{ true };
    ULONGLONG m_last_sort_tick{};
    CString m_status_text;

    // Gets the new data. The rows are sorted again only when resort is true or every few seconds (and not while
    // the mouse is over the list); in between they keep their places and new programs are added at the end.
    void RefreshData(bool resort = false);
    void SortApps(std::vector<CAppNetMonitor::AppInfo>& apps) const;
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
};
