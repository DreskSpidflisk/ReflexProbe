#include "ControllerInternal.h"
#include "ControllerLayout.h"
#include "DiagnosticPane.h"

#include <wchar.h>

namespace ReflexProbeController {
namespace {

constexpr int kMargin = 12;
constexpr int kBrowseWidth = 96;
// Launch, Watch and Functions Wrapped share one minimum column width.
constexpr int kMinAcquisitionButtonWidth = 152;
constexpr int kAcquisitionButtonHeight = 28;
constexpr int kAcquisitionGap = 8;
constexpr int kPolicyGap = 8;
constexpr int kInlineGap = 5;
constexpr int kOverrideRefreshWidth = 80;
constexpr int kOverrideFpsWidth = 68;
constexpr int kClearWidth = 58;
constexpr int kCaptureGap = 7;
constexpr int kMinStatusZoomWidth = 46;
// Preserve the established minimum window width; control spacing is tightened
// independently rather than letting the narrower Reflex row shrink the window.
constexpr int kMinimumClientWidth = 743;
constexpr int kMinimumWindowHeight = 677;

constexpr int kReflexGroupTop = 71;
constexpr int kReflexGroupHeight = 56;
constexpr int kReflexToFgGap = 15;
constexpr int kFgGroupHeight = 122;
constexpr int kFgToPresentationGap = 13;
constexpr int kPresentationGroupHeight = 56;
constexpr int kPresentationToRuntimeGap = 4;
constexpr int kRuntimeToStatusHeading = 71;
constexpr int kStatusHeadingToLog = 30;
constexpr int kDiagnosticTabHeight = 24;
constexpr int kDiagnosticTabGap = 6;
constexpr int kMinimumLogWidth = 50;
constexpr int kMinimumLogHeight = 80;
constexpr int kGroupContentInset = 18;
constexpr int kGroupHeadingInset = 14;
constexpr int kGroupHeadingOffset = -9;
constexpr int kCheckboxHeight = 22;
constexpr int kComboOffset = -2;
constexpr int kCompactSettingGap = 5;
constexpr int kRadioGap = 1;
constexpr int kComboGap = 3;
constexpr int kFgModeChoiceWidth = 140;
constexpr int kAcquisitionStatusGap = 8;
constexpr int kCaptureLabelGap = 2;
constexpr int kRuntimeStatusRowHeight = 16;
constexpr int kTopInputGap = 10;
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
// Do not paint or copy old client pixels while siblings still occupy their
// previous rectangles. LayoutControls invalidates the completed arrangement.
constexpr UINT kLayoutPositionFlags =
    SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOCOPYBITS;

void Place(HWND control, int x, int y, int width, int height, UINT visibility = 0)
{
    if (control)
        SetWindowPos(control, nullptr, x, y, width, height,
            kLayoutPositionFlags | visibility);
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

    // Preserve full glyph/text padding for the upper FG row and framed radio settings.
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

    // Keep the checkbox-to-frame spacing identical for every On/Off setting.
    void FramedRadioSetting(HWND checkbox, HWND frame, HWND off, HWND on, int gapAfter = 0)
    {
        FullCheckbox(checkbox, kRadioGap);
        x_ += LayoutFramedRadioPair(frame, off, on, x_, y_, kCheckboxHeight) + gapAfter;
    }

    void FramedCheckboxPair(HWND frame, HWND first, HWND second, int gapAfter)
    {
        x_ += LayoutFramedRadioPair(frame, first, second, x_, y_, kCheckboxHeight) + gapAfter;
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

void PlaceHeadingAction(HWND heading, HWND action, int top)
{
    // Both probe headings include trailing padding; start the pushbutton
    // exactly where the group border would otherwise resume.
    Place(action, kMargin + kGroupHeadingInset + MeasureGroupHeadingWidth(heading),
        top + kGroupHeadingOffset, MeasurePlainLabelWidth(action) + 18, kCheckboxHeight);
}

int StatusZoomWidth(const AppState& ui)
{
    const int measured = MeasurePlainLabelWidth(ui.statusZoom, L"200%") +
        GetSystemMetrics(SM_CXVSCROLL) + 12;
    return measured > kMinStatusZoomWidth ? measured : kMinStatusZoomWidth;
}

int CaptureModeChoiceWidth(const AppState& ui)
{
    const int state = MeasurePlainLabelWidth(ui.captureModeChoice, L"State Changes");
    const int bootstrap = MeasurePlainLabelWidth(ui.captureModeChoice, L"Bootstrap Only");
    return (state > bootstrap ? state : bootstrap) + GetSystemMetrics(SM_CXVSCROLL) + 12;
}

// Both minimum-window sizing and runtime placement use these same widths.
// The left cluster is anchored to the left margin, the right cluster to the
// right margin. Only the empty space between them expands on resize.
struct CaptureToolbarMetrics {
    int zoomWidth;
    int captureLabelWidth;
    int captureChoiceWidth;
    int wrapWidth;
    int followWidth;

    int LeftWidth() const
    {
        return captureLabelWidth + kCaptureLabelGap + captureChoiceWidth +
            kCaptureGap + zoomWidth;
    }

    // Preserve the existing launch/watch button dimensions even though
    // the log controls are now split into different toolbar clusters.
    int AcquisitionReferenceWidth() const
    {
        return captureLabelWidth + kCaptureLabelGap + captureChoiceWidth +
            kCaptureGap + kClearWidth + kCaptureGap + wrapWidth;
    }

    int RightWidth() const
    {
        return kClearWidth + kCaptureGap + wrapWidth + kCaptureGap + followWidth;
    }
};

CaptureToolbarMetrics MeasureCaptureToolbar(const AppState& ui)
{
    return {
        StatusZoomWidth(ui),
        MeasurePlainLabelWidth(ui.captureModeLabel),
        CaptureModeChoiceWidth(ui),
        MeasureInlineCheckboxWidth(ui.wordWrap),
        MeasureInlineCheckboxWidth(ui.statusFollow)
    };
}

int MinimumStatusHeaderWidth(const AppState& ui)
{
    // WM_GETMINMAXINFO can arrive before WM_CREATE has all its controls.
    if (!ui.statusZoom || !ui.wordWrap || !ui.statusFollow)
        return 0;
    const auto toolbar = MeasureCaptureToolbar(ui);
    return 2 * kMargin + toolbar.LeftWidth() + kCaptureGap + toolbar.RightWidth();
}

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
    const int sleepWidth = MeasureCompactRadioWidth(ui.countReflexSleep) +
        MeasureCompactRadioWidth(ui.suppressReflexSleep) + 8 + kInlineGap +
        MeasurePlainLabelWidth(ui.reflexSleepLabel);
    const int rowWidth = overrideWidth + kOverrideRefreshWidth +
        kOverrideFpsWidth + fpsLabelWidth + boostWidth + sleepWidth +
        3 * kInlineGap + 2 * kPolicyGap;

    // Wrap the Boost and Sleep policy controls if the whole row would not fit.
    const bool wrapPolicies = startX + rowWidth > kMargin + width - 10;
    const int extraHeight = wrapPolicies ? 28 : 0;
    const int height = kReflexGroupHeight + extraHeight;
    PlaceGroup(ui.reflexGroup, ui.reflexProbing, top, width, height);
    PlaceHeadingAction(ui.reflexProbing, ui.forceApplyReflex, top);

    ControlRow row(startX, top + 22);
    row.Add(ui.overrideEnable, overrideWidth, kCheckboxHeight, kInlineGap);
    row.Combo(ui.overrideRefreshChoice, kOverrideRefreshWidth, 220, kInlineGap);
    row.Add(ui.overrideFps, kOverrideFpsWidth, 24, kInlineGap, -1);
    row.Add(ui.fpsLabel, fpsLabelWidth, kCheckboxHeight, kPolicyGap);

    // Continue on the same row or restart immediately below it.
    if (wrapPolicies)
        row = ControlRow(startX, top + 22 + extraHeight);
    row.Add(ui.forceBoost, boostWidth, kCheckboxHeight, kPolicyGap);
    row.FramedCheckboxPair(ui.reflexSleepFrame, ui.countReflexSleep, ui.suppressReflexSleep, kInlineGap);
    row.Add(ui.reflexSleepLabel, MeasurePlainLabelWidth(ui.reflexSleepLabel), kCheckboxHeight);
    return top + height;
}

int LayoutFgGroup(const AppState& ui, int top, int width)
{
    PlaceGroup(ui.fgGroup, ui.fgProbing, top, width, kFgGroupHeight);
    PlaceHeadingAction(ui.fgProbing, ui.forceApplyFg, top);
    const int startX = kMargin + kGroupContentInset;

    // Row 1: Auto, menu detection and resource retention.
    ControlRow overrides(startX, top + 22);
    overrides.FullCheckbox(ui.fgForceAutoOn, kCompactSettingGap);
    overrides.FramedRadioSetting(ui.fgMenuOverride, ui.fgMenuFrame,
        ui.fgMenuOff, ui.fgMenuOn, kCompactSettingGap);
    overrides.FramedRadioSetting(ui.fgRetentionOverride, ui.fgRetentionFrame,
        ui.fgRetentionOff, ui.fgRetentionOn);

    // Row 2: FG mode policy (above Synthetic FG), multiplier and FG API/log observation.
    ControlRow policies(startX, top + 52);
    policies.Checkbox(ui.fgOverrideOffAfterOn, kCompactSettingGap);
    policies.Combo(ui.fgOffModeChoice, kFgModeChoiceWidth, 90, kComboGap);
    policies.Checkbox(ui.fgMultiplierOverride, kCompactSettingGap);
    policies.Combo(ui.fgMultiplierChoice, 56, 112, kPolicyGap);
    policies.Checkbox(ui.fgGetState, kPolicyGap);
    policies.Checkbox(ui.fgDetailedDiagnosticsControl);

    // Row 3: synthetic inputs and independent input observation.
    ControlRow diagnostics(startX, top + 82);
    diagnostics.Checkbox(ui.fgSyntheticInputs, kPolicyGap);
    diagnostics.Checkbox(ui.fgInputTrace, kPolicyGap);
    diagnostics.Checkbox(ui.fgInputStatus);
    return top + kFgGroupHeight;
}

int LayoutPresentationGroup(const AppState& ui, int top, int width)
{
    PlaceGroup(ui.presentationGroup, ui.presentationProbing, top, width,
        kPresentationGroupHeight);

    ControlRow row(kMargin + kGroupContentInset, top + 20);
    row.Checkbox(ui.presentationSyncOverride, kCompactSettingGap);
    row.Combo(ui.presentationSyncChoice, 56, 124, kComboGap);
    row.FramedRadioSetting(ui.presentationTearingOverride, ui.presentationTearingFrame,
        ui.presentationTearingOff, ui.presentationTearingOn);
    return top + kPresentationGroupHeight;
}

// The runtime status uses representative longest captions so changing
// status text does not cause a resize or move adjacent controls.
void LayoutRuntimeState(const AppState& ui, int top, int width)
{
    const int reflexWidth = MeasurePlainLabelWidth(ui.currentState,
        L"Reflex: On + Boost | Limit: 1000000.000 FPS");
    const int fgWidth = MeasurePlainLabelWidth(ui.fgState,
        L"DLSS FG: Dynamic | 6X | Menu Detection: Off");
    const int presentWidth = MeasurePlainLabelWidth(ui.presentState,
        L"Present: SyncInterval 4 | Allow Tearing: Off");
    const int syntheticWidth = MeasurePlainLabelWidth(ui.syntheticState,
        L"Synthetic FG Inputs: Incompatible");
    const int leftWidth = reflexWidth > fgWidth ? reflexWidth : fgWidth;
    const int rightWidth = presentWidth > syntheticWidth ? presentWidth : syntheticWidth;
    constexpr int dividerGap = kPolicyGap;
    constexpr int dividerWidth = 2;
    constexpr int rowHeight = kRuntimeStatusRowHeight;
    const bool twoColumns = width >= leftWidth + rightWidth + 2 * dividerGap + dividerWidth;

    if (twoColumns) {
        // Spare width belongs between the status block and acquisition buttons.
        const int rightX = kMargin + leftWidth + 2 * dividerGap + dividerWidth;
        const int firstY = top + (kAcquisitionButtonHeight - rowHeight) / 2;
        const int secondY = firstY + rowHeight;
        Place(ui.currentState, kMargin, firstY, leftWidth, rowHeight);
        Place(ui.fgState, kMargin, secondY, leftWidth, rowHeight);
        Place(ui.presentState, rightX, firstY, rightWidth, rowHeight);
        Place(ui.syntheticState, rightX, secondY, rightWidth, rowHeight);
        Place(ui.stateDivider, kMargin + leftWidth + dividerGap,
            firstY, dividerWidth, 2 * rowHeight, SWP_SHOWWINDOW);
    } else {
        Place(ui.currentState, kMargin, top, width, rowHeight);
        Place(ui.fgState, kMargin, top + rowHeight, width, rowHeight);
        Place(ui.syntheticState, kMargin, top + 2 * rowHeight, width, rowHeight);
        Place(ui.presentState, kMargin, top + 3 * rowHeight, width, rowHeight);
        if (ui.stateDivider)
            SetWindowPos(ui.stateDivider, nullptr, 0, 0, 0, 0,
                kLayoutPositionFlags | SWP_NOMOVE | SWP_NOSIZE | SWP_HIDEWINDOW);
    }
}

int LayoutRuntime(const AppState& ui, int top, int right, const CaptureToolbarMetrics& toolbar)
{
    // Preserve the established acquisition area: the two stacked buttons
    // occupy the right half of the reserved horizontal space.
    constexpr int minWidth = 2 * kMinAcquisitionButtonWidth + kAcquisitionGap;
    const int rightColumnWidth = toolbar.AcquisitionReferenceWidth();
    const int acquisitionWidth = rightColumnWidth >= minWidth ? rightColumnWidth : minWidth;
    const int leftHalfWidth = (acquisitionWidth - kAcquisitionGap) / 2;
    const int buttonX = right - acquisitionWidth + leftHalfWidth + kAcquisitionGap;
    const int buttonWidth = right - buttonX;

    Place(ui.launch, buttonX, top, buttonWidth, kAcquisitionButtonHeight);
    Place(ui.watch, buttonX, top + kAcquisitionButtonHeight + kAcquisitionGap,
        buttonWidth, kAcquisitionButtonHeight);
    LayoutRuntimeState(ui, top, buttonX - kMargin - kAcquisitionStatusGap);
    return buttonX;
}

int StatusZoomDropdownHeight(HWND zoom)
{
    const LRESULT rowHeight = SendMessageW(zoom, CB_GETITEMHEIGHT, 0, 0);
    const LRESULT selectionHeight = SendMessageW(zoom, CB_GETITEMHEIGHT,
        static_cast<WPARAM>(-1), 0);
    // Request all fourteen rows; the native list can scroll if screen space
    // is insufficient.
    return rowHeight > 0 && selectionHeight > 0
        ? static_cast<int>(rowHeight * kStatusZoomCount + selectionHeight) + 12
        : 320;
}

void LayoutCaptureToolbar(const AppState& ui, int top, int right,
    const CaptureToolbarMetrics& toolbar)
{
    const int captureLabelX = kMargin;
    const int captureX = captureLabelX + toolbar.captureLabelWidth + kCaptureLabelGap;
    const int zoomX = captureX + toolbar.captureChoiceWidth + kCaptureGap;
    if (ui.statusZoom)
        Place(ui.statusZoom, zoomX, top - 3, toolbar.zoomWidth,
            StatusZoomDropdownHeight(ui.statusZoom));

    const int followX = right - toolbar.followWidth;
    const int wrapX = followX - kCaptureGap - toolbar.wrapWidth;
    const int clearX = wrapX - kCaptureGap - kClearWidth;
    Place(ui.captureModeLabel, captureLabelX, top, toolbar.captureLabelWidth, 20);
    Place(ui.captureModeChoice, captureX, top - 3, toolbar.captureChoiceWidth, 120);
    Place(ui.clearHistory, clearX, top - 3, kClearWidth, 24);
    Place(ui.wordWrap, wrapX, top - 2, toolbar.wrapWidth, kCheckboxHeight);
    Place(ui.statusFollow, followX, top - 2, toolbar.followWidth, kCheckboxHeight);

    const int detailsWidth = MeasureGroupHeadingWidth(ui.fgInputsDetails);
    const int summaryX = kMargin + detailsWidth + kCaptureGap;
    Place(ui.fgInputsDetails, kMargin, top - 2, detailsWidth, kCheckboxHeight);
    Place(ui.fgInputsSummary, summaryX, top - 3, right - summaryX, 24);
}

// The two native diagnostic pages share the same content rectangle.
// Keep both sized even while one is hidden, preserving the log viewport.
void LayoutDiagnosticContent(const AppState& ui, int top, int width, int clientHeight)
{
    const int height = clientHeight - top - kMargin;
    Place(ui.status, kMargin, top, width > kMinimumLogWidth ? width : kMinimumLogWidth,
        height > kMinimumLogHeight ? height : kMinimumLogHeight);
    Place(ui.fgInputsList, kMargin, top, width > kMinimumLogWidth ? width : kMinimumLogWidth,
        height > kMinimumLogHeight ? height : kMinimumLogHeight);
    ResizeFgInputColumns(width);
}

} // namespace

void ApplyMinimumWindowTrackSize(HWND window, MINMAXINFO& info)
{
    const int statusWidth = MinimumStatusHeaderWidth(g_app);
    int clientWidth = statusWidth > kMinimumClientWidth ? statusWidth : kMinimumClientWidth;
    const int topWidth = MinimumTopHeaderWidth(g_app);
    if (topWidth > clientWidth) clientWidth = topWidth;
    const int fgPolicyWidth = 2 * kMargin + 2 * kGroupContentInset + 56 + kFgModeChoiceWidth +
        2 * kCompactSettingGap + kComboGap + 2 * kPolicyGap +
        MeasureInlineCheckboxWidth(g_app.fgMultiplierOverride) +
        MeasureInlineCheckboxWidth(g_app.fgOverrideOffAfterOn) +
        MeasureInlineCheckboxWidth(g_app.fgGetState) +
        MeasureInlineCheckboxWidth(g_app.fgDetailedDiagnosticsControl);
    const int fgInputsWidth = 2 * kMargin + 2 * kGroupContentInset + 2 * kPolicyGap +
        MeasureInlineCheckboxWidth(g_app.fgSyntheticInputs) +
        MeasureInlineCheckboxWidth(g_app.fgInputTrace) + MeasureInlineCheckboxWidth(g_app.fgInputStatus);
    if (fgPolicyWidth > clientWidth) clientWidth = fgPolicyWidth;
    if (fgInputsWidth > clientWidth) clientWidth = fgInputsWidth;
    RECT frame{ 0, 0, clientWidth, 1 };
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
    info.ptMinTrackSize.x = AdjustWindowRectEx(&frame, style, FALSE, exStyle)
        ? frame.right - frame.left : clientWidth;
    info.ptMinTrackSize.y = kMinimumWindowHeight;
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
    const int toolbarY = headingY + kDiagnosticTabHeight + kDiagnosticTabGap;
    const int logY = toolbarY + kStatusHeadingToLog;

    const int right = clientWidth - kMargin;
    const auto toolbar = MeasureCaptureToolbar(g_app);
    const int acquisitionButtonX = LayoutRuntime(g_app, runtimeY, right, toolbar);
    // Inventory describes the whole acquisition; align both edges with its buttons.
    Place(g_app.diagnosticTabs, kMargin, headingY - 3,
        acquisitionButtonX - kMargin - kCaptureGap, kDiagnosticTabHeight);
    Place(g_app.wrappedInventory, acquisitionButtonX, headingY - 3,
        right - acquisitionButtonX, kDiagnosticTabHeight);
    LayoutCaptureToolbar(g_app, toolbarY, right, toolbar);
    LayoutDiagnosticContent(g_app, logY, usableWidth, clientHeight);

    // A moved control can expose or cover an old sibling rectangle.
    // Repaint the parent background, native child controls and their borders
    // only after the entire layout is in place. This is a resize-time
    // operation, not part of runtime capture or Remote status polling.
    RedrawWindow(g_app.window, nullptr, nullptr,
        RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

} // namespace ReflexProbeController
