// DarkMode.cpp: dark colors for the program's own windows
//

#include "stdafx.h"
#include "DarkMode.h"
#include "TrafficMonitor.h"
#include <dwmapi.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <commctrl.h>

#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "dwmapi.lib")

namespace
{
    const COLORREF DIALOG_BACK = RGB(32, 32, 32);
    const COLORREF FIELD_BACK = RGB(25, 25, 25);        // lists, edit boxes
    const COLORREF TEXT = RGB(239, 239, 239);
    const COLORREF TEXT_DISABLED = RGB(125, 125, 125);
    const COLORREF BORDER = RGB(75, 75, 75);
    const COLORREF TAB_BACK = RGB(45, 45, 45);
    const COLORREF LINK = RGB(110, 180, 255);
    const UINT_PTR SUBCLASS_ID = 0x444D;                // "DM"

    enum class PreferredAppMode { Default, AllowDark, ForceDark, ForceLight };
    using SetPreferredAppModeFunc = PreferredAppMode(WINAPI*)(PreferredAppMode);    // uxtheme ordinal 135
    using AllowDarkModeForWindowFunc = bool (WINAPI*)(HWND, bool);                  // 133
    using VoidFunc = void (WINAPI*)();                                              // 104, 136

    AllowDarkModeForWindowFunc g_allow_dark{};
    VoidFunc g_refresh_policy{};
    VoidFunc g_flush_menu_themes{};
    bool g_supported{};
    int g_window_theme{};
    bool g_dark{};

    bool ReadDark()
    {
        if (!g_supported || g_window_theme == 1)
            return false;
        HIGHCONTRAST contrast{ sizeof(contrast) };
        if (SystemParametersInfo(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) && (contrast.dwFlags & HCF_HIGHCONTRASTON))
            return false;
        if (g_window_theme == 2)
            return true;
        DWORD light = 1;
        DWORD size = sizeof(light);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
        return light == 0;
    }

    HBRUSH FieldBrush()
    {
        static HBRUSH brush = CreateSolidBrush(FIELD_BACK);
        return brush;
    }

    CString ClassOf(HWND window)
    {
        TCHAR name[64]{};
        GetClassName(window, name, 64);
        return name;
    }

    // Draws into a bitmap first, so nothing flickers
    template<typename Draw>
    void PaintBuffered(HWND window, Draw draw)
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(window, &ps);
        CRect rect;
        GetClientRect(window, rect);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, (std::max)(1, rect.Width()), (std::max)(1, rect.Height()));
        HGDIOBJ old_bitmap = SelectObject(mem, bitmap);
        HFONT font = reinterpret_cast<HFONT>(SendMessage(window, WM_GETFONT, 0, 0));
        HGDIOBJ old_font = SelectObject(mem, font != NULL ? font : GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(mem, TRANSPARENT);
        draw(mem, rect);
        BitBlt(dc, 0, 0, rect.Width(), rect.Height(), mem, 0, 0, SRCCOPY);
        SelectObject(mem, old_font);
        SelectObject(mem, old_bitmap);
        DeleteObject(bitmap);
        DeleteDC(mem);
        EndPaint(window, &ps);
    }

    void Fill(HDC dc, const CRect& rect, COLORREF color)
    {
        SetDCBrushColor(dc, color);
        FillRect(dc, rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }

    CString TextOf(HWND window)
    {
        CString text;
        const int length = GetWindowTextLength(window);
        GetWindowText(window, text.GetBuffer(length + 1), length + 1);
        text.ReleaseBuffer();
        return text;
    }

    bool HasState(HWND window, WPARAM hidden_flag)      // UISF_HIDEFOCUS, UISF_HIDEACCEL
    {
        return (SendMessage(window, WM_QUERYUISTATE, 0, 0) & hidden_flag) == 0;
    }

    // Check boxes and radio buttons: the theme draws the box, the text is drawn here (the theme's text is black)
    void PaintCheck(HWND window, HDC dc, CRect rect, bool radio)
    {
        Fill(dc, rect, DIALOG_BACK);
        const LRESULT check = SendMessage(window, BM_GETCHECK, 0, 0);
        const LRESULT button = SendMessage(window, BM_GETSTATE, 0, 0);
        const bool enabled = IsWindowEnabled(window) != FALSE;
        int state = !enabled ? CBS_UNCHECKEDDISABLED : (button & BST_PUSHED) ? CBS_UNCHECKEDPRESSED : (button & BST_HOT) ? CBS_UNCHECKEDHOT : CBS_UNCHECKEDNORMAL;
        if (check == BST_CHECKED)
            state += 4;         // the checked states follow the unchecked ones, for radio buttons too
        else if (check == BST_INDETERMINATE && !radio)
            state += 8;
        const int part = radio ? BP_RADIOBUTTON : BP_CHECKBOX;
        SIZE box{ 13, 13 };
        HTHEME theme = OpenThemeData(window, L"Button");
        if (theme != NULL)
        {
            GetThemePartSize(theme, dc, part, state, NULL, TS_DRAW, &box);
            CRect box_rect(CPoint(0, (rect.Height() - box.cy) / 2), box);
            DrawThemeBackground(theme, dc, part, state, box_rect, NULL);
            CloseThemeData(theme);
        }
        CRect text_rect = rect;
        text_rect.left = box.cx + box.cx / 4;
        SetTextColor(dc, enabled ? TEXT : TEXT_DISABLED);
        UINT format = DT_LEFT | DT_VCENTER | (HasState(window, UISF_HIDEACCEL) ? 0 : DT_HIDEPREFIX);
        const CString text = TextOf(window);
        if (GetWindowLong(window, GWL_STYLE) & BS_MULTILINE)
        {
            CRect needed = text_rect;
            DrawText(dc, text, -1, needed, format | DT_WORDBREAK | DT_CALCRECT);
            text_rect.top += (std::max)(0, (text_rect.Height() - needed.Height()) / 2);
            format |= DT_WORDBREAK;
        }
        else
        {
            format |= DT_SINGLELINE;
        }
        DrawText(dc, text, -1, text_rect, format);
        if (GetFocus() == window && HasState(window, UISF_HIDEFOCUS))
        {
            CRect focus = text_rect;
            DrawText(dc, text, -1, focus, format | DT_CALCRECT);
            focus.OffsetRect(0, (std::max)(0, (rect.Height() - focus.Height()) / 2));
            focus.InflateRect(1, 0);
            SetTextColor(dc, TEXT);
            SetBkColor(dc, DIALOG_BACK);
            DrawFocusRect(dc, focus);
        }
    }

    void PaintGroupBox(HWND window)
    {
        // Not buffered: a group box lies over the controls in it, only its frame and text may be drawn
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(window, &ps);
        CRect rect;
        GetClientRect(window, rect);
        HFONT font = reinterpret_cast<HFONT>(SendMessage(window, WM_GETFONT, 0, 0));
        HGDIOBJ old_font = SelectObject(dc, font != NULL ? font : GetStockObject(DEFAULT_GUI_FONT));
        const CString text = TextOf(window);
        CRect text_rect(rect.left + 9, rect.top, rect.right - 9, rect.top);
        DrawText(dc, text, -1, text_rect, DT_SINGLELINE | DT_CALCRECT);
        CRect frame = rect;
        frame.top += text_rect.Height() / 2;
        HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        HGDIOBJ old_pen = SelectObject(dc, GetStockObject(DC_PEN));
        SetDCPenColor(dc, BORDER);
        Rectangle(dc, frame.left, frame.top, frame.right, frame.bottom);
        if (!text.IsEmpty())
        {
            CRect back = text_rect;
            back.InflateRect(3, 0);
            Fill(dc, back, DIALOG_BACK);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, IsWindowEnabled(window) ? TEXT : TEXT_DISABLED);
            DrawText(dc, text, -1, text_rect, DT_SINGLELINE | DT_HIDEPREFIX);
        }
        SelectObject(dc, old_pen);
        SelectObject(dc, old_brush);
        SelectObject(dc, old_font);
        EndPaint(window, &ps);
    }

    void PaintTabs(HWND window, HDC dc, CRect rect)
    {
        Fill(dc, rect, DIALOG_BACK);
        const int selected = TabCtrl_GetCurSel(window);
        const int count = TabCtrl_GetItemCount(window);
        HIMAGELIST images = TabCtrl_GetImageList(window);
        int bottom = rect.top;
        for (int i = 0; i < count; i++)
        {
            CRect item;
            TabCtrl_GetItemRect(window, i, item);
            bottom = (std::max)(bottom, static_cast<int>(item.bottom));
            if (i == selected)
                Fill(dc, item, TAB_BACK);
            TCHAR text[256]{};
            TCITEM info{};
            info.mask = TCIF_TEXT | TCIF_IMAGE;
            info.pszText = text;
            info.cchTextMax = 256;
            info.iImage = -1;
            TabCtrl_GetItem(window, i, &info);
            int icon_width = 0, icon_height = 0;
            if (images != NULL && info.iImage >= 0)
                ImageList_GetIconSize(images, &icon_width, &icon_height);
            CSize text_size;
            GetTextExtentPoint32(dc, text, lstrlen(text), &text_size);
            const int gap = icon_width > 0 ? icon_width / 4 : 0;
            int x = item.left + (item.Width() - text_size.cx - icon_width - gap) / 2;
            if (icon_width > 0)
                ImageList_Draw(images, info.iImage, dc, x, item.top + (item.Height() - icon_height) / 2, ILD_TRANSPARENT);
            CRect text_rect(x + icon_width + gap, item.top, item.right, item.bottom);
            SetTextColor(dc, i == selected ? TEXT : RGB(190, 190, 190));
            DrawText(dc, text, -1, text_rect, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            if (i == selected)
                Fill(dc, CRect(item.left, item.bottom - 2, item.right, item.bottom), LINK);
        }
        CRect page(rect.left, bottom, rect.right, rect.bottom);
        SetDCBrushColor(dc, BORDER);
        FrameRect(dc, page, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }

    // Disabled labels: Windows draws them with a light outline
    void PaintLabel(HWND window, HDC dc, CRect rect)
    {
        Fill(dc, rect, DIALOG_BACK);
        SetTextColor(dc, IsWindowEnabled(window) ? TEXT : TEXT_DISABLED);
        const LONG type = GetWindowLong(window, GWL_STYLE) & SS_TYPEMASK;
        UINT format = (type == SS_CENTER ? DT_CENTER : type == SS_RIGHT ? DT_RIGHT : DT_LEFT) | DT_WORDBREAK | DT_EXPANDTABS;
        DrawText(dc, TextOf(window), -1, rect, format | DT_HIDEPREFIX);
    }

    // The arrows of number fields
    void PaintSpin(HWND window, HDC dc, CRect rect)
    {
        Fill(dc, rect, TAB_BACK);
        SetDCBrushColor(dc, BORDER);
        FrameRect(dc, rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        const int middle = rect.Height() / 2;
        Fill(dc, CRect(rect.left, middle, rect.right, middle + 1), BORDER);
        SetDCBrushColor(dc, IsWindowEnabled(window) ? TEXT : TEXT_DISABLED);
        HGDIOBJ old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
        HGDIOBJ old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
        const int size = (std::max)(2, rect.Width() / 6), x = rect.CenterPoint().x;
        for (int direction : { -1, 1 })
        {
            const int y = (direction < 0 ? middle / 2 : middle + middle / 2) - direction * size / 2;
            const POINT arrow[3] = { { x - size, y }, { x + size + 1, y }, { x, y + direction * (size + 1) } };
            Polygon(dc, arrow, 3);
        }
        SelectObject(dc, old_pen);
        SelectObject(dc, old_brush);
    }

    enum Kind { KIND_CHECK, KIND_RADIO, KIND_GROUP, KIND_TAB, KIND_LIST, KIND_LABEL, KIND_SPIN };

    LRESULT CALLBACK ControlProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR kind)
    {
        switch (message)
        {
        case WM_NCDESTROY:
            RemoveWindowSubclass(window, ControlProc, id);
            break;
        case WM_PAINT:
            if (kind == KIND_CHECK || kind == KIND_RADIO)
            {
                PaintBuffered(window, [&](HDC dc, const CRect& rect) { PaintCheck(window, dc, rect, kind == KIND_RADIO); });
                return 0;
            }
            if (kind == KIND_GROUP)
            {
                PaintGroupBox(window);
                return 0;
            }
            if (kind == KIND_TAB)
            {
                PaintBuffered(window, [&](HDC dc, const CRect& rect) { PaintTabs(window, dc, rect); });
                return 0;
            }
            if (kind == KIND_SPIN)
            {
                PaintBuffered(window, [&](HDC dc, const CRect& rect) { PaintSpin(window, dc, rect); });
                return 0;
            }
            if (kind == KIND_LABEL && !IsWindowEnabled(window))
            {
                PaintBuffered(window, [&](HDC dc, const CRect& rect) { PaintLabel(window, dc, rect); });
                return 0;
            }
            break;
        case WM_ERASEBKGND:
            if (kind != KIND_LIST && kind != KIND_LABEL)
                return TRUE;
            break;
        case WM_NOTIFY:
            // The texts of the header of a list are black in the dark theme too
            if (kind == KIND_LIST && reinterpret_cast<NMHDR*>(lparam)->code == NM_CUSTOMDRAW
                && reinterpret_cast<NMHDR*>(lparam)->hwndFrom == ListView_GetHeader(window))
            {
                auto* draw = reinterpret_cast<NMCUSTOMDRAW*>(lparam);
                if (draw->dwDrawStage == CDDS_PREPAINT)
                    return CDRF_NOTIFYITEMDRAW;
                if (draw->dwDrawStage == CDDS_ITEMPREPAINT)
                {
                    SetTextColor(draw->hdc, TEXT);
                    return CDRF_DODEFAULT;
                }
            }
            break;
        case BM_SETCHECK:
        case BM_SETSTATE:
        case WM_ENABLE:
        case WM_SETTEXT:
        case WM_UPDATEUISTATE:
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            // The control draws itself for these at once, in its light colors
            if (kind == KIND_CHECK || kind == KIND_RADIO || kind == KIND_GROUP || (kind == KIND_LABEL && !IsWindowEnabled(window)))
            {
                const bool visible = IsWindowVisible(window) != FALSE;
                if (visible)
                    DefSubclassProc(window, WM_SETREDRAW, FALSE, 0);
                const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
                if (visible)
                {
                    DefSubclassProc(window, WM_SETREDRAW, TRUE, 0);
                    InvalidateRect(window, nullptr, FALSE);
                }
                return result;
            }
            break;
        }
        return DefSubclassProc(window, message, wparam, lparam);
    }

    void ApplyToControl(HWND window)
    {
        g_allow_dark(window, true);
        const CString name = ClassOf(window);
        auto theme = [](HWND target, LPCWSTR app) { SetWindowTheme(target, app, nullptr); };
        auto subclass = [&](Kind kind) { SetWindowSubclass(window, ControlProc, SUBCLASS_ID, kind); };

        if (name.CompareNoCase(_T("Button")) == 0)
        {
            theme(window, L"DarkMode_Explorer");
            const LONG style = GetWindowLong(window, GWL_STYLE);
            const LONG type = style & BS_TYPEMASK;
            if (type == BS_GROUPBOX)
                subclass(KIND_GROUP);
            else if ((type == BS_CHECKBOX || type == BS_AUTOCHECKBOX || type == BS_3STATE || type == BS_AUTO3STATE) && !(style & BS_PUSHLIKE))
                subclass(KIND_CHECK);
            else if ((type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON) && !(style & BS_PUSHLIKE))
                subclass(KIND_RADIO);
        }
        else if (name.CompareNoCase(_T("ComboBox")) == 0)
        {
            theme(window, L"DarkMode_CFD");
            COMBOBOXINFO info{ sizeof(info) };
            if (GetComboBoxInfo(window, &info) && info.hwndList != NULL)
            {
                g_allow_dark(info.hwndList, true);
                theme(info.hwndList, L"DarkMode_Explorer");
            }
        }
        else if (name.CompareNoCase(WC_LISTVIEW) == 0)
        {
            theme(window, L"DarkMode_Explorer");
            ListView_SetBkColor(window, FIELD_BACK);
            ListView_SetTextBkColor(window, FIELD_BACK);
            ListView_SetTextColor(window, TEXT);
            HWND header = ListView_GetHeader(window);
            if (header != NULL)
            {
                g_allow_dark(header, true);
                theme(header, L"DarkMode_ItemsView");
            }
            HWND tips = ListView_GetToolTips(window);
            if (tips != NULL)
                theme(tips, L"DarkMode_Explorer");
            subclass(KIND_LIST);
        }
        else if (name.CompareNoCase(WC_TABCONTROL) == 0)
        {
            subclass(KIND_TAB);
        }
        else if (name.CompareNoCase(UPDOWN_CLASS) == 0)
        {
            subclass(KIND_SPIN);
        }
        else if (name.CompareNoCase(_T("Edit")) == 0)
        {
            theme(window, L"DarkMode_CFD");         // has a dark border, DarkMode_Explorer has a white one
            for (HWND child = GetWindow(window, GW_CHILD); child != NULL; child = GetWindow(child, GW_HWNDNEXT))
                ApplyToControl(child);              // CSpinEdit has its arrows inside
        }
        else if (name.CompareNoCase(_T("Static")) == 0)
        {
            const LONG type = GetWindowLong(window, GWL_STYLE) & SS_TYPEMASK;
            if (type == SS_LEFT || type == SS_CENTER || type == SS_RIGHT)
                subclass(KIND_LABEL);
        }
        else if (name.CompareNoCase(WC_HEADER) != 0)
        {
            theme(window, L"DarkMode_Explorer");
        }
        SendMessage(window, WM_THEMECHANGED, 0, 0);
    }
}

void CDarkListBox::DrawItem(LPDRAWITEMSTRUCT item)
{
    CRect rect(item->rcItem);
    const bool selected = (item->itemState & ODS_SELECTED) != 0;
    const bool dark = DarkMode::IsDark();
    Fill(item->hDC, rect, selected ? (dark ? RGB(0, 84, 153) : ::GetSysColor(COLOR_HIGHLIGHT)) : DarkMode::SysColor(COLOR_WINDOW));
    if (item->itemID != static_cast<UINT>(-1))
    {
        CString text;
        GetText(item->itemID, text);
        rect.left += 3;
        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, selected ? (dark ? TEXT : ::GetSysColor(COLOR_HIGHLIGHTTEXT)) : DarkMode::SysColor(COLOR_WINDOWTEXT));
        DrawText(item->hDC, text, -1, rect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    if (item->itemState & ODS_FOCUS && !(item->itemState & ODS_NOFOCUSRECT))
        DrawFocusRect(item->hDC, &item->rcItem);
}

void CDarkCheckListBox::DrawItem(LPDRAWITEMSTRUCT item)
{
    if (!DarkMode::IsDark())
    {
        CCheckListBox::DrawItem(item);
        return;
    }
    // Only the text: the base class has drawn the check box and left it out of the rectangle
    CRect rect(item->rcItem);
    const bool selected = (item->itemState & ODS_SELECTED) != 0;
    Fill(item->hDC, rect, selected ? RGB(0, 84, 153) : FIELD_BACK);
    if (item->itemID != static_cast<UINT>(-1))
    {
        CString text;
        GetText(item->itemID, text);
        rect.left += 2;
        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, (item->itemState & ODS_DISABLED) ? TEXT_DISABLED : TEXT);
        DrawText(item->hDC, text, -1, rect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
}

void DarkMode::Init(int window_theme)
{
    g_window_theme = window_theme;
    HMODULE uxtheme = GetModuleHandleW(L"uxtheme.dll");
    if (uxtheme == NULL || theApp.m_win_version.IsWine() || theApp.m_win_version.GetMajorVersion() < 10 || theApp.m_win_version.GetBuildNumber() < 18362)
        return;
    auto set_mode = reinterpret_cast<SetPreferredAppModeFunc>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(135)));
    g_allow_dark = reinterpret_cast<AllowDarkModeForWindowFunc>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(133)));
    g_refresh_policy = reinterpret_cast<VoidFunc>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(104)));
    g_flush_menu_themes = reinterpret_cast<VoidFunc>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(136)));
    g_supported = (set_mode != nullptr && g_allow_dark != nullptr);
    if (!g_supported)
        return;
    // Also makes the menus follow
    set_mode(window_theme == 2 ? PreferredAppMode::ForceDark : window_theme == 1 ? PreferredAppMode::ForceLight : PreferredAppMode::AllowDark);
    if (g_refresh_policy != nullptr)
        g_refresh_policy();
    if (g_flush_menu_themes != nullptr)
        g_flush_menu_themes();
    g_dark = ReadDark();
}

bool DarkMode::IsDark()
{
    return g_dark;
}

bool DarkMode::Refresh()
{
    const bool dark = ReadDark();
    if (dark == g_dark)
        return false;
    g_dark = dark;
    if (g_refresh_policy != nullptr)
        g_refresh_policy();
    if (g_flush_menu_themes != nullptr)
        g_flush_menu_themes();
    return true;
}

void DarkMode::ApplyToWindow(HWND window)
{
    if (!g_dark || window == NULL)
        return;
    g_allow_dark(window, true);
    BOOL dark = TRUE;
    // 20 is DWMWA_USE_IMMERSIVE_DARK_MODE, 19 the same before Windows 10 2004
    if (FAILED(DwmSetWindowAttribute(window, 20, &dark, sizeof(dark))))
        DwmSetWindowAttribute(window, 19, &dark, sizeof(dark));
    SetWindowTheme(window, L"DarkMode_Explorer", nullptr);      // scroll bars of the window itself
    // Only the direct children: dialogs inside this one (tab pages) do this for their own controls
    for (HWND child = GetWindow(window, GW_CHILD); child != NULL; child = GetWindow(child, GW_HWNDNEXT))
        ApplyToControl(child);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

COLORREF DarkMode::SysColor(int index)
{
    if (g_dark)
    {
        switch (index)
        {
        case COLOR_WINDOW: return FIELD_BACK;
        case COLOR_BTNFACE: return DIALOG_BACK;
        case COLOR_WINDOWTEXT: case COLOR_BTNTEXT: return TEXT;
        case COLOR_GRAYTEXT: return TEXT_DISABLED;
        case COLOR_HOTLIGHT: return LINK;
        }
    }
    return ::GetSysColor(index);
}

COLORREF DarkMode::DialogColor(COLORREF light)
{
    return g_dark ? DIALOG_BACK : light;
}

HBRUSH DarkMode::DialogBrush()
{
    static HBRUSH brush = CreateSolidBrush(DIALOG_BACK);
    return brush;
}

HBRUSH DarkMode::OnCtlColor(HDC dc, HWND control, UINT ctl_color)
{
    if (!g_dark)
        return NULL;
    SetTextColor(dc, TEXT);
    if (ctl_color == CTLCOLOR_EDIT || ctl_color == CTLCOLOR_LISTBOX)
    {
        SetBkColor(dc, FIELD_BACK);
        return FieldBrush();
    }
    if (control != NULL && !IsWindowEnabled(control))
        SetTextColor(dc, TEXT_DISABLED);
    SetBkColor(dc, DIALOG_BACK);
    return DialogBrush();
}
