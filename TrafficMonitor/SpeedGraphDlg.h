#pragma once
#include "BaseDialog.h"
#include "SpeedHistory.h"

// The speeds of the last minutes, hour or day as a line chart. Opened from the menus or by clicking the taskbar window;
// it does not block the other windows.
class CSpeedGraphDlg : public CBaseDialog
{
    DECLARE_DYNAMIC(CSpeedGraphDlg)

public:
    static void Show();
    static void Toggle();       // closes it when it is open

private:
    explicit CSpeedGraphDlg(CWnd* pParent);
    static CSpeedGraphDlg* s_instance;

    CComboBox m_range_combo;
    int m_range{ SpeedHistory::RANGE_5_MINUTES };
    CPoint m_mouse{ -1, -1 };
    CRect m_plot;               // where the lines are drawn (client coordinates)

    void Draw(CDC& dc, const CRect& client);

    virtual CString GetDialogName() const override;
    virtual void DoDataExchange(CDataExchange* pDX);
    virtual void PostNcDestroy();
    virtual void OnOK();
    virtual void OnCancel();

    DECLARE_MESSAGE_MAP()

public:
    virtual BOOL OnInitDialog();
    afx_msg void OnTimer(UINT_PTR nIDEvent);
    afx_msg void OnPaint();
    afx_msg BOOL OnEraseBkgnd(CDC* pDC);
    afx_msg void OnSize(UINT nType, int cx, int cy);
    afx_msg void OnMouseMove(UINT nFlags, CPoint point);
    afx_msg void OnMouseLeave();
    afx_msg void OnCbnSelchangeRangeCombo();
};
