#include "ControllerInternal.h"
#include "ControllerView.h"
#include "DiagnosticPane.h"
#include "../Common/FgInputStatusPresentation.h"
#include <commctrl.h>
#include <string>
#include <vector>

namespace ReflexProbeController {
namespace {
namespace Presentation = ReflexProbeFgInputPresentation;
Presentation::View view;
using NativeRow = std::array<std::wstring, Presentation::kColumnCount>;
std::vector<NativeRow> nativeRows;

std::wstring Wide(const std::string& text)
{
    // All shared diagnostic presentation strings are ASCII.
    return std::wstring(text.begin(), text.end());
}

void SelectPage(bool inputs)
{
    if (inputs == g_app.fgInputsVisible) return;
    g_app.fgInputsVisible = inputs;
    // The log remains a live, bounded EDIT with its current scroll and
    // selection state. Inventory is operational and stays on both pages.
    const HWND logControls[] = {g_app.statusZoom, g_app.captureModeLabel,
        g_app.captureModeChoice, g_app.clearHistory, g_app.wordWrap,
        g_app.statusFollow, g_app.status};
    for (HWND child : logControls)
        ShowWindow(child, inputs ? SW_HIDE : SW_SHOW);
    if (inputs) RefreshFgInputPane();
    ShowWindow(g_app.fgInputsSummary, inputs ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app.fgInputsList, inputs ? SW_SHOW : SW_HIDE);
}
} // namespace

bool CreateDiagnosticPane(HWND window)
{
    const HFONT font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    const auto child = [&](DWORD exStyle, const wchar_t* cls, DWORD style, int id) {
        return CreateWindowExW(exStyle, cls, L"", WS_CHILD | style, 0, 0, 0, 0,
            window, id ? reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)) : nullptr,
            g_app.instance, nullptr);
    };
    g_app.diagnosticTabs = child(0, WC_TABCONTROLW, WS_VISIBLE | WS_TABSTOP | TCS_TABS,
        IDC_DIAGNOSTIC_TABS);
    g_app.fgInputsSummary = child(0, L"STATIC", SS_CENTERIMAGE, 0);
    g_app.fgInputsList = child(WS_EX_CLIENTEDGE, WC_LISTVIEWW,
        WS_TABSTOP | LVS_REPORT | LVS_NOSORTHEADER | LVS_SINGLESEL | LVS_OWNERDATA,
        IDC_FG_INPUT_LIST);
    if (!g_app.diagnosticTabs || !g_app.fgInputsSummary || !g_app.fgInputsList)
        return false;
    SetChildFont(g_app.diagnosticTabs, font);
    SetChildFont(g_app.fgInputsSummary, font);
    SetChildFont(g_app.fgInputsList, font);
    wchar_t log[] = L"Status / API Requests";
    wchar_t inputs[] = L"FG Inputs";
    TCITEMW tab{};
    tab.mask = TCIF_TEXT;
    tab.pszText = log;
    if (TabCtrl_InsertItem(g_app.diagnosticTabs, 0, &tab) < 0) return false;
    tab.pszText = inputs;
    if (TabCtrl_InsertItem(g_app.diagnosticTabs, 1, &tab) < 0) return false;
    TabCtrl_SetCurSel(g_app.diagnosticTabs, 0);
    ListView_SetExtendedListViewStyle(g_app.fgInputsList, LVS_EX_FULLROWSELECT);
    for (size_t i = 0; i < Presentation::kColumnCount; ++i) {
        auto label = Wide(Presentation::kColumnNames[i]);
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        column.pszText = label.data();
        column.cx = 100;
        column.fmt = LVCFMT_LEFT;
        if (ListView_InsertColumn(g_app.fgInputsList, static_cast<int>(i), &column) < 0)
            return false;
    }
    return true;
}

// Only called when the log limit is reached or Clear resets the warning.
void UpdateDiagnosticLogCaption()
{
    if (!g_app.diagnosticTabs) return;
    wchar_t normal[] = L"Status / API Requests";
    wchar_t warning[] = L"Status / API Requests [Limit!]";
    TCITEMW tab{};
    tab.mask = TCIF_TEXT;
    tab.pszText = g_app.statusLimitWarningShown ? warning : normal;
    TabCtrl_SetItem(g_app.diagnosticTabs, 0, &tab);
}

void RefreshFgInputPane()
{
    if (!g_app.fgInputsVisible || !g_app.fgInputsList || IsIconic(g_app.window)) return;
    Presentation::Model::Report report{};
    if (!TryReadFgInputStatus(report) || !view.SetReport(report)) return;
    const auto summary = Wide(view.Summary());
    SetWindowTextW(g_app.fgInputsSummary, summary.c_str());
    const auto oldCount = nativeRows.size();
    nativeRows.resize(view.Rows().size());
    for (size_t i = 0; i < nativeRows.size(); ++i)
        for (size_t j = 0; j < Presentation::kColumnCount; ++j)
            nativeRows[i][j] = Wide(view.Rows()[i].cells[j]);
    if (oldCount != nativeRows.size())
        ListView_SetItemCountEx(g_app.fgInputsList, static_cast<int>(nativeRows.size()),
            LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    InvalidateRect(g_app.fgInputsList, nullptr, FALSE);
}

void ResizeFgInputColumns(int width)
{
    if (!g_app.fgInputsList) return;
    constexpr int minimums[] = {190, 150, 100, 150, 110};
    const int extra = (width > 700 + GetSystemMetrics(SM_CXVSCROLL) + 4)
        ? width - 700 - GetSystemMetrics(SM_CXVSCROLL) - 4 : 0;
    for (size_t i = 0; i < Presentation::kColumnCount; ++i) {
        const int index = static_cast<int>(i);
        const int desired = minimums[i] + (i == 0 ? extra : 0);
        if (ListView_GetColumnWidth(g_app.fgInputsList, index) != desired)
            ListView_SetColumnWidth(g_app.fgInputsList, index, desired);
    }
}

bool HandleDiagnosticNotification(LPARAM notification)
{
    const auto* header = reinterpret_cast<const NMHDR*>(notification);
    if (!header) return false;
    if (header->hwndFrom == g_app.diagnosticTabs && header->code == TCN_SELCHANGE) {
        SelectPage(TabCtrl_GetCurSel(g_app.diagnosticTabs) == 1);
        return true;
    }
    if (header->hwndFrom == g_app.fgInputsList && header->code == LVN_GETDISPINFOW) {
        auto& item = reinterpret_cast<NMLVDISPINFOW*>(notification)->item;
        if ((item.mask & LVIF_TEXT) && item.iItem >= 0 && item.iSubItem >= 0 &&
            static_cast<size_t>(item.iItem) < nativeRows.size() &&
            static_cast<size_t>(item.iSubItem) < Presentation::kColumnCount) {
            item.pszText = nativeRows[static_cast<size_t>(item.iItem)]
                [static_cast<size_t>(item.iSubItem)].data();
        }
        return true;
    }
    return false;
}
} // namespace ReflexProbeController
