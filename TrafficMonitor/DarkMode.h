#pragma once

// Dark colors for the program's own windows and menus. Follows the Windows setting "Choose your default app mode"
// (or [config] window_theme in config.ini: 0 follow Windows, 1 light, 2 dark).
//
// Windows has no documented way to draw the classic controls dark. This uses what Explorer and other programs use: the
// "DarkMode_*" themes and a few uxtheme functions without a name. Where they are missing (before Windows 10 1903) the
// windows simply stay light. Check boxes, group boxes and tabs have no dark theme and are drawn here.
namespace DarkMode
{
    // Before the first window is created
    void Init(int window_theme);
    bool IsDark();
    // The Windows setting may have changed. Returns true when IsDark did
    bool Refresh();

    // Title bar and controls of a dialog, at the end of its initialization. Does nothing in light mode
    void ApplyToWindow(HWND window);

    // Like GetSysColor, with the dark counterpart in dark mode
    COLORREF SysColor(int index);
    // The background of dialogs; light: the given color
    COLORREF DialogColor(COLORREF light);
    HBRUSH DialogBrush();
    // For WM_CTLCOLOR*. Returns NULL in light mode
    HBRUSH OnCtlColor(HDC dc, HWND control, UINT ctl_color);
}

// A list box that can be dark. Needs the styles LBS_OWNERDRAWFIXED and LBS_HASSTRINGS: the dark theme of Windows makes
// the selected item white with white text
class CDarkListBox : public CListBox
{
public:
    virtual void DrawItem(LPDRAWITEMSTRUCT item);
};

// A check list box that can be dark (MFC draws the items in the light system colors)
class CDarkCheckListBox : public CCheckListBox
{
public:
    virtual void DrawItem(LPDRAWITEMSTRUCT item);
};
