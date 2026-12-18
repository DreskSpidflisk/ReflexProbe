#include "ControllerInternal.h"
#include "ControllerLayout.h"

#include <wchar.h>

namespace ReflexProbeController {
namespace {

constexpr int kBrowseWidth = 96;
constexpr int kAcquisitionButtonWidth = 116;
constexpr int kAcquisitionButtonHeight = 28;
constexpr int kAcquisitionGap = 8;
constexpr int kPolicyGap = 8;
constexpr int kInlineGap = 5;
constexpr int kOverrideRefreshWidth = 80;
constexpr int kOverrideFpsWidth = 68;
constexpr int kClearWidth = 58;
constexpr int kCaptureGap = 7;
constexpr int kInventoryWidth = 152;
constexpr int kMinStatusZoomWidth = 46;
// Preserve the established minimum window width; control spacing is tightened
// independently rather than letting the narrower Reflex row shrink the window.
constexpr int kMinimumClientWidth = 743;

constexpr int kReflexGroupTop = 71;
constexpr int kReflexGroupHeight = 56;
constexpr int kReflexToFgGap = 15;
constexpr int kFgGroupHeight = 122;
constexpr int kFgToPresentationGap = 13;
constexpr int kPresentationGroupHeight = 56;
constexpr int kPresentationToRuntimeGap = 4;
constexpr int kRuntimeToStatusHeading = 71;
constexpr int kStatusHeadingToLog = 30;
constexpr int kGroupContentInset = 18;
constexpr int kGroupHeadingInset = 14;
constexpr int kGroupHeadingOffset = -9;
constexpr int kCheckboxHeight = 22;
constexpr int kComboOffset = -2;
constexpr int kFgGroupGap = 5;
constexpr int kFgRadioGap = 1;
constexpr int kFgComboGap = 3;
constexpr int kAcquisitionStatusGap = 8;
#ifdef REFLEXPROBE_REMOTE
constexpr int kRemoteActionWidth = 130;
#endif

// A checkbox painted over a group-box caption interrupts its border for the entire
// checkbox rectangle. Size the caption to its actual font/text instead of leaving
// a long blank section of border hidden by a fixed-width checkbox.
int MeasureGroupHeadingWidth(HWND checkbox)
{
    if (!checkbox)
        return 0;

    wchar_t label[128]{};
    GetWindowTextW(checkbox, label, static_cast<int>(_countof(label)));

    HDC dc = GetDC(checkbox);
    if (!dc)
        return 0;

    HFONT font = reinterpret_cast<HFONT>(SendMessageW(checkbox, WM_GETFONT, 0, 0));
    HGDIOBJ previous = nullptr;
    if (font)
        previous = SelectObject(dc, font);

    SIZE extent{};
    const BOOL measured = GetTextExtentPoint32W(
        dc, label, static_cast<int>(wcslen(label)), &extent);

    if (previous)
        SelectObject(dc, previous);
    ReleaseDC(checkbox, dc);

    if (!measured)
        return 0;

    // Checkbox glyph + text gap + a little trailing breathing room.
    return GetSystemMetrics(SM_CXMENUCHECK) + extent.cx + 12;
}

// The radio glyph is already accounted for by MeasureGroupHeadingWidth.
// Its heading-specific extra trailing gap is unnecessary in a packed row.
int MeasureCompactRadioWidth(HWND radio)
{
    const int width = MeasureGroupHeadingWidth(radio);
    return width > 8 ? width - 6 : 40;
}

// All positions are in the main window's client coordinates. These are
// existing sibling HWNDs; layout never creates or reparents a control.
void Place(HWND control, int x, int y, int width, int height)
{
    if (control)
        MoveWindow(control, x, y, width, height, TRUE);
}

// Decorative frames are siblings, not radio-button parents. Keep the existing
// WS_GROUP boundaries and native radio behavior unchanged.
int LayoutFramedRadioPair(HWND frame, HWND off, HWND on, int x, int y, int height)
{
    const int horizontalPadding = frame ? 4 : 0;
    const int verticalPadding = 2;
    const int offWidth = off ? MeasureCompactRadioWidth(off) : 0;
    const int onWidth = on ? MeasureCompactRadioWidth(on) : 0;
    const int width = offWidth + onWidth + 2 * horizontalPadding;

    Place(frame, x, y - verticalPadding, width, height + 2 * verticalPadding);
    Place(off, x + horizontalPadding, y, offWidth, height);
    Place(on, x + horizontalPadding + offWidth, y, onWidth, height);

    return width;
}

int MeasureInlineCheckboxWidth(HWND checkbox)
{
    const int width = MeasureGroupHeadingWidth(checkbox);
    return width > 10 ? width - 8 : 40;
}

int MeasurePlainLabelWidth(HWND label, const wchar_t* sample = nullptr)
{
    if (!label)
        return 0;

    wchar_t caption[128]{};
    if (!sample) {
        GetWindowTextW(label, caption, static_cast<int>(_countof(caption)));
        sample = caption;
    }
    HDC dc = GetDC(label);
    if (!dc)
        return 0;
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(label, WM_GETFONT, 0, 0));
    HGDIOBJ previous = font ? SelectObject(dc, font) : nullptr;
    SIZE extent{};
    const BOOL measured = GetTextExtentPoint32W(
        dc, sample, static_cast<int>(wcslen(sample)), &extent);
    if (previous)
        SelectObject(dc, previous);
    ReleaseDC(label, dc);
    return measured ? extent.cx + 2 : 80;
}

// A packed row advances only for controls that exist. Spacing is explicit
// at each call site because the native UI uses tighter gaps inside a setting
// (checkbox + dropdown/radios) than between independent settings.
class ControlRow {
public:
    ControlRow(int x, int y) : x_(x), y_(y) {}

    void Add(HWND control, int width, int height, int gapAfter = 0, int yOffset = 0)
    {
        if (!control)
            return;
        Place(control, x_, y_ + yOffset, width, height);
        x_ += width + gapAfter;
    }

    void Checkbox(HWND control, int gapAfter = 0)
    {
        if (control)
            Add(control, MeasureInlineCheckboxWidth(control), kCheckboxHeight, gapAfter);
    }

    // The upper FG row retains the full glyph/text padding.
    void FullCheckbox(HWND control, int gapAfter = 0)
    {
        if (control)
            Add(control, MeasureGroupHeadingWidth(control), kCheckboxHeight, gapAfter);
    }

    // A native combo box's requested height includes its dropdown list.
    void Combo(HWND control, int width, int dropdownHeight, int gapAfter = 0)
    {
        Add(control, width, dropdownHeight, gapAfter, kComboOffset);
    }

    void RadioPair(HWND frame, HWND off, HWND on, int gapAfter = 0)
    {
        x_ += LayoutFramedRadioPair(frame, off, on, x_, y_, kCheckboxHeight) + gapAfter;
    }

private:
    int x_;
    int y_;
};

void PlaceGroup(HWND frame, HWND heading, int top, int width, int height)
{
    Place(frame, kMargin, top, width, height);
    Place(heading, kMargin + kGroupHeadingInset, top + kGroupHeadingOffset,
        MeasureGroupHeadingWidth(heading), kCheckboxHeight);
}

int StatusZoomWidth()
{
    const int measured = MeasurePlainLabelWidth(g_app.statusZoom, L"200%") +
        GetSystemMetrics(SM_CXVSCROLL) + 12;
    return measured > kMinStatusZoomWidth ? measured : kMinStatusZoomWidth;
}

int CaptureModeChoiceWidth()
{
    const int state = MeasurePlainLabelWidth(g_app.captureModeChoice, L"State Changes");
    const int bootstrap = MeasurePlainLabelWidth(g_app.captureModeChoice, L"Bootstrap Only");
    return (state > bootstrap ? state : bootstrap) + GetSystemMetrics(SM_CXVSCROLL) + 12;
}

int MinimumStatusHeaderWidth()
{
    if (!g_app.statusZoom || !g_app.wordWrap)
        return 0;
    return 2 * kMargin + MeasurePlainLabelWidth(g_app.statusLabel) +
        kPolicyGap + kInventoryWidth + kCaptureGap + StatusZoomWidth() +
        kCaptureGap + MeasurePlainLabelWidth(g_app.captureModeLabel) + 2 +
        CaptureModeChoiceWidth() + kCaptureGap +
        kClearWidth + kCaptureGap + MeasureInlineCheckboxWidth(g_app.wordWrap);
}

constexpr int kTopInputGap = 10;
#ifdef REFLEXPROBE_REMOTE
int RemoteStatusWidth(const AppState& ui)
{
    const int stopped = MeasurePlainLabelWidth(ui.remoteStatus, L"Not listening");
    const int active = MeasurePlainLabelWidth(ui.remoteStatus, L"Listening (8+4)");
    return stopped > active ? stopped : active;
}
int RemoteActionWidth(const AppState& ui)
{
    const int measured = MeasurePlainLabelWidth(ui.remoteAction) + 18;
    return measured > kRemoteActionWidth ? measured : kRemoteActionWidth;
}
#endif
int TopArgumentsMinimumWidth(const AppState& ui)
{
    int width = MeasurePlainLabelWidth(ui.argumentsLabel);
#ifdef REFLEXPROBE_REMOTE
    if (ui.remoteAction) width += 3 * kTopInputGap + 2 + RemoteStatusWidth(ui) + RemoteActionWidth(ui);
#endif
    return width;
}
int MinimumTopHeaderWidth(const AppState& ui)
{
    return 2 * kMargin + kBrowseWidth + 2 * kTopInputGap +
        MeasurePlainLabelWidth(ui.gameLabel) + TopArgumentsMinimumWidth(ui);
}

void LayoutGameHeader(const AppState& ui, int usableWidth)
{
    // Arguments receive 85% of the original 35% allocation (~30% of the
    // edit area). At narrow widths reserve both captions first.
    constexpr int inputGap = kTopInputGap;
    const int availableEditWidth = usableWidth - kBrowseWidth - 2 * inputGap;
    const int editWidth = availableEditWidth > 100 ? availableEditWidth : 100;
    const int argumentsLabelWidth = MeasurePlainLabelWidth(ui.argumentsLabel);
    const int minimumArgumentsWidth = TopArgumentsMinimumWidth(ui);
    int argumentsWidth = editWidth * 35 / 100;
    argumentsWidth = argumentsWidth * 85 / 100;
    if (argumentsWidth < minimumArgumentsWidth)
        argumentsWidth = minimumArgumentsWidth;
    const int gameCaptionWidth = MeasurePlainLabelWidth(ui.gameLabel);
    const int minimumGameWidth = gameCaptionWidth > 50 ? gameCaptionWidth : 50;
    if (argumentsWidth > editWidth - minimumGameWidth)
        argumentsWidth = editWidth - minimumGameWidth;
    const int gameWidth = editWidth - argumentsWidth;
    const int browseX = kMargin + gameWidth + inputGap;
    const int argumentsX = browseX + kBrowseWidth + inputGap;
    Place(ui.gameLabel, kMargin, 12, gameCaptionWidth, 20);
    Place(ui.gamePath, kMargin, 34, gameWidth, 24);
    Place(ui.browse, browseX, 33, kBrowseWidth, 26);
    Place(ui.argumentsLabel, argumentsX, 12, argumentsLabelWidth, 20);
#ifdef REFLEXPROBE_REMOTE
    if (ui.remoteAction) {
        const int actionWidth = RemoteActionWidth(ui);
        const int statusWidth = RemoteStatusWidth(ui);
        const int statusX = kMargin + usableWidth - statusWidth;
        const int actionX = statusX - inputGap - actionWidth;
        // Native pushbutton text sits three pixels below the adjacent
        // static captions at the original top-row position.
        Place(ui.remoteAction, actionX, 7, actionWidth, 24);
        Place(ui.remoteStatus, statusX, 12, statusWidth, 20);
        Place(ui.remoteDivider, actionX - inputGap - 2, 12, 2, 18);
    }
#endif
    Place(ui.arguments, argumentsX, 34, argumentsWidth, 24);
}

// Each probe section returns its bottom edge, so the sections below it move
// together when a row wraps. Group heights and relative offsets retain the
// established native layout.
int LayoutReflexGroup(const AppState& ui, int top, int width)
{
    const int startX = kMargin + kGroupContentInset;
    const int overrideWidth = MeasureInlineCheckboxWidth(ui.overrideEnable);
    const int fpsLabelWidth = MeasurePlainLabelWidth(ui.fpsLabel);
    const int boostWidth = MeasureInlineCheckboxWidth(ui.forceBoost);
    const int sleepWidth = MeasureInlineCheckboxWidth(ui.countReflexSleep);
    const int rowWidth = overrideWidth + kOverrideRefreshWidth +
        kOverrideFpsWidth + fpsLabelWidth + boostWidth + sleepWidth +
        3 * kInlineGap + 2 * kPolicyGap;

    // Wrap the two policy checkboxes if the whole row would not fit.
    const bool wrapPolicies = startX + rowWidth > kMargin + width - 10;
    const int extraHeight = wrapPolicies ? 28 : 0;
    const int height = kReflexGroupHeight + extraHeight;
    PlaceGroup(ui.reflexGroup, ui.reflexProbing, top, width, height);

    ControlRow row(startX, top + 22);
    row.Add(ui.overrideEnable, overrideWidth, kCheckboxHeight, kInlineGap);
    row.Combo(ui.overrideRefreshChoice, kOverrideRefreshWidth, 220, kInlineGap);
    row.Add(ui.overrideFps, kOverrideFpsWidth, 24, kInlineGap, -1);
    row.Add(ui.fpsLabel, fpsLabelWidth, 20, kPolicyGap, 2);

    // Continue on the same row or restart immediately below it.
    if (wrapPolicies)
        row = ControlRow(startX, top + 22 + extraHeight);
    row.Add(ui.forceBoost, boostWidth, kCheckboxHeight, kPolicyGap);
    row.Add(ui.countReflexSleep, sleepWidth, kCheckboxHeight);
    return top + height;
}

int LayoutFgGroup(const AppState& ui, int top, int width)
{
    PlaceGroup(ui.fgGroup, ui.fgProbing, top, width, kFgGroupHeight);
    const int startX = kMargin + kGroupContentInset;

    // Row 1: Auto, menu detection and resource retention.
    ControlRow overrides(startX, top + 22);
    overrides.FullCheckbox(ui.fgForceAutoOn, kFgGroupGap);
    overrides.FullCheckbox(ui.fgMenuOverride, kFgRadioGap);
    overrides.RadioPair(ui.fgMenuFrame, ui.fgMenuOff, ui.fgMenuOn, kFgGroupGap);
    overrides.FullCheckbox(ui.fgRetentionOverride, kFgRadioGap);
    overrides.RadioPair(ui.fgRetentionFrame, ui.fgRetentionOff, ui.fgRetentionOn);

    // Row 2: multiplier, Off policy and synthetic inputs.
    ControlRow policies(startX, top + 52);
    policies.Checkbox(ui.fgMultiplierOverride, kFgGroupGap);
    policies.Combo(ui.fgMultiplierChoice, 56, 112, kFgComboGap);
    policies.Checkbox(ui.fgOverrideOffAfterOn, kFgGroupGap);
    policies.Combo(ui.fgOffModeChoice, 112, 90, kFgComboGap);
    policies.Checkbox(ui.fgSyntheticInputs);

    // Row 3: observation and diagnostics.
    ControlRow diagnostics(startX, top + 82);
    diagnostics.Checkbox(ui.fgGetState, kPolicyGap);
    diagnostics.Checkbox(ui.fgInputTrace, kPolicyGap);
    diagnostics.Checkbox(ui.fgDetailedDiagnosticsControl);
    return top + kFgGroupHeight;
}

int LayoutPresentationGroup(const AppState& ui, int top, int width)
{
    PlaceGroup(ui.presentationGroup, ui.presentationProbing, top, width,
        kPresentationGroupHeight);

    ControlRow row(kMargin + kGroupContentInset, top + 20);
    row.Checkbox(ui.presentationSyncOverride, kFgGroupGap);
    row.Combo(ui.presentationSyncChoice, 56, 124, kFgComboGap);
    row.Checkbox(ui.presentationTearingOverride, kFgRadioGap);
    row.RadioPair(ui.presentationTearingFrame, ui.presentationTearingOff,
        ui.presentationTearingOn);
    return top + kPresentationGroupHeight;
}

} // namespace

int MinimumWindowTrackWidth(HWND window)
{
    const int statusWidth = MinimumStatusHeaderWidth();
    int clientWidth = statusWidth > kMinimumClientWidth ? statusWidth : kMinimumClientWidth;
    const int topWidth = MinimumTopHeaderWidth(g_app);
    if (topWidth > clientWidth) clientWidth = topWidth;
    RECT frame{ 0, 0, clientWidth, 1 };
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
    if (AdjustWindowRectEx(&frame, style, FALSE, exStyle))
        return frame.right - frame.left;
    return clientWidth;
}

void LayoutControls(int clientWidth, int clientHeight)
{
    if (clientWidth <= 0 || clientHeight <= 0)
        return;

    const int usableWidth = clientWidth - (kMargin * 2);

    LayoutGameHeader(g_app, usableWidth);
    const int reflexBottom = LayoutReflexGroup(g_app, kReflexGroupTop, usableWidth);
    const int fgBottom = LayoutFgGroup(g_app, reflexBottom + kReflexToFgGap, usableWidth);
    const int presentationBottom = LayoutPresentationGroup(g_app,
        fgBottom + kFgToPresentationGap, usableWidth);
    const int runtimeY = presentationBottom + kPresentationToRuntimeGap;
    const int headingY = runtimeY + kRuntimeToStatusHeading;
    const int logY = headingY + kStatusHeadingToLog;

    // Keep the acquisition area aligned with the capture controls below.
    const int wrapWidth = MeasureInlineCheckboxWidth(g_app.wordWrap);
    const int wrapX = clientWidth - kMargin - wrapWidth;
    const int clearX = wrapX - kCaptureGap - kClearWidth;
    const int captureWidth = CaptureModeChoiceWidth();
    const int labelWidth = MeasurePlainLabelWidth(g_app.captureModeLabel);
    const int captureX = clearX - kCaptureGap - captureWidth;
    const int captureLabelX = captureX - 2 - labelWidth;
    const int minAcquisitionWidth = 2 * kAcquisitionButtonWidth + kAcquisitionGap;
    const int rightColumnWidth = clientWidth - kMargin - captureLabelX;
    const int acquisitionWidth = rightColumnWidth >= minAcquisitionWidth
        ? rightColumnWidth : minAcquisitionWidth;
    const int leftButtonWidth = (acquisitionWidth - kAcquisitionGap) / 2;
    const int launchX = clientWidth - kMargin - acquisitionWidth + leftButtonWidth + kAcquisitionGap;
    const int buttonWidth = clientWidth - kMargin - launchX;
    const int secondButtonY = runtimeY + kAcquisitionButtonHeight + kAcquisitionGap;
    if (g_app.launch)
        MoveWindow(g_app.launch, launchX, runtimeY, buttonWidth, kAcquisitionButtonHeight, TRUE);
    if (g_app.watch)
        MoveWindow(g_app.watch, launchX, secondButtonY, buttonWidth, kAcquisitionButtonHeight, TRUE);

    // Measure representative active captions; narrow windows use four rows.
    const int stateWidth = launchX - kMargin - kAcquisitionStatusGap;
    const int reflexWidth = MeasurePlainLabelWidth(g_app.currentState,
        L"Reflex: On + Boost | Limit: 1000000.000 FPS");
    const int fgWidth = MeasurePlainLabelWidth(g_app.fgState,
        L"DLSS FG: Dynamic | 6X | Menu detection: Off");
    const int presentWidth = MeasurePlainLabelWidth(g_app.presentState,
        L"Present: SyncInterval 4 | Allow Tearing: Off");
    const int syntheticWidth = MeasurePlainLabelWidth(g_app.syntheticState,
        L"Synthetic FG Inputs: Incompatible");
    const int leftMin = reflexWidth > fgWidth ? reflexWidth : fgWidth;
    const int rightMin = presentWidth > syntheticWidth ? presentWidth : syntheticWidth;
    constexpr int dividerGap = kPolicyGap;
    constexpr int dividerWidth = 2;
    const bool twoColumns = stateWidth >= leftMin + rightMin + 2 * dividerGap + dividerWidth;
    if (twoColumns) {
        // Keep related status fields together; spare width belongs between
        // the status block and the acquisition controls, not inside the block.
        const int leftWidth = leftMin;
        const int rightX = kMargin + leftWidth + 2 * dividerGap + dividerWidth;
        const int rightWidth = rightMin;
        constexpr int statusRowHeight = 16;
        const int firstY = runtimeY + (kAcquisitionButtonHeight - statusRowHeight) / 2;
        const int secondY = firstY + statusRowHeight;
        MoveWindow(g_app.currentState, kMargin, firstY, leftWidth, 16, TRUE);
        MoveWindow(g_app.fgState, kMargin, secondY, leftWidth, 16, TRUE);
        MoveWindow(g_app.presentState, rightX, firstY, rightWidth, 16, TRUE);
        MoveWindow(g_app.syntheticState, rightX, secondY, rightWidth, 16, TRUE);
        MoveWindow(g_app.stateDivider, kMargin + leftWidth + dividerGap,
            firstY, dividerWidth, 2 * statusRowHeight, TRUE);
        ShowWindow(g_app.stateDivider, SW_SHOWNA);
    } else {
        MoveWindow(g_app.currentState, kMargin, runtimeY, stateWidth, 16, TRUE);
        MoveWindow(g_app.fgState, kMargin, runtimeY + 16, stateWidth, 16, TRUE);
        MoveWindow(g_app.syntheticState, kMargin, runtimeY + 32, stateWidth, 16, TRUE);
        MoveWindow(g_app.presentState, kMargin, runtimeY + 48, stateWidth, 16, TRUE);
        ShowWindow(g_app.stateDivider, SW_HIDE);
    }

    // Reserve room for the longest count caption, independent of resize or
    // count changes. Keep the static heading and button visually separate.
    const int headingWidth = MeasurePlainLabelWidth(g_app.statusLabel);
    const int inventoryX = kMargin + headingWidth + kPolicyGap;
    const int inventoryWidth = kInventoryWidth;
    const int zoomWidth = StatusZoomWidth();
    const int zoomX = inventoryX + inventoryWidth + kCaptureGap;
    if (g_app.statusLabel)
        MoveWindow(g_app.statusLabel, kMargin, headingY - 3, headingWidth, 24, TRUE);
    if (g_app.wrappedInventory)
        MoveWindow(g_app.wrappedInventory, inventoryX, headingY - 3,
            inventoryWidth, 24, TRUE);
    if (g_app.statusZoom) {
        const LRESULT rowHeight = SendMessageW(g_app.statusZoom, CB_GETITEMHEIGHT, 0, 0);
        const LRESULT selectionHeight = SendMessageW(g_app.statusZoom, CB_GETITEMHEIGHT,
            static_cast<WPARAM>(-1), 0);
        // Request all fourteen rows; the native list can scroll if screen
        // space is insufficient.
        const int dropHeight = rowHeight > 0 && selectionHeight > 0
            ? static_cast<int>(rowHeight * kStatusZoomCount + selectionHeight) + 12
            : 320;
        MoveWindow(g_app.statusZoom, zoomX, headingY - 3, zoomWidth, dropHeight, TRUE);
    }
    if (g_app.captureModeLabel)
        MoveWindow(g_app.captureModeLabel, captureLabelX, headingY, labelWidth, 20, TRUE);
    if (g_app.captureModeChoice)
        MoveWindow(g_app.captureModeChoice, captureX, headingY - 3, captureWidth, 120, TRUE);
    if (g_app.clearHistory)
        MoveWindow(g_app.clearHistory, clearX, headingY - 3, kClearWidth, 24, TRUE);
    if (g_app.wordWrap)
        MoveWindow(g_app.wordWrap, wrapX, headingY - 2, wrapWidth, 22, TRUE);

    if (g_app.status) {
        int statusHeight = clientHeight - logY - kMargin;
        if (statusHeight < 80)
            statusHeight = 80;
        MoveWindow(g_app.status, kMargin, logY, usableWidth > 50 ? usableWidth : 50, statusHeight, TRUE);
    }
}

} // namespace ReflexProbeController
