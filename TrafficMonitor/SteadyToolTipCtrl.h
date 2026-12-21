#pragma once
#include <vector>

// A tooltip that keeps its size while it is shown.
// The mouse tooltips are updated every second; a standard tooltip then resizes to its new text, and because it is
// placed against the cursor or the edge of the screen, every change of size also moves it. This one only grows
// while it is shown (keeping the edge it is placed against), and starts again from the size of its text the next
// time it appears.
class CSteadyToolTipCtrl : public CToolTipCtrl
{
public:
    CSteadyToolTipCtrl() = default;

protected:
    CSize m_min_size;       // the largest size since the tooltip appeared (empty while it is hidden)

    afx_msg void OnWindowPosChanging(WINDOWPOS* lpwndpos);
    DECLARE_MESSAGE_MAP()
};

// Lines of a mouse tooltip whose value can be missing for a moment (a sensor not read yet, a counter not ready).
// Once such a line has been shown it stays, with a dash while there is no value, so the tooltip keeps its lines.
class CTooltipLines
{
public:
    enum Line : unsigned
    {
        CPU_FREQ = 1u << 0,
        GPU_USAGE = 1u << 1,
        CPU_TEMP = 1u << 2,
        GPU_TEMP = 1u << 3,
        HDD_TEMP = 1u << 4,
        MAINBOARD_TEMP = 1u << 5,
        HDD_USAGE = 1u << 6,
        CPU_USAGE = 1u << 7,
    };

    struct Part
    {
        Line line;
        bool show;          // false: leave this value out
        bool has_value;
        CString value;
    };
    // Adds "<label>: <value>  <value>..." on a new line. A value that is missing is shown as a dash if it was there
    // before. The line is left out when it has no values.
    void AddLine(CString& text, const CString& label, const std::vector<Part>& parts);

    static CString Percent(int value);

private:
    unsigned m_shown{};     // the lines shown before (Line flags)
};
