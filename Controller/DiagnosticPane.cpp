#include "ControllerInternal.h"
#include "ControllerView.h"
#include "DiagnosticPane.h"
#include "../Common/FgInputStatusPresentation.h"
#include "../Common/ControlDescriptions.h"
#include <commctrl.h>
#include <string>
#include <vector>

namespace ReflexProbeController {
namespace {
namespace Presentation = ReflexProbeFgInputPresentation;
Presentation::View view;
using NativeRow = std::array<std::wstring, Presentation::kColumnCount>;
std::vector<NativeRow> nativeRows;
int tableWidth = 0;
std::wstring lastSummary;
HFONT sectionFont = nullptr; // Owned by the diagnostic pane.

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
    ShowWindow(g_app.fgInputsDetails, inputs ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app.fgInputsList, inputs ? SW_SHOW : SW_HIDE);
}

// Change the actual list-view column count, not zero-width hidden columns.
// The first three columns stay allocated; only the extra detail columns
// are inserted/deleted when the local preference changes.
bool ConfigureFgInputColumns()
{
    const HWND list = g_app.fgInputsList;
    const int wanted = static_cast<int>(view.ColumnCount());
    const HWND header = ListView_GetHeader(list);
    int count = header ? Header_GetItemCount(header) : 0;
    if (count < 0) return false;
    while (count > wanted) {
        if (!ListView_DeleteColumn(list, count - 1)) return false;
        --count;
    }
    for (int i = 0; i < wanted; ++i) {
        auto label = Wide(view.ColumnName(static_cast<size_t>(i)));
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_FMT;
        column.pszText = label.data();
        column.fmt = LVCFMT_LEFT;
        if (i < count) {
            if (!ListView_SetColumn(list, i, &column)) return false;
        } else {
            column.mask |= LVCF_WIDTH;
            column.cx = 100;
            if (ListView_InsertColumn(list, i, &column) < 0) return false;
        }
    }
    return true;
}

void UpdateNativeRows()
{
    auto summary = Wide(view.Summary());
    if (summary != lastSummary) {
        SetWindowTextW(g_app.fgInputsSummary, summary.c_str());
        lastSummary.swap(summary);
    }
    const auto oldCount = nativeRows.size();
    nativeRows.resize(view.Rows().size());
    for (size_t i = 0; i < nativeRows.size(); ++i)
        for (size_t j = 0; j < view.ColumnCount(); ++j)
            nativeRows[i][j] = Wide(view.Rows()[i].cells[j]);
    if (oldCount != nativeRows.size())
        ListView_SetItemCountEx(g_app.fgInputsList, static_cast<int>(nativeRows.size()),
            LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    InvalidateRect(g_app.fgInputsList, nullptr, FALSE);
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
    g_app.fgInputsDetails = child(0, L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_FG_INPUT_DETAILS);
    g_app.fgInputsList = child(WS_EX_CLIENTEDGE, WC_LISTVIEWW,
        WS_TABSTOP | LVS_REPORT | LVS_NOSORTHEADER | LVS_SINGLESEL | LVS_OWNERDATA,
        IDC_FG_INPUT_LIST);
    if (!g_app.diagnosticTabs || !g_app.fgInputsSummary || !g_app.fgInputsDetails || !g_app.fgInputsList)
        return false;
    SetChildFont(g_app.diagnosticTabs, font);
    SetChildFont(g_app.fgInputsSummary, font);
    SetChildFont(g_app.fgInputsDetails, font);
    SetWindowTextW(g_app.fgInputsDetails, ReflexProbeUi::DetailedFgInputs.wide);
    SetChildFont(g_app.fgInputsList, font);
    LOGFONTW sectionLogFont{};
    if (font && GetObjectW(font, static_cast<int>(sizeof(sectionLogFont)), &sectionLogFont)
            == static_cast<int>(sizeof(sectionLogFont))) {
        sectionLogFont.lfWeight = FW_BOLD;
        sectionFont = CreateFontIndirectW(&sectionLogFont);
    }
    // Enable modern list-view font measurement before inserting rows.
    SendMessageW(g_app.fgInputsList, CCM_SETVERSION, 5, 0);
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
    return ConfigureFgInputColumns();
}

void ReleaseDiagnosticPaneFont()
{
    if (sectionFont) {
        DeleteObject(sectionFont);
        sectionFont = nullptr;
    }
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
    UpdateNativeRows();
}

void UpdateFgInputDetails()
{
    if (!g_app.fgInputsDetails || !g_app.fgInputsList) return;
    const bool detailed = SendMessageW(g_app.fgInputsDetails, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (!view.SetDetailed(detailed)) return;
    if (!ConfigureFgInputColumns()) {
        // Retain the previous presentation if the native control could not
        // allocate its additional columns.
        view.SetDetailed(!detailed);
        SendMessageW(g_app.fgInputsDetails, BM_SETCHECK, !detailed ? BST_CHECKED : BST_UNCHECKED, 0);
        ConfigureFgInputColumns();
    }
    ResizeFgInputColumns(tableWidth);
    UpdateNativeRows();
}

void ResizeFgInputColumns(int width)
{
    tableWidth = width;
    if (!g_app.fgInputsList) return;
    const int available = width - GetSystemMetrics(SM_CXVSCROLL) - 4;
    for (size_t i = 0; i < view.ColumnCount(); ++i) {
        const int index = static_cast<int>(i);
        const int desired = view.ColumnWidth(i, available);
        if (ListView_GetColumnWidth(g_app.fgInputsList, index) != desired)
            ListView_SetColumnWidth(g_app.fgInputsList, index, desired);
    }
}

bool HandleDiagnosticNotification(LPARAM notification, LRESULT& result)
{
    result = 0;
    const auto* header = reinterpret_cast<const NMHDR*>(notification);
    if (!header) return false;
    if (header->hwndFrom == g_app.diagnosticTabs && header->code == TCN_SELCHANGE) {
        SelectPage(TabCtrl_GetCurSel(g_app.diagnosticTabs) == 1);
        return true;
    }
    if (header->hwndFrom == g_app.fgInputsList && header->code == NM_CUSTOMDRAW) {
        auto& draw = *reinterpret_cast<NMLVCUSTOMDRAW*>(notification);
        if (draw.nmcd.dwDrawStage == CDDS_PREPAINT)
            result = CDRF_NOTIFYITEMDRAW;
        else if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT &&
            draw.nmcd.dwItemSpec < view.Rows().size() &&
            view.Rows()[static_cast<size_t>(draw.nmcd.dwItemSpec)].section) {
            if (!(draw.nmcd.uItemState & CDIS_SELECTED)) {
                const COLORREF background = GetSysColor(COLOR_BTNFACE);
                const COLORREF foreground = GetSysColor(COLOR_BTNTEXT);
                // Emphasize section rows without hardcoding a light-theme color.
                const auto shade = [](BYTE bg, BYTE fg) {
                    return static_cast<BYTE>((82u * bg + 18u * fg + 50u) / 100u);
                };
                draw.clrTextBk = RGB(shade(GetRValue(background), GetRValue(foreground)),
                    shade(GetGValue(background), GetGValue(foreground)),
                    shade(GetBValue(background), GetBValue(foreground)));
                draw.clrText = foreground;
            }
            if (sectionFont)
                SelectObject(draw.nmcd.hdc, sectionFont);
            result = CDRF_NEWFONT;
        }
        return true;
    }
    if (header->hwndFrom == g_app.fgInputsList && header->code == LVN_GETDISPINFOW) {
        auto& item = reinterpret_cast<NMLVDISPINFOW*>(notification)->item;
        if ((item.mask & LVIF_TEXT) && item.iItem >= 0 && item.iSubItem >= 0 &&
            static_cast<size_t>(item.iItem) < nativeRows.size() &&
            static_cast<size_t>(item.iSubItem) < view.ColumnCount()) {
            item.pszText = nativeRows[static_cast<size_t>(item.iItem)]
                [static_cast<size_t>(item.iSubItem)].data();
        }
        return true;
    }
    return false;
}
} // namespace ReflexProbeController
