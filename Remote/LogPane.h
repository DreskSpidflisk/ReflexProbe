#pragma once

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Text_Display.H>
#include <algorithm>
#include <limits>
#include <string>

namespace Rpr {

// Native read-only text view. Follow new text only while the reader is
// already at the end and is not selecting text or manipulating a scrollbar.
class LogDisplay : public Fl_Text_Display {
public:
    using ZoomCallback = void (*)(void*, int);

    LogDisplay(int X, int Y, int W, int H, ZoomCallback zoom, void* context)
        : Fl_Text_Display(X, Y, W, H), zoom_(zoom), context_(context) {}

    bool FollowingTail() const
    {
        if (held_ || buffer()->selected()) return false;
        if (!buffer()->length()) return true;
        // FLTK schedules scroll requests for the next draw. In particular,
        // a hidden tab can have a pending tail scroll across many appends.
        if (mTopLineNumHint != mTopLineNum)
            return mTopLineNumHint >= std::max(1, mNBufferLines + 2 - mNVisibleLines);
        const int end = buffer()->length();
        return mLastChar >= end - (buffer()->byte_at(end - 1) == '\n' ? 1 : 0);
    }

    void ScrollTail() { scroll((std::numeric_limits<int>::max)(), scroll_col()); }

    int handle(int event) override
    {
        if (event == FL_MOUSEWHEEL && (Fl::event_state() & FL_CTRL)) {
            const int delta = Fl::event_dy();
            if (delta) zoom_(context_, delta < 0 ? 1 : -1);
            return 1;
        }
        if (event == FL_PUSH && Fl::event_button() == FL_LEFT_MOUSE) held_ = true;
        if (event == FL_RELEASE || event == FL_HIDE || event == FL_UNFOCUS) held_ = false;
        return Fl_Text_Display::handle(event);
    }

private:
    ZoomCallback zoom_;
    void* context_;
    bool held_ = false;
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
        wrap_ = new Fl_Check_Button(X, Y, 108, ToolbarHeight, "Word Wrap");
        wrap_->value(1);
        wrap_->callback(WrapChanged, this);
        display_ = new LogDisplay(X, Y + ToolbarHeight + Gap, W,
            H - ToolbarHeight - Gap, WheelZoom, this);
        buffer_.canUndo(0);
        display_->buffer(buffer_);
        display_->textfont(FL_COURIER);
        display_->textsize(BaseFontSize);
        display_->wrap_mode(Fl_Text_Display::WRAP_AT_BOUNDS, 0);
        end();
        resizable(nullptr);
        resize(X, Y, W, H);
    }

    ~LogPane() override
    {
        // Fl_Group owns the display and destroys it after our members.
        display_->buffer(nullptr);
    }

    void resize(int X, int Y, int W, int H) override
    {
        const bool follow = display_->FollowingTail();
        Fl_Widget::resize(X, Y, W, H);
        zoom_->resize(X, Y, 76, ToolbarHeight);
        clear_->resize(X + 76 + Gap, Y, 62, ToolbarHeight);
        wrap_->resize(X + 76 + Gap + 62 + Gap, Y, 108, ToolbarHeight);
        display_->resize(X, Y + ToolbarHeight + Gap, W, H - ToolbarHeight - Gap);
        if (follow) display_->ScrollTail();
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
        AppendDisplay(normalized_);
    }

    void EndSession()
    {
        // A literal trailing CR must not join text from the next peer.
        if (pendingCR_) AppendDisplay("\r");
        pendingCR_ = false;
    }

private:
    static constexpr int ToolbarHeight = 26, Gap = 8;
    static constexpr int BaseFontSize = 13, MinZoom = 70, MaxZoom = 200, ZoomStep = 10;
    // FLTK's wrapped display can remeasure the entire buffer during a
    // redraw. Bound both memory and that work, trimming in coarse chunks.
    static constexpr int HistoryLimit = 2 * 1024 * 1024;
    static constexpr int TrimBytes = HistoryLimit / 4;

    Fl_Text_Buffer buffer_;
    LogDisplay* display_ = nullptr;
    Fl_Choice* zoom_ = nullptr;
    Fl_Button* clear_ = nullptr;
    Fl_Check_Button* wrap_ = nullptr;
    std::string normalized_;
    bool pendingCR_ = false;

    void AppendDisplay(const std::string& text)
    {
        if (text.empty()) return;
        const bool follow = display_->FollowingTail();
        // Connection::Poll supplies bounded batches, much smaller than
        // HistoryLimit. Remove oldest text first; never split UTF-8.
        const int bytes = static_cast<int>(text.size());
        const int length = buffer_.length();
        if (length > HistoryLimit - bytes) {
            int cut = std::min(length, std::max(TrimBytes, length - (HistoryLimit - bytes)));
            while (cut < length && (static_cast<unsigned char>(buffer_.byte_at(cut)) & 0xc0) == 0x80)
                ++cut;
            // Prefer the next complete line, unless a single long line
            // would cause us to discard the entire remaining history.
            const int lineEnd = buffer_.line_end(cut);
            buffer_.remove(0, lineEnd < length ? lineEnd + 1 : cut);
        }
        buffer_.append(text.c_str(), bytes);
        if (follow) display_->ScrollTail();
    }

    void SetZoom(int index)
    {
        index = std::clamp(index, 0, (MaxZoom - MinZoom) / ZoomStep);
        const int size = (BaseFontSize * (MinZoom + index * ZoomStep) + 50) / 100;
        zoom_->value(index);
        const bool follow = display_->FollowingTail();
        display_->textsize(size);
        display_->display_needs_recalc();
        if (follow) display_->ScrollTail();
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
        const bool follow = self.display_->FollowingTail();
        self.display_->wrap_mode(self.wrap_->value() ? Fl_Text_Display::WRAP_AT_BOUNDS :
            Fl_Text_Display::WRAP_NONE, 0);
        if (follow) self.display_->ScrollTail();
    }

    static void Clear(Fl_Widget*, void* data)
    {
        auto& self = *static_cast<LogPane*>(data);
        self.pendingCR_ = false;
        self.buffer_.text("");
        self.display_->scroll(1, 0);
    }
};

} // namespace Rpr
