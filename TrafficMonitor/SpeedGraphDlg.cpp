// SpeedGraphDlg.cpp: the speeds of the last minutes, hour or day as a line chart
//

#include "stdafx.h"
#include "TrafficMonitor.h"
#include "TrafficMonitorDlg.h"
#include "SpeedGraphDlg.h"
#include "DarkMode.h"
#include "DrawCommonHelper.h"
#include <algorithm>
#include <cmath>

namespace
{
    const UINT_PTR REFRESH_TIMER_ID = 1;

    struct Colors
    {
        COLORREF surface, text, secondary, grid, download, upload;
    };
    // The blue/orange pair is checked for color blindness and for contrast on both surfaces
    const Colors LIGHT_COLORS{ RGB(255, 255, 255), RGB(25, 25, 25), RGB(102, 102, 102), RGB(231, 231, 231), RGB(37, 125, 224), RGB(244, 114, 48) };
    const Colors DARK_COLORS{ RGB(25, 25, 25), RGB(239, 239, 239), RGB(156, 156, 156), RGB(48, 48, 48), RGB(51, 140, 237), RGB(231, 102, 36) };

    Gdiplus::Color ToGdiplus(COLORREF color, BYTE alpha = 255)
    {
        return Gdiplus::Color(alpha, GetRValue(color), GetGValue(color), GetBValue(color));
    }

    // The distance between the grid lines: 1, 2, 5, 10, ... 500 KB, MB or GB, so that INTERVALS of them reach the maximum
    const int INTERVALS = 4;
    unsigned __int64 GridStep(unsigned __int64 maximum)
    {
        for (unsigned __int64 unit = 1024; ; unit *= 1024)
        {
            for (unsigned __int64 step : { 1, 2, 5, 10, 20, 50, 100, 200, 500 })
            {
                if (step * unit * INTERVALS >= maximum || unit >= (1ULL << 40))
                    return step * unit;
            }
        }
    }

    CString GridLabel(unsigned __int64 value)
    {
        const wchar_t* const units[] = { L"KB/s", L"MB/s", L"GB/s", L"TB/s" };
        if (value == 0)
            return _T("0");
        int unit = 0;
        double number = value / 1024.0;
        while (number >= 1000 && unit < 3)
        {
            number /= 1024;
            unit++;
        }
        CString text;
        text.Format(number == std::floor(number) ? _T("%.0f %s") : _T("%.1f %s"), number, units[unit]);
        return text;
    }
}

CSpeedGraphDlg* CSpeedGraphDlg::s_instance{};

IMPLEMENT_DYNAMIC(CSpeedGraphDlg, CBaseDialog)

CSpeedGraphDlg::CSpeedGraphDlg(CWnd* pParent)
    : CBaseDialog(IDD_SPEED_GRAPH_DIALOG, pParent)
{
}

void CSpeedGraphDlg::Show()
{
    if (s_instance == nullptr)
    {
        CSpeedGraphDlg* dlg = new CSpeedGraphDlg(theApp.m_pMainWnd);
        s_instance = dlg;
        if (!dlg->Create(IDD_SPEED_GRAPH_DIALOG, theApp.m_pMainWnd))
        {
            // PostNcDestroy has deleted it if the window was created at all
            if (s_instance != nullptr)
            {
                delete s_instance;
                s_instance = nullptr;
            }
            return;
        }
    }
    s_instance->ShowWindow(SW_SHOWNORMAL);
    s_instance->SetForegroundWindow();
}

void CSpeedGraphDlg::Toggle()
{
    if (s_instance != nullptr)
        s_instance->DestroyWindow();
    else
        Show();
}

CString CSpeedGraphDlg::GetDialogName() const
{
    return _T("SpeedGraphDlg");
}

void CSpeedGraphDlg::DoDataExchange(CDataExchange* pDX)
{
    CBaseDialog::DoDataExchange(pDX);
    DDX_Control(pDX, IDC_SPEED_GRAPH_RANGE_COMBO, m_range_combo);
}

void CSpeedGraphDlg::PostNcDestroy()
{
    CBaseDialog::PostNcDestroy();
    s_instance = nullptr;
    delete this;
}

void CSpeedGraphDlg::OnOK()
{
}

void CSpeedGraphDlg::OnCancel()
{
    DestroyWindow();
}

BEGIN_MESSAGE_MAP(CSpeedGraphDlg, CBaseDialog)
    ON_WM_TIMER()
    ON_WM_PAINT()
    ON_WM_ERASEBKGND()
    ON_WM_SIZE()
    ON_WM_MOUSEMOVE()
    ON_WM_MOUSELEAVE()
    ON_CBN_SELCHANGE(IDC_SPEED_GRAPH_RANGE_COMBO, &CSpeedGraphDlg::OnCbnSelchangeRangeCombo)
END_MESSAGE_MAP()

BOOL CSpeedGraphDlg::OnInitDialog()
{
    CBaseDialog::OnInitDialog();
    SetIcon(theApp.GetMenuIcon(IDI_STATISTICS), FALSE);

    m_range_combo.AddString(CCommon::LoadText(IDS_SPEED_GRAPH_5_MINUTES));
    m_range_combo.AddString(CCommon::LoadText(IDS_SPEED_GRAPH_HOUR));
    m_range_combo.AddString(CCommon::LoadText(IDS_SPEED_GRAPH_DAY));
    m_range_combo.SetCurSel(m_range);

    // At the edge of the screen where the mouse is, normally just above the taskbar window
    CPoint cursor;
    GetCursorPos(&cursor);
    MONITORINFO info{ sizeof(info) };
    if (GetMonitorInfo(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &info))
    {
        CRect rect;
        GetWindowRect(rect);
        const CRect work(info.rcWork);
        const int gap = theApp.DPI(8);
        rect.MoveToXY(cursor.x - rect.Width() / 2, cursor.y > work.CenterPoint().y ? work.bottom - rect.Height() - gap : work.top + gap);
        rect.MoveToX((std::max)(static_cast<int>(work.left) + gap, (std::min)(static_cast<int>(rect.left), static_cast<int>(work.right) - rect.Width() - gap)));
        SetWindowPos(nullptr, rect.left, rect.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    }

    SetTimer(REFRESH_TIMER_ID, 1000, nullptr);
    return TRUE;
}

void CSpeedGraphDlg::OnTimer(UINT_PTR nIDEvent)
{
    if (nIDEvent == REFRESH_TIMER_ID)
        Invalidate(FALSE);
    CBaseDialog::OnTimer(nIDEvent);
}

void CSpeedGraphDlg::OnPaint()
{
    CPaintDC dc(this);
    CRect client;
    GetClientRect(client);
    if (client.IsRectEmpty())
        return;
    CDrawDoubleBuffer buffer(&dc, client);
    Draw(*buffer.GetMemDC(), client);
}

BOOL CSpeedGraphDlg::OnEraseBkgnd(CDC* pDC)
{
    return TRUE;        // OnPaint draws everything
}

void CSpeedGraphDlg::OnSize(UINT nType, int cx, int cy)
{
    CBaseDialog::OnSize(nType, cx, cy);
    Invalidate(FALSE);
}

void CSpeedGraphDlg::OnMouseMove(UINT nFlags, CPoint point)
{
    TRACKMOUSEEVENT track{ sizeof(track), TME_LEAVE, m_hWnd };
    TrackMouseEvent(&track);
    m_mouse = point;
    Invalidate(FALSE);
    CBaseDialog::OnMouseMove(nFlags, point);
}

void CSpeedGraphDlg::OnMouseLeave()
{
    m_mouse = CPoint(-1, -1);
    Invalidate(FALSE);
    CBaseDialog::OnMouseLeave();
}

void CSpeedGraphDlg::OnCbnSelchangeRangeCombo()
{
    m_range = (std::max)(0, m_range_combo.GetCurSel());
    Invalidate(FALSE);
}

void CSpeedGraphDlg::Draw(CDC& dc, const CRect& client)
{
    const Colors& colors = DarkMode::IsDark() ? DARK_COLORS : LIGHT_COLORS;
    const auto range = static_cast<SpeedHistory::Range>(m_range);
    const std::vector<SpeedHistory::Sample> samples = CTrafficMonitorDlg::Instance()->GetSpeedHistory(range);
    const int count = static_cast<int>(samples.size());

    dc.FillSolidRect(client, colors.surface);
    dc.SetBkMode(TRANSPARENT);
    CFont* old_font = dc.SelectObject(GetFont());
    const int line_height = dc.GetTextExtent(_T("0")).cy;
    const int gap = theApp.DPI(8);

    auto draw_text = [&](const CString& text, const CRect& rect, COLORREF color, UINT format)
    {
        dc.SetTextColor(color);
        dc.DrawText(text, CRect(rect), format | DT_SINGLELINE | DT_NOPREFIX | DT_VCENTER);
    };
    auto speed_text = [](unsigned __int64 speed) { return CCommon::DataSizeToString(speed) + _T("/s"); };

    Gdiplus::Graphics graphics(dc.GetSafeHdc());
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const float line_width = static_cast<float>(theApp.DPI(2));
    const int key_width = theApp.DPI(16);
    auto draw_key = [&](int x, int y, COLORREF color)
    {
        Gdiplus::Pen pen(ToGdiplus(color), line_width);
        graphics.DrawLine(&pen, x, y, x + key_width, y);
    };

    // Legend with the current speeds, next to the selection of the range
    CRect combo;
    m_range_combo.GetWindowRect(combo);
    ScreenToClient(combo);
    {
        int x = combo.right + 2 * gap;
        const SpeedHistory::Sample now = samples.back();
        const std::pair<const wchar_t*, unsigned __int64> series[]{ { IDS_DOWNLOAD, now.down }, { IDS_UPLOAD, now.up } };
        for (int i = 0; i < 2; i++)
        {
            draw_key(x, combo.CenterPoint().y, i == 0 ? colors.download : colors.upload);
            x += key_width + gap / 2;
            const CString name = CCommon::LoadText(series[i].first);
            CRect rect(x, combo.top, client.right, combo.bottom);
            draw_text(name, rect, colors.secondary, DT_LEFT);
            x += dc.GetTextExtent(name).cx + gap / 2;
            rect.left = x;
            const CString value = speed_text(series[i].second);
            draw_text(value, rect, colors.text, DT_LEFT);
            // Room for the longest value, so that the second entry does not move
            x += (std::max)(dc.GetTextExtent(value).cx, dc.GetTextExtent(_T("8888.88 MB/s")).cx) + 2 * gap;
        }
    }

    unsigned __int64 maximum = 10 * 1024;
    bool any = false;
    for (const auto& sample : samples)
    {
        maximum = (std::max)({ maximum, static_cast<unsigned __int64>(sample.down), static_cast<unsigned __int64>(sample.up) });
        any = any || sample.valid;
    }
    const unsigned __int64 step = GridStep(maximum);
    const unsigned __int64 top_value = step * INTERVALS;

    int label_width = 0;
    for (int i = 0; i <= INTERVALS; i++)
        label_width = (std::max)(label_width, static_cast<int>(dc.GetTextExtent(GridLabel(step * i)).cx));
    m_plot = CRect(client.left + gap + label_width + gap, combo.bottom + gap + line_height / 2, client.right - 2 * gap, client.bottom - gap - line_height - gap / 2);
    if (m_plot.Width() < 20 || m_plot.Height() < 20)
    {
        dc.SelectObject(old_font);
        return;
    }

    // Grid and its labels
    for (int i = 0; i <= INTERVALS; i++)
    {
        const int y = m_plot.bottom - m_plot.Height() * i / INTERVALS;
        dc.FillSolidRect(m_plot.left, y, m_plot.Width(), 1, colors.grid);
        draw_text(GridLabel(step * i), CRect(client.left, y - line_height, m_plot.left - gap, y + line_height), colors.secondary, DT_RIGHT);
    }
    const __int64 total_seconds = static_cast<__int64>(SpeedHistory::SlotTime(range)) * (count - 1) / 1000;
    const __int64 tick_seconds = (range == SpeedHistory::RANGE_5_MINUTES ? 60 : range == SpeedHistory::RANGE_HOUR ? 600 : 4 * 3600);
    const CTime now = CTime::GetCurrentTime();
    // Labels at full minutes or hours
    CTime tick = now - CTimeSpan(range == SpeedHistory::RANGE_DAY ? (now.GetHour() % 4) * 3600 + now.GetMinute() * 60 + now.GetSecond()
        : range == SpeedHistory::RANGE_HOUR ? (now.GetMinute() % 10) * 60 + now.GetSecond() : now.GetSecond());
    for (; (now - tick).GetTotalSeconds() <= total_seconds; tick -= CTimeSpan(tick_seconds))
    {
        const int x = m_plot.right - static_cast<int>((now - tick).GetTotalSeconds() * m_plot.Width() / total_seconds);
        const CString label = tick.Format(_T("%H:%M"));
        const int half = dc.GetTextExtent(label).cx / 2;
        dc.FillSolidRect(x, m_plot.bottom, 1, theApp.DPI(4), colors.grid);
        if (x - half >= m_plot.left - gap && x + half <= client.right)
            draw_text(label, CRect(x - half - 2, m_plot.bottom + gap / 2, x + half + 2, m_plot.bottom + gap / 2 + line_height), colors.secondary, DT_CENTER);
    }

    // The lines, interrupted where nothing was measured
    auto x_of = [&](int index) { return m_plot.left + static_cast<float>(m_plot.Width()) * index / (count - 1); };
    auto y_of = [&](unsigned __int64 value) { return m_plot.bottom - static_cast<float>(static_cast<double>(m_plot.Height()) * value / top_value); };
    for (int i = 0; i < 2; i++)
    {
        const COLORREF color = (i == 0 ? colors.download : colors.upload);
        auto value_of = [&](const SpeedHistory::Sample& sample) { return i == 0 ? sample.down : sample.up; };
        Gdiplus::Pen pen(ToGdiplus(color), line_width);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        Gdiplus::SolidBrush wash(ToGdiplus(color, 26));
        for (int start = 0; start < count;)
        {
            if (!samples[start].valid)
            {
                start++;
                continue;
            }
            std::vector<Gdiplus::PointF> points;
            int index = start;
            for (; index < count && samples[index].valid; index++)
                points.emplace_back(x_of(index), y_of(value_of(samples[index])));
            start = index;
            if (points.size() == 1)
                points.emplace_back(points[0].X + 0.5f, points[0].Y);
            std::vector<Gdiplus::PointF> area = points;
            area.emplace_back(points.back().X, static_cast<float>(m_plot.bottom));
            area.emplace_back(points.front().X, static_cast<float>(m_plot.bottom));
            graphics.FillPolygon(&wash, area.data(), static_cast<int>(area.size()));
            graphics.DrawLines(&pen, points.data(), static_cast<int>(points.size()));
        }
    }
    if (!any)
        draw_text(CCommon::LoadText(IDS_SPEED_GRAPH_EMPTY), m_plot, colors.secondary, DT_CENTER);

    // The values at the mouse position
    CRect hover_area = m_plot;
    hover_area.InflateRect(gap, gap);
    if (hover_area.PtInRect(m_mouse))
    {
        const int index = (std::min)((std::max)(static_cast<int>(std::lround(static_cast<double>(m_mouse.x - m_plot.left) * (count - 1) / m_plot.Width())), 0), count - 1);
        const SpeedHistory::Sample& sample = samples[index];
        if (sample.valid)
        {
            const int x = static_cast<int>(x_of(index));
            dc.FillSolidRect(x, m_plot.top, 1, m_plot.Height(), colors.secondary);
            for (int i = 0; i < 2; i++)
            {
                const float radius = static_cast<float>(theApp.DPI(4)), ring = static_cast<float>(theApp.DPI(6));
                const float y = y_of(i == 0 ? sample.down : sample.up);
                Gdiplus::SolidBrush surface(ToGdiplus(colors.surface)), dot(ToGdiplus(i == 0 ? colors.download : colors.upload));
                graphics.FillEllipse(&surface, x - ring, y - ring, 2 * ring, 2 * ring);
                graphics.FillEllipse(&dot, x - radius, y - radius, 2 * radius, 2 * radius);
            }

            const CTime time = now - CTimeSpan(static_cast<__int64>(SpeedHistory::SlotTime(range)) * (count - 1 - index) / 1000);
            const CString lines[]{ time.Format(range == SpeedHistory::RANGE_5_MINUTES ? _T("%H:%M:%S") : _T("%H:%M")), speed_text(sample.down), speed_text(sample.up) };
            int width = dc.GetTextExtent(lines[0]).cx;
            for (int i = 1; i < 3; i++)
                width = (std::max)(width, key_width + gap / 2 + static_cast<int>(dc.GetTextExtent(lines[i]).cx));
            CRect box(CPoint(x + gap, m_plot.top + gap), CSize(width + 2 * gap, 3 * line_height + 2 * gap));
            if (box.right > m_plot.right)
                box.MoveToX(x - gap - box.Width());
            dc.FillSolidRect(box, colors.grid);
            box.DeflateRect(1, 1);
            dc.FillSolidRect(box, colors.surface);
            CRect row(box.left + gap, box.top + gap, box.right, box.top + gap + line_height);
            draw_text(lines[0], row, colors.secondary, DT_LEFT);
            for (int i = 1; i < 3; i++)
            {
                row.OffsetRect(0, line_height);
                draw_key(row.left, row.CenterPoint().y, i == 1 ? colors.download : colors.upload);
                draw_text(lines[i], CRect(row.left + key_width + gap / 2, row.top, row.right, row.bottom), colors.text, DT_LEFT);
            }
        }
    }
    dc.SelectObject(old_font);
}
