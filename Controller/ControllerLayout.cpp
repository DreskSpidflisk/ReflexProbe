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
constexpr int kFgGroupTop = 142;
constexpr int kFgGroupHeight = 122;
constexpr int kPresentationGroupTop = 277;
constexpr int kPresentationGroupHeight = 56;
// Preserve the acquisition-button block height at narrow widths.
constexpr int kRuntimeTop = kPresentationGroupTop + kPresentationGroupHeight + 4;
constexpr int kStatusHeadingTop = 408;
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

// Decorative frames are siblings, not radio-button parents. Keep the existing
// WS_GROUP boundaries and native radio behavior unchanged.
int LayoutFramedRadioPair(HWND frame, HWND off, HWND on, int x, int y, int height)
{
    const int horizontalPadding = frame ? 4 : 0;
    const int verticalPadding = 2;
    const int offWidth = off ? MeasureCompactRadioWidth(off) : 0;
    const int onWidth = on ? MeasureCompactRadioWidth(on) : 0;
    const int width = offWidth + onWidth + 2 * horizontalPadding;

    if (frame)
        MoveWindow(frame, x, y - verticalPadding,
            width, height + 2 * verticalPadding, TRUE);
    if (off)
        MoveWindow(off, x + horizontalPadding, y, offWidth, height, TRUE);
    if (on)
        MoveWindow(on, x + horizontalPadding + offWidth, y, onWidth, height, TRUE);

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
int RemoteStatusWidth()
{
    const int stopped = MeasurePlainLabelWidth(g_app.remoteStatus, L"Not listening");
    const int active = MeasurePlainLabelWidth(g_app.remoteStatus, L"Listening (8+4)");
    return stopped > active ? stopped : active;
}
int RemoteActionWidth()
{
    const int measured = MeasurePlainLabelWidth(g_app.remoteAction) + 18;
    return measured > kRemoteActionWidth ? measured : kRemoteActionWidth;
}
#endif
int TopArgumentsMinimumWidth()
{
    int width = MeasurePlainLabelWidth(g_app.argumentsLabel);
#ifdef REFLEXPROBE_REMOTE
    if (g_app.remoteAction) width += 3 * kTopInputGap + 2 + RemoteStatusWidth() + RemoteActionWidth();
#endif
    return width;
}
int MinimumTopHeaderWidth()
{
    return 2 * kMargin + kBrowseWidth + 2 * kTopInputGap +
        MeasurePlainLabelWidth(g_app.gameLabel) + TopArgumentsMinimumWidth();
}

} // namespace

int MinimumWindowTrackWidth(HWND window)
{
    const int statusWidth = MinimumStatusHeaderWidth();
    int clientWidth = statusWidth > kMinimumClientWidth ? statusWidth : kMinimumClientWidth;
    const int topWidth = MinimumTopHeaderWidth();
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

    // Reduce the former 35% arguments allocation by 15%, transferring the
    // saved width to the executable. At narrow widths reserve both captions.
    constexpr int inputGap = kTopInputGap;
    const int availableEditWidth = usableWidth - kBrowseWidth - 2 * inputGap;
    const int editWidth = availableEditWidth > 100 ? availableEditWidth : 100;
    const int argumentsLabelWidth = MeasurePlainLabelWidth(g_app.argumentsLabel);
    const int minimumArgumentsWidth = TopArgumentsMinimumWidth();
    int argumentsWidth = editWidth * 35 / 100;
    argumentsWidth = argumentsWidth * 85 / 100;
    if (argumentsWidth < minimumArgumentsWidth)
        argumentsWidth = minimumArgumentsWidth;
    const int gameCaptionWidth = MeasurePlainLabelWidth(g_app.gameLabel);
    const int minimumGameWidth = gameCaptionWidth > 50 ? gameCaptionWidth : 50;
    if (argumentsWidth > editWidth - minimumGameWidth)
        argumentsWidth = editWidth - minimumGameWidth;
    const int gameWidth = editWidth - argumentsWidth;
    const int browseX = kMargin + gameWidth + inputGap;
    const int argumentsX = browseX + kBrowseWidth + inputGap;
    const int gameLabelWidth = MeasurePlainLabelWidth(g_app.gameLabel);
    if (g_app.gameLabel)
        MoveWindow(g_app.gameLabel, kMargin, 12, gameLabelWidth, 20, TRUE);
    if (g_app.gamePath)
        MoveWindow(g_app.gamePath, kMargin, 34, gameWidth, 24, TRUE);
    if (g_app.browse)
        MoveWindow(g_app.browse, browseX, 33, kBrowseWidth, 26, TRUE);
    if (g_app.argumentsLabel)
        MoveWindow(g_app.argumentsLabel, argumentsX, 12, argumentsLabelWidth, 20, TRUE);
#ifdef REFLEXPROBE_REMOTE
    if (g_app.remoteAction) {
        const int actionWidth = RemoteActionWidth();
        const int statusWidth = RemoteStatusWidth();
        const int statusX = clientWidth - kMargin - statusWidth;
        const int actionX = statusX - inputGap - actionWidth;
        // Native pushbutton text sits three pixels below the adjacent
        // static captions at the original top-row position.
        MoveWindow(g_app.remoteAction, actionX, 7, actionWidth, 24, TRUE);
        MoveWindow(g_app.remoteStatus, statusX, 12, statusWidth, 20, TRUE);
        MoveWindow(g_app.remoteDivider, actionX - inputGap - 2, 12, 2, 18, TRUE);
    }
#endif
    if (g_app.arguments)
        MoveWindow(g_app.arguments, argumentsX, 34, argumentsWidth, 24, TRUE);

    // Pack the Reflex row using the same measured captions as the FG rows.
    // If a larger font leaves insufficient room, wrap the two policy checkboxes
    // rather than clipping them or increasing the established minimum width.
    const int reflexStartX = kMargin + 18;
    const int overrideWidth = MeasureInlineCheckboxWidth(g_app.overrideEnable);
    const int fpsLabelWidth = MeasurePlainLabelWidth(g_app.fpsLabel);
    const int boostWidth = MeasureInlineCheckboxWidth(g_app.forceBoost);
    const int sleepWidth = MeasureInlineCheckboxWidth(g_app.countReflexSleep);
    const int reflexRowWidth = overrideWidth + kOverrideRefreshWidth +
        kOverrideFpsWidth + fpsLabelWidth + boostWidth + sleepWidth +
        3 * kInlineGap + 2 * kPolicyGap;
    const bool wrapReflexPolicies =
        reflexStartX + reflexRowWidth > clientWidth - kMargin - 10;
    const int reflexExtraHeight = wrapReflexPolicies ? 28 : 0;

    if (g_app.reflexGroup)
        MoveWindow(g_app.reflexGroup, kMargin, kReflexGroupTop,
            usableWidth, kReflexGroupHeight + reflexExtraHeight, TRUE);
    if (g_app.reflexProbing)
        MoveWindow(g_app.reflexProbing, kMargin + 14, kReflexGroupTop - 9,
            MeasureGroupHeadingWidth(g_app.reflexProbing), 22, TRUE);

    int reflexX = reflexStartX;
    if (g_app.overrideEnable) {
        MoveWindow(g_app.overrideEnable, reflexX, kReflexGroupTop + 22, overrideWidth, 22, TRUE);
        reflexX += overrideWidth + kInlineGap;
    }
    if (g_app.overrideRefreshChoice) {
        MoveWindow(g_app.overrideRefreshChoice, reflexX, kReflexGroupTop + 20,
            kOverrideRefreshWidth, 220, TRUE);
        reflexX += kOverrideRefreshWidth + kInlineGap;
    }
    if (g_app.overrideFps) {
        MoveWindow(g_app.overrideFps, reflexX, kReflexGroupTop + 21, kOverrideFpsWidth, 24, TRUE);
        reflexX += kOverrideFpsWidth + kInlineGap;
    }
    if (g_app.fpsLabel) {
        MoveWindow(g_app.fpsLabel, reflexX, kReflexGroupTop + 24, fpsLabelWidth, 20, TRUE);
        reflexX += fpsLabelWidth + kPolicyGap;
    }
    const int reflexPolicyY = kReflexGroupTop + 22 + reflexExtraHeight;
    if (wrapReflexPolicies)
        reflexX = reflexStartX;
    if (g_app.forceBoost) {
        MoveWindow(g_app.forceBoost, reflexX, reflexPolicyY, boostWidth, 22, TRUE);
        reflexX += boostWidth + kPolicyGap;
    }
    if (g_app.countReflexSleep)
        MoveWindow(g_app.countReflexSleep, reflexX, reflexPolicyY, sleepWidth, 22, TRUE);

    if (g_app.fgGroup)
        MoveWindow(g_app.fgGroup, kMargin, kFgGroupTop + reflexExtraHeight,
            usableWidth, kFgGroupHeight, TRUE);
    if (g_app.fgProbing)
        MoveWindow(g_app.fgProbing, kMargin + 14, kFgGroupTop + reflexExtraHeight - 9,
            MeasureGroupHeadingWidth(g_app.fgProbing), 22, TRUE);

    // Compact one-line FG override layout, including both independent Off/On
    // radio groups. Text-derived widths reclaim the blank areas of fixed slots
    // at the minimum window size while still using the actual UI font.
    int fgX = kMargin + 18;
    const int fgRowY = kFgGroupTop + 22 + reflexExtraHeight;
    const int fgControlHeight = 22;
    const int fgGroupGap = 5;
    const int fgRadioGap = 1;
    if (g_app.fgForceAutoOn) {
        const int width = MeasureGroupHeadingWidth(g_app.fgForceAutoOn);
        MoveWindow(g_app.fgForceAutoOn, fgX, fgRowY, width, fgControlHeight, TRUE);
        fgX += width + fgGroupGap;
    }
    if (g_app.fgMenuOverride) {
        const int width = MeasureGroupHeadingWidth(g_app.fgMenuOverride);
        MoveWindow(g_app.fgMenuOverride, fgX, fgRowY, width, fgControlHeight, TRUE);
        fgX += width + fgRadioGap;
    }
    fgX += LayoutFramedRadioPair(g_app.fgMenuFrame, g_app.fgMenuOff,
        g_app.fgMenuOn, fgX, fgRowY, fgControlHeight) + fgGroupGap;
    if (g_app.fgRetentionOverride) {
        const int width = MeasureGroupHeadingWidth(g_app.fgRetentionOverride);
        MoveWindow(g_app.fgRetentionOverride, fgX, fgRowY, width, fgControlHeight, TRUE);
        fgX += width + fgRadioGap;
    }
    LayoutFramedRadioPair(g_app.fgRetentionFrame, g_app.fgRetentionOff,
        g_app.fgRetentionOn, fgX, fgRowY, fgControlHeight);
    // Pack the second FG row by actual caption widths, just like the first.
    // The multiplier combo only contains 2X-6X; do not reserve room for
    // longer placeholder labels or stretch the row to align with the one above.
    int fgLowerX = kMargin + 18;
    const int fgLowerY = kFgGroupTop + 52 + reflexExtraHeight;
    const int fgMultiplierComboWidth = 56;
    const int fgOffModeComboWidth = 112;
    const int fgLowerGap = 3;
    if (g_app.fgMultiplierOverride) {
        const int width = MeasureInlineCheckboxWidth(g_app.fgMultiplierOverride);
        MoveWindow(g_app.fgMultiplierOverride, fgLowerX, fgLowerY,
            width, fgControlHeight, TRUE);
        fgLowerX += width + fgGroupGap;
    }
    if (g_app.fgMultiplierChoice) {
        MoveWindow(g_app.fgMultiplierChoice, fgLowerX, fgLowerY - 2,
            fgMultiplierComboWidth, 112, TRUE);
        fgLowerX += fgMultiplierComboWidth + fgLowerGap;
    }
    if (g_app.fgOverrideOffAfterOn) {
        const int width = MeasureInlineCheckboxWidth(g_app.fgOverrideOffAfterOn);
        MoveWindow(g_app.fgOverrideOffAfterOn, fgLowerX, fgLowerY,
            width, fgControlHeight, TRUE);
        fgLowerX += width + fgGroupGap;
    }
    if (g_app.fgOffModeChoice) {
        MoveWindow(g_app.fgOffModeChoice, fgLowerX, fgLowerY - 2,
            fgOffModeComboWidth, 90, TRUE);
        fgLowerX += fgOffModeComboWidth + fgLowerGap;
    }
    if (g_app.fgSyntheticInputs)
        MoveWindow(g_app.fgSyntheticInputs, fgLowerX, fgLowerY,
            MeasureInlineCheckboxWidth(g_app.fgSyntheticInputs), fgControlHeight, TRUE);

    // Keep intervention on the upper rows and observation on the third row.
    int fgThirdX = kMargin + 18;
    const int fgThirdY = kFgGroupTop + 82 + reflexExtraHeight;
    const HWND thirdRow[] = {g_app.fgGetState, g_app.fgInputTrace,
        g_app.fgDetailedDiagnosticsControl};
    for (HWND control : thirdRow) {
        if (!control) continue;
        const int width = MeasureInlineCheckboxWidth(control);
        MoveWindow(control, fgThirdX, fgThirdY, width, fgControlHeight, TRUE);
        fgThirdX += width + kPolicyGap;
    }

    if (g_app.presentationGroup)
        MoveWindow(g_app.presentationGroup, kMargin, kPresentationGroupTop + reflexExtraHeight,
            usableWidth, kPresentationGroupHeight, TRUE);
    if (g_app.presentationProbing)
        MoveWindow(g_app.presentationProbing, kMargin + 14, kPresentationGroupTop + reflexExtraHeight - 9,
            MeasureGroupHeadingWidth(g_app.presentationProbing), 22, TRUE);

    // Match the FG multiplier checkbox/dropdown and the gap before FG Off.
    int presentationX = kMargin + 18;
    const int presentationY = kPresentationGroupTop + reflexExtraHeight + 20;
    if (g_app.presentationSyncOverride) {
        const int width = MeasureInlineCheckboxWidth(g_app.presentationSyncOverride);
        MoveWindow(g_app.presentationSyncOverride, presentationX, presentationY, width, 22, TRUE);
        presentationX += width + fgGroupGap;
    }
    if (g_app.presentationSyncChoice) {
        MoveWindow(g_app.presentationSyncChoice, presentationX, presentationY - 2, 56, 124, TRUE);
        presentationX += 56 + fgLowerGap;
    }
    if (g_app.presentationTearingOverride) {
        const int width = MeasureInlineCheckboxWidth(g_app.presentationTearingOverride);
        MoveWindow(g_app.presentationTearingOverride, presentationX, presentationY, width, 22, TRUE);
        presentationX += width + fgRadioGap;
    }
    LayoutFramedRadioPair(g_app.presentationTearingFrame, g_app.presentationTearingOff,
        g_app.presentationTearingOn, presentationX, presentationY, 22);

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
    const int runtimeY = kRuntimeTop + reflexExtraHeight;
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
    const int headingY = kStatusHeadingTop + reflexExtraHeight;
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
        MoveWindow(g_app.captureModeLabel, captureLabelX, kStatusHeadingTop + reflexExtraHeight, labelWidth, 20, TRUE);
    if (g_app.captureModeChoice)
        MoveWindow(g_app.captureModeChoice, captureX, kStatusHeadingTop + reflexExtraHeight - 3, captureWidth, 120, TRUE);
    if (g_app.clearHistory)
        MoveWindow(g_app.clearHistory, clearX, kStatusHeadingTop + reflexExtraHeight - 3, kClearWidth, 24, TRUE);
    if (g_app.wordWrap)
        MoveWindow(g_app.wordWrap, wrapX, kStatusHeadingTop + reflexExtraHeight - 2, wrapWidth, 22, TRUE);

    if (g_app.status) {
        int statusHeight = clientHeight - kStatusTop - reflexExtraHeight - kMargin;
        if (statusHeight < 80)
            statusHeight = 80;
        MoveWindow(g_app.status, kMargin, kStatusTop + reflexExtraHeight, usableWidth > 50 ? usableWidth : 50, statusHeight, TRUE);
    }
}

} // namespace ReflexProbeController
