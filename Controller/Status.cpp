#include "ControllerInternal.h"
#include "ControllerLayout.h"
#include "ResourceIds.h"
#ifdef REFLEXPROBE_REMOTE
#include "RemoteListener.h"
#endif

#include <windowsx.h>
#include <wchar.h>
#include <stdio.h>
#include <string>

namespace ReflexProbeController {

void SetChildFont(HWND child, HFONT font)
{
    if (child)
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

namespace {

// All EDIT mutations and user messages run on the Controller UI thread.
// Ignore programmatic scroll/size messages while restoring this view.
bool statusUpdating = false;

class StatusUpdateScope {
public:
    StatusUpdateScope() : previous_(statusUpdating) { statusUpdating = true; }
    ~StatusUpdateScope() { statusUpdating = previous_; }
    StatusUpdateScope(const StatusUpdateScope&) = delete;
    StatusUpdateScope& operator=(const StatusUpdateScope&) = delete;
private:
    bool previous_;
};

// The paused path temporarily moves the native caret to the append point.
// Suppress intermediate painting, then invalidate the restored viewport and
// native scrollbars once. Never make a hidden control visible.
class StatusRedrawScope {
public:
    explicit StatusRedrawScope(HWND edit)
        : edit_(edit), suspended_(IsWindowVisible(edit) != FALSE)
    {
        if (suspended_)
            SendMessageW(edit_, WM_SETREDRAW, FALSE, 0);
    }
    ~StatusRedrawScope()
    {
        if (suspended_) {
            SendMessageW(edit_, WM_SETREDRAW, TRUE, 0);
            RedrawWindow(edit_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME);
        }
    }
    StatusRedrawScope(const StatusRedrawScope&) = delete;
    StatusRedrawScope& operator=(const StatusRedrawScope&) = delete;
private:
    HWND edit_;
    bool suspended_;
};

constexpr wchar_t kTrimNotice[] =
    L"[Earlier log lines discarded to keep the live display rolling.]\r\n";
constexpr DWORD kTrimNoticeLength = static_cast<DWORD>(_countof(kTrimNotice) - 1);

struct StatusViewport {
    LRESULT anchor = 0; // first visible character, independent of wrapped rows
    DWORD selectionStart = 0;
    DWORD selectionEnd = 0;
    bool reversedSelection = false;
    int horizontal = -1;
};

StatusViewport CaptureStatusViewport(HWND edit)
{
    StatusViewport view{};
    const LRESULT first = SendMessageW(edit, EM_GETFIRSTVISIBLELINE, 0, 0);
    const LRESULT anchor = SendMessageW(edit, EM_LINEINDEX, static_cast<WPARAM>(first), 0);
    if (anchor >= 0)
        view.anchor = anchor;
    SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&view.selectionStart),
        reinterpret_cast<LPARAM>(&view.selectionEnd));

    // EM_GETSEL reports ordered bounds. When the active caret is at the
    // lower bound, restore the range in reverse so an upward selection
    // does not change direction on the next native key/drag event.
    if (view.selectionStart != view.selectionEnd && GetFocus() == edit) {
        POINT caret{};
        if (GetCaretPos(&caret)) {
            const LRESULT position = SendMessageW(edit, EM_POSFROMCHAR, view.selectionStart, 0);
            view.reversedSelection = position != -1 &&
                GET_X_LPARAM(position) == caret.x && GET_Y_LPARAM(position) == caret.y;
        }
    }

    if (GetWindowLongPtrW(edit, GWL_STYLE) & WS_HSCROLL) {
        SCROLLINFO horizontal{sizeof(horizontal), SIF_POS};
        if (GetScrollInfo(edit, SB_HORZ, &horizontal))
            view.horizontal = horizontal.nPos;
    }
    return view;
}

void RestoreStatusViewport(HWND edit, const StatusViewport& view)
{
    // Restore the selection first, since setting it can move the native
    // viewport. Then seek back to the retained character, not the caret.
    SendMessageW(edit, EM_SETSEL,
        view.reversedSelection ? view.selectionEnd : view.selectionStart,
        view.reversedSelection ? view.selectionStart : view.selectionEnd);
    const LRESULT target = SendMessageW(edit, EM_LINEFROMCHAR, static_cast<WPARAM>(view.anchor), 0);
    const LRESULT first = SendMessageW(edit, EM_GETFIRSTVISIBLELINE, 0, 0);
    if (target >= 0 && first != target)
        SendMessageW(edit, EM_LINESCROLL, 0, target - first);

    // Standard EDIT handles its own horizontal scrollbar. The thumb
    // position message is 16-bit, so only restore representable positions.
    if (view.horizontal >= 0 && view.horizontal <= 0xffff &&
        (GetWindowLongPtrW(edit, GWL_STYLE) & WS_HSCROLL)) {
        SCROLLINFO horizontal{sizeof(horizontal), SIF_POS};
        if (GetScrollInfo(edit, SB_HORZ, &horizontal) && horizontal.nPos != view.horizontal)
            SendMessageW(edit, WM_HSCROLL, MAKEWPARAM(SB_THUMBPOSITION, view.horizontal), 0);
    }
}

void AdjustStatusViewportForTrim(StatusViewport& view, size_t discarded)
{
    if (!discarded)
        return;
    const DWORD removed = static_cast<DWORD>(discarded);
    const auto remapSelection = [removed](DWORD position) {
        return (position >= removed ? position - removed : 0) + kTrimNoticeLength;
    };
    view.selectionStart = remapSelection(view.selectionStart);
    view.selectionEnd = remapSelection(view.selectionEnd);
    // When the reader's anchor was evicted, show the existing discard
    // notice and the oldest surviving text instead of jumping to the end.
    view.anchor = view.anchor >= static_cast<LRESULT>(removed)
        ? view.anchor - static_cast<LRESULT>(removed) + kTrimNoticeLength : 0;
}

void SetStatusCaretToEnd()
{
    if (!g_app.status)
        return;

    const int textLength = GetWindowTextLengthW(g_app.status);
    SendMessageW(g_app.status, EM_SETSEL,
        static_cast<WPARAM>(textLength), static_cast<LPARAM>(textLength));
}

void ScrollStatusTail()
{
    SetStatusCaretToEnd();
    if (g_app.status)
        SendMessageW(g_app.status, EM_SCROLLCARET, 0, 0);
}

bool StatusAtBottom(HWND edit)
{
    SCROLLINFO scroll{sizeof(scroll), SIF_RANGE | SIF_PAGE | SIF_POS};
    if (!GetScrollInfo(edit, SB_VERT, &scroll))
        return false;
    const int64_t pageAdjustment = scroll.nPage ? static_cast<int64_t>(scroll.nPage) - 1 : 0;
    return scroll.nPos >= static_cast<int64_t>(scroll.nMax) - pageAdjustment;
}

bool StatusHasSelection(HWND edit)
{
    DWORD first = 0, last = 0;
    SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&first), reinterpret_cast<LPARAM>(&last));
    return first != last;
}

LRESULT CallStatusEdit(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (g_app.statusOriginalProc)
        return CallWindowProcW(g_app.statusOriginalProc, window, message, wParam, lParam);
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

void SetStatusFollow(bool enabled)
{
    if (g_app.statusFollowEnabled != enabled) {
        g_app.statusFollowEnabled = enabled;
        if (g_app.statusFollow)
            Button_SetCheck(g_app.statusFollow, enabled ? BST_CHECKED : BST_UNCHECKED);
    }
    if (enabled && g_app.status) {
        StatusUpdateScope updating;
        ScrollStatusTail();
    }
}

// Keep the existing EDIT log continuously useful in intensive Raw sessions.
// Trimming is rare (every few MiB), removes whole lines, and never touches
// the controller's separately retained binary Raw ring.
size_t TrimStatusHistory(size_t incomingChars)
{
    if (!g_app.status)
        return 0;

    constexpr size_t kHeadroom = 512u * 1024u;
    constexpr size_t kTrimTarget = 4u * 1024u * 1024u;
    const int length = GetWindowTextLengthW(g_app.status);
    if (length <= 0 || static_cast<size_t>(length) + incomingChars <
            kStatusTextLimit - kHeadroom)
        return 0;

    const SIZE_T bytes = (static_cast<SIZE_T>(length) + 1) * sizeof(wchar_t);
    wchar_t* snapshot = static_cast<wchar_t*>(HeapAlloc(GetProcessHeap(), 0, bytes));
    if (!snapshot)
        return 0;
    const int copied = GetWindowTextW(g_app.status, snapshot, length + 1);
    if (copied <= 0) {
        HeapFree(GetProcessHeap(), 0, snapshot);
        return 0;
    }

    const size_t seekFrom = kTrimTarget < static_cast<size_t>(copied)
        ? kTrimTarget : static_cast<size_t>(copied) / 2;
    // A newline *after* the trim target ensures no diagnostic is cut in half.
    const wchar_t* newline = wcschr(snapshot + seekFrom, L'\n');
    const size_t removeChars = newline
        ? static_cast<size_t>(newline - snapshot + 1) : 0;
    HeapFree(GetProcessHeap(), 0, snapshot);
    if (!removeChars)
        return 0;

    SendMessageW(g_app.status, EM_SETSEL, 0, static_cast<LPARAM>(removeChars));
    SendMessageW(g_app.status, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));
    SendMessageW(g_app.status, EM_SETSEL, 0, 0);
    SendMessageW(g_app.status, EM_REPLACESEL, FALSE,
        reinterpret_cast<LPARAM>(kTrimNotice));
    return removeChars;
}

static void AppendStatus(const wchar_t* text)
{
    if (!g_app.status || !text)
        return;

    StatusUpdateScope updating;
    if (g_app.statusFollowEnabled) {
        // The ordinary live path has no viewport/selection queries or
        // redraw suppression. Keep capture and batching unchanged.
        TrimStatusHistory(wcslen(text));
        SetStatusCaretToEnd();
        SendMessageW(g_app.status, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text));
        SendMessageW(g_app.status, EM_SCROLLCARET, 0, 0);
        return;
    }

    StatusViewport view = CaptureStatusViewport(g_app.status);
    StatusRedrawScope redraw(g_app.status);
    const size_t discarded = TrimStatusHistory(wcslen(text));
    AdjustStatusViewportForTrim(view, discarded);
    SetStatusCaretToEnd();
    SendMessageW(g_app.status, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text));
    RestoreStatusViewport(g_app.status, view);
}

void AppendLiveStatus(const wchar_t* text)
{
    // One boundary for newly emitted, already formatted diagnostics.
    // Local history trimming and replay deliberately bypass it.
    AppendStatus(text);
#ifdef REFLEXPROBE_REMOTE
    AppendRemoteLog(text);
#endif
}

void AppendStatusCount(const wchar_t* text, size_t count)
{
    if (!text || !count)
        return;

    wchar_t chunk[1024]{};
    while (count) {
        const size_t copyCount = count < (_countof(chunk) - 1) ? count : (_countof(chunk) - 1);
        wmemcpy(chunk, text, copyCount);
        chunk[copyCount] = 0;
        AppendStatus(chunk);
        text += copyCount;
        count -= copyCount;
    }
}

// UI-thread-only conversion cache. System clock and QPC are re-anchored
// periodically; repeated events in the same local second reuse one conversion.
void FormatTimestamp(LONGLONG eventQpc, wchar_t* out, size_t outCount)
{
    if (!out || !outCount)
        return;

    static LARGE_INTEGER frequency{};
    static LONGLONG anchorQpc = 0;
    static ULONGLONG anchorUtc = 0;
    static ULONGLONG lastConvertedSecond = ~0ULL;
    static SYSTEMTIME cachedLocal{};

    if (!frequency.QuadPart && !QueryPerformanceFrequency(&frequency))
        frequency.QuadPart = 0;

    LARGE_INTEGER now{};
    if (frequency.QuadPart > 0 && QueryPerformanceCounter(&now)) {
        if (!anchorQpc || now.QuadPart < anchorQpc ||
            now.QuadPart - anchorQpc >= frequency.QuadPart) {
            FILETIME utc{};
            GetSystemTimeAsFileTime(&utc);
            ULARGE_INTEGER value{};
            value.LowPart = utc.dwLowDateTime;
            value.HighPart = utc.dwHighDateTime;
            anchorUtc = value.QuadPart;
            anchorQpc = now.QuadPart;
        }

        const LONGLONG chosenQpc = eventQpc > 0 ? eventQpc : now.QuadPart;
        const double offset =
            (static_cast<double>(chosenQpc - anchorQpc) * 10000000.0) /
            static_cast<double>(frequency.QuadPart);
        const LONGLONG offsetTicks = static_cast<LONGLONG>(offset);
        const ULONGLONG utcTicks = offsetTicks < 0 &&
            static_cast<ULONGLONG>(-offsetTicks) > anchorUtc
            ? 0 : static_cast<ULONGLONG>(static_cast<LONGLONG>(anchorUtc) + offsetTicks);
        const ULONGLONG second = utcTicks / 10000000ULL;

        if (second != lastConvertedSecond) {
            FILETIME utc{};
            utc.dwLowDateTime = static_cast<DWORD>(utcTicks);
            utc.dwHighDateTime = static_cast<DWORD>(utcTicks >> 32);
            FILETIME local{};
            SYSTEMTIME converted{};
            if (FileTimeToLocalFileTime(&utc, &local) &&
                FileTimeToSystemTime(&local, &converted)) {
                cachedLocal = converted;
                lastConvertedSecond = second;
            } else {
                GetLocalTime(&cachedLocal);
                lastConvertedSecond = second;
            }
        }
    } else {
        GetLocalTime(&cachedLocal);
    }

    swprintf_s(out, outCount, L"[%02u:%02u:%02u] ",
        static_cast<unsigned int>(cachedLocal.wHour),
        static_cast<unsigned int>(cachedLocal.wMinute),
        static_cast<unsigned int>(cachedLocal.wSecond));
}

bool EnsureTextBufferCapacity(TextBuffer& buffer, size_t requiredChars)
{
    if (requiredChars <= buffer.capacity)
        return true;

    size_t newCapacity = buffer.capacity ? buffer.capacity : kInitialTextBufferCapacity;
    while (newCapacity < requiredChars) {
        if (newCapacity > static_cast<size_t>(-1) / 2)
            return false;
        newCapacity *= 2;
    }

    if (newCapacity > static_cast<size_t>(-1) / sizeof(wchar_t))
        return false;

    const SIZE_T bytes = static_cast<SIZE_T>(newCapacity * sizeof(wchar_t));
    void* memory = buffer.data
        ? HeapReAlloc(GetProcessHeap(), 0, buffer.data, bytes)
        : HeapAlloc(GetProcessHeap(), 0, bytes);
    if (!memory)
        return false;

    buffer.data = static_cast<wchar_t*>(memory);
    buffer.capacity = newCapacity;
    if (!buffer.length)
        buffer.data[0] = 0;
    return true;
}

void FreeTextBuffer(TextBuffer& buffer)
{
    if (buffer.data)
        HeapFree(GetProcessHeap(), 0, buffer.data);
    buffer = {};
}

bool AppendTextBufferCount(TextBuffer& buffer, const wchar_t* text, size_t count)
{
    if (!text || !count)
        return true;
    if (buffer.length > static_cast<size_t>(-1) - count - 1)
        return false;

    const size_t requiredChars = buffer.length + count + 1;
    if (!EnsureTextBufferCapacity(buffer, requiredChars))
        return false;

    wmemcpy(buffer.data + buffer.length, text, count);
    buffer.length += count;
    buffer.data[buffer.length] = 0;
    return true;
}

bool AppendTextBuffer(TextBuffer& buffer, const wchar_t* text)
{
    return !text || AppendTextBufferCount(buffer, text, wcslen(text));
}

bool AppendTextBufferLineAtQpc(TextBuffer& buffer, const wchar_t* text, LONGLONG eventQpc)
{
    if (!text)
        return true;

    const wchar_t* cursor = text;
    for (;;) {
        const wchar_t* newline = wcsstr(cursor, L"\r\n");
        const size_t lineLength = newline ? static_cast<size_t>(newline - cursor) : wcslen(cursor);

        wchar_t timestamp[32]{};
        FormatTimestamp(eventQpc, timestamp, _countof(timestamp));
        if (!AppendTextBuffer(buffer, timestamp) ||
            !AppendTextBufferCount(buffer, cursor, lineLength) ||
            !AppendTextBuffer(buffer, L"\r\n")) {
            return false;
        }

        if (!newline)
            break;
        cursor = newline + 2;
    }

    return true;
}

static const wchar_t* FormatDisplayLine(const wchar_t* text, LONGLONG eventQpc)
{
    if (!text)
        return nullptr;

    // Build one contiguous append instead of three EDIT operations per line.
    // The scratch buffer is reusable and lives in the controller only.
    TextBuffer& scratch = g_app.displayScratch;
    scratch.length = 0;
    if (scratch.data)
        scratch.data[0] = 0;
    return AppendTextBufferLineAtQpc(scratch, text, eventQpc) ? scratch.data : nullptr;
}

void AppendDisplayLineAtQpc(const wchar_t* text, LONGLONG eventQpc)
{
    if (const wchar_t* formatted = FormatDisplayLine(text, eventQpc))
        AppendLiveStatus(formatted);
}

void ReplayStartupDiagnostics()
{
    if (const wchar_t* formatted = FormatDisplayLine(g_app.startupDiagnostics.data, 0))
        AppendStatus(formatted);
}

void AppendDisplayLine(const wchar_t* text)
{
    AppendDisplayLineAtQpc(text, 0);
}

void AppendStatusLineAtQpc(const wchar_t* text, LONGLONG eventQpc)
{
    // Retain only startup text, without its original timestamps. Later diagnostics
    // remain visible during the session but are not stored for Clear.
    if (text && g_app.capturingStartupDiagnostics) {
        if (g_app.startupDiagnostics.length)
            AppendTextBuffer(g_app.startupDiagnostics, L"\r\n");
        AppendTextBuffer(g_app.startupDiagnostics, text);
    }
    AppendDisplayLineAtQpc(text, eventQpc);
}

void AppendStatusLine(const wchar_t* text)
{
    AppendStatusLineAtQpc(text, 0);
}

namespace {

HFONT DefaultStatusFont()
{
    return static_cast<HFONT>(GetStockObject(ANSI_FIXED_FONT));
}

HFONT CreateStatusFont(int percent)
{
    LOGFONTW description{};
    if (GetObjectW(DefaultStatusFont(), static_cast<int>(sizeof(description)),
            &description) != static_cast<int>(sizeof(description)))
        return nullptr;

    if (g_app.statusFontResource) {
        // A 13-pixel em at 100%, with normal proportional scaling of the
        // fixed-pitch glyphs. Do not inherit the raster font's explicit width.
        description.lfHeight = -MulDiv(13, percent, 100);
        description.lfWidth = 0;
        description.lfWeight = FW_NORMAL;
        description.lfCharSet = DEFAULT_CHARSET;
        description.lfOutPrecision = OUT_TT_ONLY_PRECIS;
        description.lfQuality = DEFAULT_QUALITY;
        description.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
        wcscpy_s(description.lfFaceName, L"Go Mono");
    } else {
        description.lfHeight = MulDiv(description.lfHeight, percent, 100);
        description.lfWidth = MulDiv(description.lfWidth, percent, 100);
    }
    return CreateFontIndirectW(&description);
}

void SetStatusZoom(int percent)
{
    if (!g_app.status || percent == g_app.statusZoomPercent)
        return;

    HFONT newFont = nullptr;
    if (g_app.statusFontResource || percent != 100) {
        newFont = CreateStatusFont(percent);
        if (!newFont)
            return;
    }

    StatusUpdateScope updating;
    const bool follow = g_app.statusFollowEnabled;
    const StatusViewport view = follow ? StatusViewport{} : CaptureStatusViewport(g_app.status);
    const HFONT previous = g_app.statusZoomFont;
    SetChildFont(g_app.status, newFont ? newFont : DefaultStatusFont());
    g_app.statusZoomFont = newFont;
    g_app.statusZoomPercent = percent;
    if (previous)
        DeleteObject(previous);

    if (follow)
        ScrollStatusTail();
    else
        RestoreStatusViewport(g_app.status, view);

    if (g_app.statusZoom)
        SendMessageW(g_app.statusZoom, CB_SETCURSEL,
            (percent - kMinStatusZoom) / kStatusZoomStep, 0);
}

} // namespace

void InitializeStatusFont()
{
    const HRSRC resource = FindResourceW(g_app.instance,
        MAKEINTRESOURCEW(IDR_STATUS_FONT), RT_RCDATA);
    if (!resource)
        return;
    const DWORD size = SizeofResource(g_app.instance, resource);
    const HGLOBAL loaded = LoadResource(g_app.instance, resource);
    void* bytes = loaded ? LockResource(loaded) : nullptr;
    if (!bytes || !size)
        return;

    DWORD count = 0;
    g_app.statusFontResource = AddFontMemResourceEx(bytes, size, nullptr, &count);
    if (!g_app.statusFontResource)
        return;

    g_app.statusZoomFont = CreateStatusFont(100);
    // CreateFontIndirect can silently substitute another family. Verify the
    // selected face once before adopting the embedded font.
    bool correctFace = false;
    HDC dc = GetDC(g_app.window);
    if (dc) {
        if (g_app.statusZoomFont) {
            HGDIOBJ previous = SelectObject(dc, g_app.statusZoomFont);
            if (previous && previous != HGDI_ERROR) {
                wchar_t face[LF_FACESIZE]{};
                correctFace = GetTextFaceW(dc, LF_FACESIZE, face) > 0 &&
                    _wcsicmp(face, L"Go Mono") == 0;
                SelectObject(dc, previous);
            }
        }
        ReleaseDC(g_app.window, dc);
    }
    if (!correctFace)
        ReleaseStatusFont();
}

void ReleaseStatusFont()
{
    if (g_app.statusZoomFont) {
        DeleteObject(g_app.statusZoomFont);
        g_app.statusZoomFont = nullptr;
    }
    if (g_app.statusFontResource) {
        RemoveFontMemResourceEx(g_app.statusFontResource);
        g_app.statusFontResource = nullptr;
    }
}

void ShowStatusFontLicense()
{
    const HRSRC resource = FindResourceW(g_app.instance,
        MAKEINTRESOURCEW(IDR_STATUS_FONT_LICENSE), RT_RCDATA);
    if (!resource)
        return;
    const DWORD size = SizeofResource(g_app.instance, resource);
    const HGLOBAL loaded = LoadResource(g_app.instance, resource);
    const char* bytes = loaded ? static_cast<const char*>(LockResource(loaded)) : nullptr;
    if (!bytes || !size)
        return;
    // The upstream notice is ASCII. RCDATA need not be null-terminated.
    const std::string notice(bytes, size);
    MessageBoxA(g_app.window, notice.c_str(), "Go Mono - License", MB_OK);
}

bool HandleStatusZoomWheel(WPARAM wParam, LPARAM lParam)
{
    // The wheel may be delivered to a focused sibling instead of the hovered
    // EDIT. Only consume Ctrl+wheel over the actual, unobscured status control.
    const POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
    if (!(GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) || !g_app.status ||
        !IsWindowEnabled(g_app.window) || WindowFromPoint(point) != g_app.status) {
        g_app.statusWheelRemainder = 0;
        return false;
    }

    g_app.statusWheelRemainder += GET_WHEEL_DELTA_WPARAM(wParam);
    const int steps = g_app.statusWheelRemainder / WHEEL_DELTA;
    g_app.statusWheelRemainder %= WHEEL_DELTA;
    if (steps) {
        int percent = g_app.statusZoomPercent + steps * kStatusZoomStep;
        if (percent < kMinStatusZoom)
            percent = kMinStatusZoom;
        if (percent > kMaxStatusZoom)
            percent = kMaxStatusZoom;
        SetStatusZoom(percent);
    }
    if (g_app.statusZoomPercent == kMinStatusZoom && g_app.statusWheelRemainder < 0)
        g_app.statusWheelRemainder = 0;
    if (g_app.statusZoomPercent == kMaxStatusZoom && g_app.statusWheelRemainder > 0)
        g_app.statusWheelRemainder = 0;
    return true;
}

void ApplyStatusZoomSelection()
{
    if (!g_app.statusZoom)
        return;
    const LRESULT selected = SendMessageW(g_app.statusZoom, CB_GETCURSEL, 0, 0);
    if (selected < 0 || selected >= kStatusZoomCount)
        return;

    g_app.statusWheelRemainder = 0;
    SetStatusZoom(kMinStatusZoom + static_cast<int>(selected) * kStatusZoomStep);
    // If font creation failed, reflect the still-active zoom instead.
    SendMessageW(g_app.statusZoom, CB_SETCURSEL,
        (g_app.statusZoomPercent - kMinStatusZoom) / kStatusZoomStep, 0);
}

LRESULT CALLBACK StatusEditProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (statusUpdating)
        return CallStatusEdit(window, message, wParam, lParam);

    // Resizing changes wrapped row numbers. Preserve the reader's
    // character anchor across the native EDIT's layout change.
    if (message == WM_SIZE && LOWORD(lParam) && HIWORD(lParam)) {
        StatusUpdateScope updating;
        const bool follow = g_app.statusFollowEnabled;
        const StatusViewport view = follow ? StatusViewport{} : CaptureStatusViewport(window);
        const LRESULT result = CallStatusEdit(window, message, wParam, lParam);
        if (follow)
            ScrollStatusTail();
        else
            RestoreStatusViewport(window, view);
        return result;
    }

    if (message == WM_KEYDOWN) {
        const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (control && wParam == 'A') {
            SetStatusFollow(false);
            SendMessageW(window, EM_SETSEL, 0, static_cast<LPARAM>(-1));
            return 0;
        }
        if (control && !shift && wParam == VK_END) {
            SetStatusFollow(true);
            return 0;
        }
        switch (wParam) {
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
        case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
            SetStatusFollow(false);
            break;
        }
    }

    bool resumeAtBottom = false;
    switch (message) {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_CONTEXTMENU:
    case WM_MOUSEHWHEEL:
    case WM_HSCROLL:
        SetStatusFollow(false);
        break;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        // Native scrollbar tracking can pump timer messages before the
        // original procedure returns. Pause before entering that loop.
        if (wParam == HTVSCROLL || wParam == HTHSCROLL)
            SetStatusFollow(false);
        break;
    case WM_MOUSEWHEEL:
        if (!(GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL)) {
            SetStatusFollow(false);
            resumeAtBottom = GET_WHEEL_DELTA_WPARAM(wParam) < 0;
        }
        break;
    case WM_VSCROLL:
        if (LOWORD(wParam) != SB_ENDSCROLL)
            SetStatusFollow(false);
        // Never resume in the middle of a thumb drag.
        switch (LOWORD(wParam)) {
        case SB_LINEDOWN: case SB_PAGEDOWN: case SB_BOTTOM: case SB_THUMBPOSITION:
            resumeAtBottom = true;
            break;
        }
        break;
    }

    const LRESULT result = CallStatusEdit(window, message, wParam, lParam);
    if (resumeAtBottom && !g_app.statusFollowEnabled &&
        StatusAtBottom(window) && !StatusHasSelection(window))
        SetStatusFollow(true);
    return result;
}

void RecreateStatusControl(bool wordWrap)
{
    if (!g_app.window)
        return;

    StatusUpdateScope updating;
    wchar_t* savedText = nullptr;
    int savedLength = 0;
    StatusViewport savedView{};
    const bool follow = g_app.statusFollowEnabled;

    if (g_app.status) {
        savedLength = GetWindowTextLengthW(g_app.status);
        if (savedLength > 0) {
            const SIZE_T bytes = (static_cast<SIZE_T>(savedLength) + 1) * sizeof(wchar_t);
            savedText = static_cast<wchar_t*>(HeapAlloc(GetProcessHeap(), 0, bytes));
            if (savedText)
                GetWindowTextW(g_app.status, savedText, savedLength + 1);
        }

        if (!follow)
            savedView = CaptureStatusViewport(g_app.status);

        if (g_app.statusOriginalProc) {
            SetWindowLongPtrW(g_app.status, GWLP_WNDPROC,
                reinterpret_cast<LONG_PTR>(g_app.statusOriginalProc));
            g_app.statusOriginalProc = nullptr;
        }
        DestroyWindow(g_app.status);
        g_app.status = nullptr;
    }

    DWORD style = WS_CHILD | ES_MULTILINE | ES_AUTOVSCROLL |
        ES_READONLY | ES_NOHIDESEL | WS_VSCROLL;
    if (!g_app.fgInputsVisible) style |= WS_VISIBLE;
    if (!wordWrap)
        style |= WS_HSCROLL | ES_AUTOHSCROLL;

    g_app.status = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        style, 0, 0, 0, 0, g_app.window, reinterpret_cast<HMENU>(IDC_STATUS), g_app.instance, nullptr);
    if (!g_app.status) {
        if (savedText)
            HeapFree(GetProcessHeap(), 0, savedText);
        return;
    }

    SetChildFont(g_app.status, g_app.statusZoomFont ? g_app.statusZoomFont : DefaultStatusFont());
    SendMessageW(g_app.status, EM_SETLIMITTEXT, kStatusTextLimit, 0);
    g_app.statusOriginalProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_app.status, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&StatusEditProc)));

    // Give the recreated EDIT its real client dimensions before restoring
    // the text and resolving a character anchor to its new wrapped line.
    RECT client{};
    GetClientRect(g_app.window, &client);
    LayoutControls(client.right - client.left, client.bottom - client.top);
    if (savedText) {
        SetWindowTextW(g_app.status, savedText);
        HeapFree(GetProcessHeap(), 0, savedText);
        if (follow)
            ScrollStatusTail();
        else
            RestoreStatusViewport(g_app.status, savedView);
    }
}

} // namespace ReflexProbeController
