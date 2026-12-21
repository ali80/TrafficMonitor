#pragma once
#include "LinkStatic.h"
#include "BaseDialog.h"

// 用于应用程序“关于”菜单项的 CAboutDlg 对话框

class CAboutDlg : public CBaseDialog
{
public:
    CAboutDlg();

    // 对话框数据
#ifdef AFX_DESIGN_TIME
    enum { IDD = IDD_ABOUTBOX };
#endif

protected:
    CLinkStatic m_release_link;     // this build: release notes and source code
    CLinkStatic m_github;
    CLinkStatic m_original_link;    // the program it is based on
    CLinkStatic m_license;
    CLinkStatic m_acknowledgement;
    CLinkStatic m_openhardwaremonitor_link;
    CLinkStatic m_tinyxml2_link;
    CLinkStatic m_translator_static;
    CToolTipCtrl m_tool_tip;
    CFont m_title_font;
    HICON m_icon{};

    virtual void DoDataExchange(CDataExchange* pDX);    // DDX/DDV 支持
    CString GetDonateList();        //从资源文件加载捐赠人员名单
    virtual CString GetDialogName() const override;
    virtual bool InitializeControls() override;
    int TopOf(UINT id);             // in client coordinates
    void DrawHeader(CDC& dc, const CRect& rect);

    // 实现
protected:
    DECLARE_MESSAGE_MAP()
public:
    virtual BOOL OnInitDialog();
    virtual BOOL PreTranslateMessage(MSG* pMsg);
    //  afx_msg void OnStnClickedStaticDonate();
protected:
    afx_msg LRESULT OnLinkClicked(WPARAM wParam, LPARAM lParam);
public:
    afx_msg void OnPaint();
    afx_msg void OnDestroy();
    afx_msg void OnBnClickedCheckUpdate();
    afx_msg BOOL OnEraseBkgnd(CDC* pDC);
    afx_msg HBRUSH OnCtlColor(CDC* pDC, CWnd* pWnd, UINT nCtlColor);
};
