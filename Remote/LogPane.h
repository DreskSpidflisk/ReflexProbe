#pragma once

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Scrollbar.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Text_Display.H>
#include <algorithm>
#include <string>
#include <vector>

namespace Rpr {

// FLTK draws and selects the original UTF-8 text. Keep its visual row
// positions exact instead of using its approximate wrapped-line counter
// for long buffers. An explicit pixel wrap margin also prevents a full
// history remeasure on every redraw.
class LogDisplay : public Fl_Text_Display {
public:
    using ZoomCallback = void (*)(void*, int);
    using FollowCallback = void (*)(void*, bool);

    LogDisplay(int X, int Y, int W, int H, int fontSize,
        ZoomCallback zoom, FollowCallback follow, void* context)
        : Fl_Text_Display(X, Y, W, H), zoom_(zoom), followChanged_(follow), context_(context)
    {
        buffer_.canUndo(0);
        buffer(buffer_);
        textfont(FL_COURIER);
        textsize(fontSize);
        // The log owns all text mutations (append, prefix eviction, clear).
        // FLTK's ordinary modify callback guesses wrap counts and even
        // recalculates them on selection-only changes. Keep native drawing,
        // navigation and selection, but supply exact line starts ourselves.
        buffer_.remove_modify_callback(buffer_modified_cb, this);
        buffer_.remove_predelete_callback(buffer_predelete_cb, this);
        buffer_.add_modify_callback(SelectionChanged, this);
        mVScrollBar->callback(VerticalScroll, this);
        EnsureIndex();
        ApplyViewport();
    }

    ~LogDisplay() override
    {
        buffer_.remove_modify_callback(SelectionChanged, this);
        // The native callbacks were removed above. Disassociate before our
        // member buffer is destroyed and the base destructor runs.
        mBuffer = nullptr;
    }

    void Append(const std::string& text)
    {
        if (text.empty()) return;
        CaptureScrollRequest();
        EnsureIndex();

        // Poll supplies bounded batches, much smaller than HistoryLimit.
        const int bytes = static_cast<int>(text.size());
        const int length = buffer_.length();
        if (length > HistoryLimit - bytes) {
            int cut = std::min(length, std::max(TrimBytes, length - (HistoryLimit - bytes)));
            while (cut < length && (static_cast<unsigned char>(buffer_.byte_at(cut)) & 0xc0) == 0x80)
                ++cut;
            const int lineEnd = buffer_.line_end(cut);
            cut = lineEnd < length ? lineEnd + 1 : cut;
            const bool completeLine = cut == length || buffer_.byte_at(cut - 1) == '\n';
            buffer_.remove(0, cut);
            // Preserve the first visible byte, cursor and selection drag
            // anchor as long as their text survives the eviction.
            anchor_ = std::max(0, anchor_ - cut);
            mCursorPos = std::max(0, mCursorPos - cut);
            dragPos = std::max(0, dragPos - cut);
            if (completeLine) {
                rows_.erase(rows_.begin(), std::lower_bound(rows_.begin(), rows_.end(), cut));
                for (auto& row : rows_) row -= cut;
                if (rows_.empty()) rows_.push_back(0);
            } else {
                rows_.clear();
                IndexFrom(0);
            }
        }
        // Only the last unfinished physical line can reflow when new
        // text arrives; finished lines and their visual rows are immutable.
        const int start = buffer_.line_start(buffer_.length());
        buffer_.append(text.c_str(), bytes);
        IndexFrom(start);
        mCursorPreferredXPos = -1;
        ResetDamageRanges();
        ApplyViewport();
        display_needs_recalc();
    }

    void Clear()
    {
        buffer_.text("");
        rows_.assign(1, 0);
        anchor_ = mCursorPos = dragPos = 0;
        mHorizOffset = mHorizOffsetHint = 0;
        display_insert_position_hint = 0;
        mTopLineNumHint = mTopLineNum;
        ResetDamageRanges();
        SetFollow(true);
        ApplyViewport();
    }

    void SetZoom(int size)
    {
        if (size == textsize()) return;
        CaptureScrollRequest();
        textsize(size);
        if (wrap_) indexDirty_ = true;
        display_needs_recalc();
    }

    void SetWrap(bool enabled)
    {
        if (wrap_ == enabled) return;
        CaptureScrollRequest();
        wrap_ = enabled;
        indexDirty_ = true;
        display_needs_recalc();
    }

    void SetFollow(bool follow)
    {
        CaptureScrollRequest();
        if (follow) {
            buffer_.unselect();
            display_insert_position_hint = 0;
        }
        ChangeFollow(follow);
        display_needs_recalc();
    }

    int handle(int event) override
    {
        if (event == FL_MOUSEWHEEL && (Fl::event_state() & FL_CTRL)) {
            const int delta = Fl::event_dy();
            if (delta) zoom_(context_, delta < 0 ? 1 : -1);
            return 1;
        }
        if (event == FL_KEYBOARD && (Fl::event_state() & FL_CTRL) &&
            Fl::event_key() == FL_End) {
            SetFollow(true);
            return 1;
        }
        // Let native scrollbar callbacks distinguish navigation from
        // selection. Clicking/dragging in the text always pauses follow.
        if ((event == FL_PUSH &&
                (Fl::event_button() == FL_LEFT_MOUSE || Fl::event_button() == FL_RIGHT_MOUSE) &&
                Fl::event_inside(text_area.x, text_area.y, text_area.w, text_area.h)) ||
            (event == FL_KEYBOARD && (Fl::event_state() & (FL_CTRL | FL_COMMAND)) &&
                Fl::event_key() == 'a'))
            ChangeFollow(false);
        return Fl_Text_Display::handle(event);
    }

    void recalc_display() override
    {
        CaptureScrollRequest();
        EnsureIndex();
        ApplyViewport();

        // Native recalculation still owns geometry. A read-only log never
        // needs to jump to an old insertion cursor (e.g. after Copy);
        // selection autoscroll uses the separate scroll request above.
        // The fixed margin prevents FLTK's approximate all-buffer count.
        display_insert_position_hint = 0;
        Fl_Text_Display::recalc_display();
        ApplyViewport();
        mVScrollBar->value(mTopLineNum, VisibleRows(), 1, RowCount());
        update_h_scrollbar();
    }

private:
    static constexpr int HistoryLimit = 2 * 1024 * 1024;
    static constexpr int TrimBytes = HistoryLimit / 4;
    Fl_Text_Buffer buffer_;
    std::vector<int> rows_{0};
    // Byte position of the paused viewport, not a line-number hint that
    // changes meaning after old text is trimmed or the window reflows.
    int anchor_ = 0;
    bool wrap_ = true, indexDirty_ = true, follow_ = true;
    ZoomCallback zoom_;
    FollowCallback followChanged_;
    void* context_;

    int RowCount() const { return static_cast<int>(rows_.size()); }
    int VisibleRows() const { return std::max(1, mNVisibleLines); }
    int BottomRow() const { return std::max(1, RowCount() - VisibleRows() + 1); }

    int RowAt(int byte) const
    {
        return static_cast<int>(std::upper_bound(rows_.begin(), rows_.end(), byte) - rows_.begin());
    }

    void ChangeFollow(bool follow)
    {
        if (follow_ == follow) return;
        follow_ = follow;
        followChanged_(context_, follow);
    }

    void CaptureScrollRequest()
    {
        // The native selection drag timer uses scroll() (a deferred hint),
        // not the vertical scrollbar callback. Consume it before a trim
        // or reflow so it cannot refer to a different part of history.
        if (mTopLineNumHint != mTopLineNum) {
            anchor_ = rows_[std::clamp(mTopLineNumHint, 1, BottomRow()) - 1];
            mTopLineNumHint = mTopLineNum;
        }
    }

    void ResetDamageRanges()
    {
        damage_range1_start = damage_range1_end = -1;
        damage_range2_start = damage_range2_end = -1;
    }

    void EnsureIndex()
    {
        // The pinned FLTK 1.4 display has three-pixel left/right margins.
        // Reserve the vertical scrollbar even when the log is very short
        // so its appearance cannot change the wrap geometry.
        const int margin = wrap_ ? std::max(1, w() - Fl::box_dw(box()) -
            scrollbar_width() - 7) : 0;
        if (!indexDirty_ && mWrapMarginPix == margin && mContinuousWrap == int(wrap_)) return;
        mContinuousWrap = wrap_;
        mWrapMarginPix = margin;
        rows_.clear();
        IndexFrom(0);
        indexDirty_ = false;
        ResetDamageRanges();
    }

    void IndexFrom(int start)
    {
        rows_.erase(std::lower_bound(rows_.begin(), rows_.end(), start), rows_.end());
        rows_.push_back(start);
        const int length = buffer_.length();
        for (int pos = start; pos < length;) {
            int end = 0, next = 0;
            // Same native wrap measurement used to draw each visual row,
            // but never the approximate large-buffer count_lines().
            find_line_end(pos, true, &end, &next);
            if (next <= pos) next = buffer_.next_char(pos);
            next = std::min(next, length);
            if (next == length && buffer_.byte_at(length - 1) != '\n') break;
            rows_.push_back(next);
            pos = next;
        }
    }

    void ApplyViewport()
    {
        mNBufferLines = RowCount() - 1;
        mTopLineNum = follow_ ? BottomRow() : std::clamp(RowAt(anchor_), 1, BottomRow());
        mFirstChar = rows_[mTopLineNum - 1];
        anchor_ = mFirstChar;
        for (int i = 0; i < mNVisibleLines; ++i) {
            const int row = mTopLineNum - 1 + i;
            mLineStarts[i] = row < RowCount() ? rows_[row] : -1;
        }
        calc_last_char();
        mTopLineNumHint = mTopLineNum;
    }

    static void VerticalScroll(Fl_Widget* widget, void* data)
    {
        auto& self = *static_cast<LogDisplay*>(data);
        const int row = std::clamp(static_cast<Fl_Scrollbar*>(widget)->value(), 1, self.BottomRow());
        self.anchor_ = self.rows_[row - 1];
        self.ChangeFollow(row == self.BottomRow() && !self.buffer_.selected());
        self.ApplyViewport();
        self.display_needs_recalc();
    }

    static void SelectionChanged(int pos, int inserted, int deleted, int restyled,
        const char*, void* data)
    {
        auto& self = *static_cast<LogDisplay*>(data);
        if (!inserted && !deleted && restyled)
            self.redisplay_range(pos, std::min(self.buffer_.length(), pos + restyled));
    }
};

// One display history for the client process, independent of connection,
// permission, capture mode and page visibility. No undo or disk history.
class LogPane : public Fl_Group {
public:
    LogPane(int X, int Y, int W, int H)
        : Fl_Group(X, Y, W, H, "Log")
    {
        box(FL_FLAT_BOX);
        color(FL_BACKGROUND_COLOR);
        begin();
        zoom_ = new Fl_Choice(X, Y, 76, ToolbarHeight);
        for (int percent = MinZoom; percent <= MaxZoom; percent += ZoomStep)
            zoom_->add((std::to_string(percent) + "%").c_str());
        zoom_->value((100 - MinZoom) / ZoomStep);
        zoom_->callback(ZoomChanged, this);
        zoom_->tooltip("Log text size (Ctrl+mouse wheel)");

        clear_ = new Fl_Button(X, Y, 62, ToolbarHeight, "Clear");
        clear_->tooltip("Clear this client's log history only");
        clear_->callback(Clear, this);
        wrap_ = new Fl_Check_Button(X, Y, 1, ToolbarHeight, "Word Wrap");
        wrap_->value(1);
        wrap_->callback(WrapChanged, this);
        follow_ = new Fl_Check_Button(X, Y, 1, ToolbarHeight, "Follow");
        follow_->value(1);
        follow_->callback(FollowChanged, this);
        follow_->tooltip("Follow new text (Ctrl+End). Scroll up or select text to pause.");
        display_ = new LogDisplay(X, Y + ToolbarHeight + Gap, W,
            H - ToolbarHeight - Gap, BaseFontSize, WheelZoom, SyncFollow, this);
        end();
        resizable(nullptr);
        resize(X, Y, W, H);
    }

    void resize(int X, int Y, int W, int H) override
    {
        Fl_Widget::resize(X, Y, W, H);
        int nextX = X;
        auto place = [&](Fl_Widget* widget, int width) {
            widget->resize(nextX, Y, width, ToolbarHeight);
            nextX += width + Gap;
        };
        place(zoom_, 76);
        place(clear_, 62);
        place(wrap_, CheckWidth(*wrap_));
        place(follow_, CheckWidth(*follow_));
        display_->resize(X, Y + ToolbarHeight + Gap, W, H - ToolbarHeight - Gap);
        init_sizes();
        redraw();
    }

    void Append(const std::string& text)
    {
        if (text.empty()) return;
        // FLTK uses LF line endings. Preserve all other characters and
        // normalize CRLF even when a frame/poll ends between CR and LF.
        normalized_.clear();
        for (char ch : text) {
            if (pendingCR_ && ch != '\n') normalized_ += '\r';
            pendingCR_ = ch == '\r';
            if (!pendingCR_) normalized_ += ch;
        }
        display_->Append(normalized_);
    }

    void EndSession()
    {
        // A literal trailing CR must not join text from the next peer.
        if (pendingCR_) display_->Append("\r");
        pendingCR_ = false;
    }

private:
    static constexpr int ToolbarHeight = 26, Gap = 8;
    static constexpr int BaseFontSize = 13, MinZoom = 70, MaxZoom = 200, ZoomStep = 10;
    LogDisplay* display_ = nullptr;
    Fl_Choice* zoom_ = nullptr;
    Fl_Button* clear_ = nullptr;
    Fl_Check_Button* wrap_ = nullptr;
    Fl_Check_Button* follow_ = nullptr;
    std::string normalized_;
    bool pendingCR_ = false;

    // Fl_Check_Button (via Fl_Light_Button) uses a label-size indicator
    // followed by the caption. Measure the actual font instead of leaving
    // a fixed, mostly empty rectangle between adjacent controls.
    static int CheckWidth(const Fl_Check_Button& button)
    {
        int width = 0, height = 0;
        button.measure_label(width, height);
        return width + std::min<int>(button.labelsize(), 25) +
            2 * Fl::box_dx(button.box()) + 6;
    }

    void SetZoom(int index)
    {
        index = std::clamp(index, 0, (MaxZoom - MinZoom) / ZoomStep);
        const int size = (BaseFontSize * (MinZoom + index * ZoomStep) + 50) / 100;
        zoom_->value(index);
        display_->SetZoom(size);
    }

    static void ZoomChanged(Fl_Widget*, void* data)
    {
        auto& self = *static_cast<LogPane*>(data);
        self.SetZoom(self.zoom_->value());
    }

    static void WheelZoom(void* data, int step)
    {
        auto& self = *static_cast<LogPane*>(data);
        self.SetZoom(self.zoom_->value() + step);
    }

    static void WrapChanged(Fl_Widget*, void* data)
    {
        auto& self = *static_cast<LogPane*>(data);
        self.display_->SetWrap(self.wrap_->value() != 0);
    }

    static void FollowChanged(Fl_Widget*, void* data)
    {
        auto& self = *static_cast<LogPane*>(data);
        self.display_->SetFollow(self.follow_->value() != 0);
    }

    static void SyncFollow(void* data, bool follow)
    {
        static_cast<LogPane*>(data)->follow_->value(follow);
    }

    static void Clear(Fl_Widget*, void* data)
    {
        auto& self = *static_cast<LogPane*>(data);
        self.pendingCR_ = false;
        self.display_->Clear();
    }
};

} // namespace Rpr
