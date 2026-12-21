// SteadyToolTipCtrl.cpp: a tooltip that keeps its size while it is shown
//

#include "stdafx.h"
#include "SteadyToolTipCtrl.h"
#include <algorithm>

BEGIN_MESSAGE_MAP(CSteadyToolTipCtrl, CToolTipCtrl)
    ON_WM_WINDOWPOSCHANGING()
END_MESSAGE_MAP()

void CSteadyToolTipCtrl::OnWindowPosChanging(WINDOWPOS* lpwndpos)
{
    CToolTipCtrl::OnWindowPosChanging(lpwndpos);

    if (lpwndpos->flags & SWP_HIDEWINDOW)
    {
        m_min_size = CSize();
        return;
    }
    const bool visible = (IsWindowVisible() != FALSE);
    if (!visible)
        m_min_size = CSize();       // appearing now (or moved while hidden): start from the size of its text
    if (lpwndpos->flags & SWP_NOSIZE)
        return;
    if (!visible && !(lpwndpos->flags & SWP_SHOWWINDOW))
        return;

    CRect current;
    GetWindowRect(current);
    const bool keep_position = (lpwndpos->flags & SWP_NOMOVE) != 0;
    // Where the tooltip wants to be, with the size of its new text
    CRect wanted(CPoint(keep_position ? current.left : lpwndpos->x, keep_position ? current.top : lpwndpos->y),
        CSize(lpwndpos->cx, lpwndpos->cy));

    CSize size((std::max)(wanted.Width(), static_cast<int>(m_min_size.cx)), (std::max)(wanted.Height(), static_cast<int>(m_min_size.cy)));
    m_min_size = size;
    if (size == wanted.Size())
        return;

    // Grow it from the edge it is placed against: a tooltip above or left of the cursor keeps its bottom or right edge
    CPoint cursor;
    if (!GetCursorPos(&cursor))
        cursor = wanted.TopLeft();
    CRect rect(wanted.TopLeft(), size);
    if (wanted.bottom <= cursor.y)
        rect.MoveToY(wanted.bottom - size.cy);
    if (wanted.right <= cursor.x)
        rect.MoveToX(wanted.right - size.cx);

    // And keep it on its screen
    MONITORINFO info{ sizeof(MONITORINFO) };
    if (GetMonitorInfo(MonitorFromRect(&wanted, MONITOR_DEFAULTTONEAREST), &info))
    {
        const CRect screen(info.rcMonitor);
        if (rect.right > screen.right)
            rect.MoveToX(screen.right - rect.Width());
        if (rect.bottom > screen.bottom)
            rect.MoveToY(screen.bottom - rect.Height());
        if (rect.left < screen.left)
            rect.MoveToX(screen.left);
        if (rect.top < screen.top)
            rect.MoveToY(screen.top);
    }

    lpwndpos->x = rect.left;
    lpwndpos->y = rect.top;
    lpwndpos->cx = rect.Width();
    lpwndpos->cy = rect.Height();
    lpwndpos->flags &= ~SWP_NOMOVE;
}

void CTooltipLines::AddLine(CString& text, const CString& label, const std::vector<Part>& parts)
{
    CString values;
    for (const auto& part : parts)
    {
        if (part.show && part.has_value)
            m_shown |= part.line;
        if (!part.show || (m_shown & part.line) == 0)
            continue;
        if (!values.IsEmpty())
            values += _T("  ");
        values += part.has_value ? part.value : CString(_T("\u2014"));
    }
    if (!values.IsEmpty())
        text += _T("\r\n") + label + _T(": ") + values;
}

CString CTooltipLines::Percent(int value)
{
    CString text;
    text.Format(_T("%d %%"), value);
    return text;
}
