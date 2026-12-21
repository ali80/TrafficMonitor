#include "stdafx.h"
#include "DarkMode.h"
#include "TrafficMonitor.h"
#include "AboutDlg.h"
#include "MessageDlg.h"
#include "DrawCommon.h"

namespace
{
    const wchar_t* const SOURCE_URL = L"https://github.com/ali80/TrafficMonitor";
    const wchar_t* const ORIGINAL_URL = L"https://github.com/zhongyang219/TrafficMonitor";
}

BEGIN_MESSAGE_MAP(CAboutDlg, CBaseDialog)
    //ON_STN_CLICKED(IDC_STATIC_DONATE, &CAboutDlg::OnStnClickedStaticDonate)
    ON_MESSAGE(WM_LINK_CLICKED, &CAboutDlg::OnLinkClicked)
    ON_WM_PAINT()
    ON_WM_ERASEBKGND()
    ON_WM_CTLCOLOR()
    ON_WM_DESTROY()
    ON_BN_CLICKED(IDC_ABOUT_UPDATE_BUTTON, &CAboutDlg::OnBnClickedCheckUpdate)
END_MESSAGE_MAP()

CAboutDlg::CAboutDlg() : CBaseDialog(IDD_ABOUTBOX)
{
}

void CAboutDlg::DoDataExchange(CDataExchange* pDX)
{
    CBaseDialog::DoDataExchange(pDX);
    DDX_Control(pDX, IDC_ABOUT_RELEASE_LINK, m_release_link);
    DDX_Control(pDX, IDC_STATIC_GITHUB, m_github);
    DDX_Control(pDX, IDC_ABOUT_ORIGINAL_LINK, m_original_link);
    DDX_Control(pDX, IDC_STATIC_LICENSE, m_license);
    DDX_Control(pDX, IDC_STATIC_ACKNOWLEDGEMENT, m_acknowledgement);
    DDX_Control(pDX, IDC_OPENHARDWAREMONITOR_LINK, m_openhardwaremonitor_link);
    DDX_Control(pDX, IDC_TINYXML2_LINK, m_tinyxml2_link);
    DDX_Control(pDX, IDC_TRANSLATOR_STATIC, m_translator_static);
}

CString CAboutDlg::GetDonateList()
{
    return CCommon::GetTextResource(IDR_ACKNOWLEDGEMENT_TEXT, 2);
}

CString CAboutDlg::GetDialogName() const
{
    return _T("AboutDlg");
}

bool CAboutDlg::InitializeControls()
{
    RepositionTextBasedControls({
        { CtrlTextInfo::L4, IDC_ABOUT_RELEASE_LINK },
        { CtrlTextInfo::L3, IDC_STATIC_GITHUB }
        });
    RepositionTextBasedControls({
        { CtrlTextInfo::L4, IDC_ABOUT_ORIGINAL_LINK },
        { CtrlTextInfo::L3, IDC_STATIC_LICENSE },
        { CtrlTextInfo::L2, IDC_STATIC_ACKNOWLEDGEMENT }
        });
    RepositionTextBasedControls({
        { CtrlTextInfo::L4, IDC_ABOUT_UPDATE_BUTTON, CtrlTextInfo::W32 }
        });
    return true;
}

int CAboutDlg::TopOf(UINT id)
{
    CRect rect;
    GetDlgItem(id)->GetWindowRect(rect);
    ScreenToClient(rect);
    return rect.top;
}

BOOL CAboutDlg::OnInitDialog()
{
    CBaseDialog::OnInitDialog();
    SetRememberDlgSize(false);

    // Version, for example "1.87.0 (x64, full edition)"
    CString version = VERSION;
#ifdef _M_ARM64EC
    version += _T(" (Arm64EC, ");
#elif defined(_M_X64)
    version += _T(" (x64, ");
#else
    version += _T(" (x86, ");
#endif
#ifdef WITHOUT_TEMPERATURE
    version += CCommon::LoadText(IDS_ABOUT_LITE);
#else
    version += CCommon::LoadText(IDS_ABOUT_FULL);
#endif
    version += _T(")");
#ifdef _DEBUG
    version += _T(" (Debug)");
#endif
    SetDlgItemText(IDC_STATIC_VERSION, version);
    SetDlgItemText(IDC_ABOUT_BUILT_STATIC, CCommon::GetLastCompileTime());
    SetDlgItemText(IDC_STATIC_COPYRIGHT, CCommon::LoadTextFormat(IDS_ABOUT_BASED_ON, { COPYRITE_YEAR }));

    m_release_link.SetURL(CString(SOURCE_URL) + _T("/releases/tag/v") + VERSION);
    m_github.SetURL(SOURCE_URL);
    m_original_link.SetURL(ORIGINAL_URL);
    m_license.SetLinkIsURL(false);
    m_acknowledgement.SetLinkIsURL(false);
    m_openhardwaremonitor_link.SetURL(_T("https://github.com/LibreHardwareMonitor/LibreHardwareMonitor"));
    m_tinyxml2_link.SetURL(_T("https://github.com/leethomason/tinyxml2"));

    m_tool_tip.Create(this, TTS_ALWAYSTIP | TTS_NOPREFIX);
    m_tool_tip.SetDelayTime(300);   //设置延迟
    m_tool_tip.SetMaxTipWidth(800);
    for (CLinkStatic* link : { &m_release_link, &m_github, &m_original_link, &m_license, &m_acknowledgement, &m_openhardwaremonitor_link, &m_tinyxml2_link, &m_translator_static })
    {
        link->SetBackgroundColor(DarkMode::SysColor(COLOR_WINDOW));
        if (!link->GetURL().IsEmpty())
            m_tool_tip.AddTool(link, link->GetURL());
    }

    //设置翻译者信息
    const auto& language_info{ theApp.m_str_table.GetLanguageInfo() };
    if (language_info.translator.empty())           //没有翻译者时不显示翻译者信息
    {
        m_translator_static.ShowWindow(SW_HIDE);
    }
    m_translator_static.SetWindowTextW(theApp.m_str_table.LoadTextFormat(L"TXT_ABOUT_TRANSLATOR", { language_info.display_name, language_info.translator }).c_str());
    std::wstring translator_url{ language_info.translator_url };
    if (!translator_url.empty())     //显示翻译者的信息
    {
        //如果url中包含“@”但是前面没有“mailto:”，则在前面加上“mailto:”
        if (translator_url.find(L'@') != std::wstring::npos && (translator_url.size() < 7 || translator_url.substr(0, 7) != L"mailto:"))
            translator_url = L"mailto:" + translator_url;
        m_translator_static.SetURL(translator_url.c_str());
        m_tool_tip.AddTool(&m_translator_static, CCommon::LoadText(IDS_CONTACT_TRANSLATOR) + _T("\r\n") + translator_url.c_str());
    }

    LOGFONT font{};
    GetDlgItem(IDOK)->GetFont()->GetLogFont(&font);
    font.lfHeight = font.lfHeight * 19 / 10;
    font.lfWeight = FW_SEMIBOLD;
    m_title_font.CreateFontIndirect(&font);
    m_icon = static_cast<HICON>(LoadImage(AfxGetInstanceHandle(), MAKEINTRESOURCE(IDR_MAINFRAME), IMAGE_ICON, theApp.DPI(48), theApp.DPI(48), LR_DEFAULTCOLOR));

    return TRUE;  // return TRUE unless you set the focus to a control
                  // 异常: OCX 属性页应返回 FALSE
}

void CAboutDlg::OnDestroy()
{
    if (m_icon != NULL)
        DestroyIcon(m_icon);
    m_icon = NULL;
    CBaseDialog::OnDestroy();
}

void CAboutDlg::OnBnClickedCheckUpdate()
{
    theApp.CheckUpdateInThread(true);
}

BOOL CAboutDlg::PreTranslateMessage(MSG* pMsg)
{
    // TODO: 在此添加专用代码和/或调用基类
    if (pMsg->message == WM_MOUSEMOVE)
        m_tool_tip.RelayEvent(pMsg);

    return CBaseDialog::PreTranslateMessage(pMsg);
}

//void CAboutDlg::OnStnClickedStaticDonate()
//{
//  CDonateDlg donateDlg;
//  donateDlg.DoModal();
//}

afx_msg LRESULT CAboutDlg::OnLinkClicked(WPARAM wParam, LPARAM lParam)
{
    CWnd* pCtrl = (CWnd*)wParam;
    if (pCtrl == &m_acknowledgement)
    {
        CString strContent = GetDonateList();
        //strContent += _T("\r\n");
        //strContent += CCommon::LoadText(IDS_ACKNOWLEDGEMENT_EXPLAIN);
        CMessageDlg dlg;
        dlg.SetWindowTitle(CCommon::LoadText(IDS_TITLE_ACKNOWLEDGEMENT));
        //dlg.SetInfoText(CCommon::LoadText(IDS_THANKS_DONORS));
        dlg.SetMessageText(strContent);
        dlg.DoModal();
    }
    else if (pCtrl == &m_license)
    {
        CMessageDlg dlg;
        dlg.SetWindowTitle(CCommon::LoadText(IDS_LICENSE));
        dlg.SetInfoText(CCommon::LoadText(IDS_LICENSE_EXPLAIN));
        dlg.SetMessageText(CCommon::GetTextResource(IDR_LICENSE, 1));
        dlg.DoModal();
    }

    return 0;
}

void CAboutDlg::DrawHeader(CDC& dc, const CRect& rect)
{
    const bool dark = DarkMode::IsDark();
    dc.FillSolidRect(rect, dark ? RGB(38, 44, 54) : RGB(238, 245, 254));
    const int icon_size = theApp.DPI(48), margin = theApp.DPI(16);
    if (m_icon != NULL)
        DrawIconEx(dc.GetSafeHdc(), rect.left + margin, rect.top + (rect.Height() - icon_size) / 2, m_icon, icon_size, icon_size, 0, NULL, DI_NORMAL);

    const CString subtitle = CCommon::LoadText(IDS_ABOUT_CUSTOM_BUILD);
    dc.SetBkMode(TRANSPARENT);
    CFont* old_font = dc.SelectObject(&m_title_font);
    const int title_height = dc.GetTextExtent(APP_NAME).cy;
    dc.SelectObject(GetDlgItem(IDOK)->GetFont());
    const int subtitle_height = dc.GetTextExtent(subtitle).cy;
    const int x = rect.left + margin + icon_size + theApp.DPI(14);
    const int y = rect.top + (rect.Height() - title_height - subtitle_height) / 2;
    dc.SetTextColor(dark ? RGB(170, 200, 240) : RGB(0, 84, 153));
    dc.TextOut(x + 1, y + title_height, subtitle);
    dc.SelectObject(&m_title_font);
    dc.SetTextColor(DarkMode::SysColor(COLOR_WINDOWTEXT));
    dc.TextOut(x, y, APP_NAME);
    dc.SelectObject(old_font);
}

void CAboutDlg::OnPaint()
{
    CPaintDC dc(this);
    CRect client;
    GetClientRect(client);
    DrawHeader(dc, CRect(0, 0, client.right, TopOf(IDC_STATIC_VERSION) - theApp.DPI(12)));

    // Between this build and what it is based on
    const COLORREF line = DarkMode::IsDark() ? RGB(60, 60, 60) : RGB(225, 225, 225);
    const int margin = theApp.DPI(16);
    dc.FillSolidRect(margin, TopOf(IDC_STATIC_COPYRIGHT) - theApp.DPI(10), client.right - 2 * margin, theApp.DPI(1), line);
}


BOOL CAboutDlg::OnEraseBkgnd(CDC* pDC)
{
    CRect rect;
    GetClientRect(rect);
    const int footer = TopOf(IDOK) - theApp.DPI(10);
    pDC->FillSolidRect(CRect(0, 0, rect.right, footer), DarkMode::SysColor(COLOR_WINDOW));
    pDC->FillSolidRect(CRect(0, footer, rect.right, rect.bottom), DarkMode::SysColor(COLOR_BTNFACE));
    return TRUE;
}


HBRUSH CAboutDlg::OnCtlColor(CDC* pDC, CWnd* pWnd, UINT nCtlColor)
{
    HBRUSH hbr = CBaseDialog::OnCtlColor(pDC, pWnd, nCtlColor);
    if (nCtlColor == CTLCOLOR_STATIC)
    {
        static CBrush brush(DarkMode::SysColor(COLOR_WINDOW));
        static COLORREF brush_color = DarkMode::SysColor(COLOR_WINDOW);
        if (brush_color != DarkMode::SysColor(COLOR_WINDOW))
        {
            brush_color = DarkMode::SysColor(COLOR_WINDOW);
            brush.DeleteObject();
            brush.CreateSolidBrush(brush_color);
        }
        pDC->SetBkColor(brush_color);
        // Labels are quieter than the values
        if (pWnd->GetDlgCtrlID() == static_cast<int>(IDC_STATIC) || pWnd->GetDlgCtrlID() == 0xFFFF)
            pDC->SetTextColor(DarkMode::IsDark() ? RGB(160, 160, 160) : RGB(100, 100, 100));
        return brush;
    }
    return hbr;
}
