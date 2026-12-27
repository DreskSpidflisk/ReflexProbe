#include "Connection.h"
#include "LogPane.h"
#include "FgInputsPane.h"
#include "RecentRows.h"
#include "Presentation.h"
#include "SettingView.h"
#include "../Common/ControlDescriptions.h"
#include "../Common/Version.h"
#include "../Common/WrappedFunctions.h"
#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Tabs.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Text_Display.H>
#include <FL/fl_draw.H>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
namespace Ui = ReflexProbeUi;
namespace Wire = ReflexProbeRemoteProtocol;
namespace Presentation = Rpr::Presentation;
constexpr const char* Acquisition[] = {"Idle", "Watching", "Active"};
constexpr int Margin = 12, ColumnGap = 8, ContentTop = 44;
constexpr int SettingFontSize = 13, OperationalFontSize = 14;
constexpr int PanelHeader = 22, PanelMinimum = 56;
constexpr int SettingInset = 6, ChoiceWidth = 142;
constexpr int ActionGap = 6;
int ForceApplyWidth() {
    fl_font(FL_HELVETICA, SettingFontSize);
    return std::max(90, static_cast<int>(std::ceil(fl_width(Ui::ForceApply.text))) + 20);
}
int SettingRowHeight() { return std::max(24, fl_height(FL_HELVETICA, SettingFontSize) + 8); }
constexpr int SplitterHeight = 6, ConfigurationHeader = 24;
constexpr int TabHeight = 26, TabInset = 4;
constexpr int TabOverhead = TabHeight + TabInset;
constexpr int MinimumWindowWidth = 740, MinimumWindowHeight = 430 + TabOverhead;
constexpr int OperationalMinimum = 100;
constexpr int LeftMinimum = 3 * PanelMinimum + 2 * ColumnGap;
static_assert(Ui::GroupCount == 4);

struct InitialSize {
    int width;
    int height;
    int minimumWidth;
    int operationalHeight;
    int operationalCeiling;
    std::array<int, Ui::GroupCount> panelHeights;
};

InitialSize MeasureInitialSize()
{
    int x = 0, y = 0, workWidth = 0, workHeight = 0;
    Fl::screen_work_area(x, y, workWidth, workHeight);
    const int rowHeight = SettingRowHeight();
    double widest = 0;
    for (const auto& group : Ui::Groups) {
        for (size_t i = 0; i < group.count; ++i) {
            const auto field = group.fields[i];
            if (!Presentation::DisplayField(field) || Ui::Kind(field) == Ui::ControlKind::Action) continue;
            const auto caption = Presentation::RowName(field) + "  [unavailable]";
            fl_font(FL_HELVETICA_BOLD, SettingFontSize);
            const int editorWidth = Ui::Kind(field) == Ui::ControlKind::Checkbox
                ? 24 : ChoiceWidth + 8;
            widest = std::max(widest, fl_width(caption.c_str()) + editorWidth);
        }
    }
    const int columnWidth = static_cast<int>(std::ceil(widest)) +
        Fl::scrollbar_size() + 2 * SettingInset;
    const int opLineHeight = fl_height(FL_HELVETICA, OperationalFontSize);
    const int operationalHeight = std::max(OperationalMinimum, 50 + 3 * opLineHeight + 12);
    const int operationalCeiling = std::max(operationalHeight, 50 + 6 * opLineHeight + 12);
    std::array<int, Ui::GroupCount> heights{};
    for (size_t i = 0; i < heights.size(); ++i)
        heights[i] = PanelHeader + static_cast<int>(Presentation::RowCount(i)) * rowHeight + 2 * SettingInset + 4;
    const int leftHeight = heights[0] + heights[1] + heights[2] + 2 * ColumnGap;
    const int desiredWidth = std::max(880, 2 * (Margin + TabInset) + ColumnGap + 2 * columnWidth);
    const int desiredHeight = ContentTop + operationalHeight + SplitterHeight +
        TabOverhead + ConfigurationHeader + std::max(leftHeight, heights[3]) + Margin;
    const int actionWidth = ForceApplyWidth();
    fl_font(FL_HELVETICA_BOLD, SettingFontSize);
    int actionHeaderWidth = 0;
    for (const auto& group : Ui::Groups) {
        if (Presentation::HeadingAction(group) == Ui::Field::Count) continue;
        const int headingWidth = static_cast<int>(std::ceil(fl_width(
            (Presentation::RowName(Presentation::HeadingField(group)) + "  [unavailable]").c_str())));
        actionHeaderWidth = std::max(actionHeaderWidth, headingWidth + 24 + ActionGap + actionWidth);
    }
    const int minimumWidth = std::max(MinimumWindowWidth,
        2 * (Margin + TabInset) + ColumnGap + 2 * actionHeaderWidth);
    return {std::max(minimumWidth, std::min(desiredWidth, workWidth - 40)),
        std::min(std::max(MinimumWindowHeight, desiredHeight),
            std::max(MinimumWindowHeight, workHeight - 64)),
        minimumWidth, operationalHeight, operationalCeiling, heights};
}

// Inventory menu is read-only. FLTK runs a nested event loop while a
// popup is open; defer menu storage replacement until it closes.
class InventoryButton : public Fl_Menu_Button {
public:
    InventoryButton(int X, int Y, int W, int H)
        : Fl_Menu_Button(X, Y, W, H, "0 Functions Wrapped")
    {
        Update(0);
    }
    void Update(uint32_t bits)
    {
        requested_ = bits;
        if (!handling_) Apply();
    }
    int handle(int event) override
    {
        ++handling_;
        const int result = Fl_Menu_Button::handle(event);
        if (!--handling_) Apply();
        return result;
    }
private:
    uint32_t requested_ = 0, displayed_ = 0;
    unsigned handling_ = 0;
    bool initialized_ = false;
    void Apply()
    {
        if (initialized_ && requested_ == displayed_) return;
        initialized_ = true;
        displayed_ = requested_;
        clear();
        unsigned count = 0;
        for (unsigned i = 0; i < 32; ++i) {
            if (!(displayed_ & (uint32_t{1} << i))) continue;
            ++count;
            const std::string name = i < ReflexProbeProtocol::WrappedFunctionCount ?
                ReflexProbeProtocol::kWrappedFunctionNamesUtf8[i] :
                "Unknown function (bit " + std::to_string(i) + ")";
            add(name.c_str(), 0, nullptr, nullptr, FL_MENU_INACTIVE);
        }
        if (!count) add("No Functions Wrapped", 0, nullptr, nullptr, FL_MENU_INACTIVE);
        const std::string caption = std::to_string(count) + " Functions Wrapped";
        copy_label(caption.c_str());
        redraw();
    }
};

// The two operational displays share their height and split the available
// width equally. Their headers/footer remain fixed when the tile moves.
class OperationalPane : public Fl_Group {
public:
    OperationalPane(int X, int Y, int W, int H, Fl_Text_Buffer& left, Fl_Text_Buffer& right)
        : Fl_Group(X, Y, W, H)
    {
        begin();
        heading_ = new Fl_Box(X, Y, W / 2, 22, "Operational state");
        heading_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
        heading_->labelfont(FL_HELVETICA);
        acquisition_ = new Fl_Box(X + W / 2, Y, W - W / 2, 22, "Acquisition: Unknown");
        acquisition_->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
        acquisition_->labelfont(FL_HELVETICA);
        left_ = new Fl_Text_Display(X, Y + 24, W / 2 - 4, H - 50);
        left_->buffer(&left);
        right_ = new Fl_Text_Display(X + W / 2 + 4, Y + 24, W - W / 2 - 4, H - 50);
        right_->buffer(&right);
        for (auto* display : {left_, right_}) {
            display->textfont(FL_HELVETICA);
            display->textsize(OperationalFontSize);
            display->wrap_mode(Fl_Text_Display::WRAP_AT_BOUNDS, 0);
        }
        wrapped_ = new InventoryButton(X, Y + H - 24, 200, 22);
        wrapped_->labelfont(FL_HELVETICA);
        end();
        resizable(nullptr);
    }

    void resize(int X, int Y, int W, int H) override
    {
        Fl_Widget::resize(X, Y, W, H);
        const int half = W / 2;
        heading_->resize(X, Y, half, 22);
        acquisition_->resize(X + half, Y, W - half, 22);
        left_->resize(X, Y + 24, half - 4, H - 50);
        right_->resize(X + half + 4, Y + 24, W - half - 4, H - 50);
        wrapped_->resize(X, Y + H - 24, 200, 22);
        init_sizes();
        redraw();
    }

    void SetStale(bool stale)
    {
        const auto color = stale ? FL_INACTIVE_COLOR : FL_FOREGROUND_COLOR;
        heading_->copy_label(stale ? "Operational state | disconnected" : "Operational state");
        acquisition_->labelcolor(color);
        wrapped_->labelcolor(color);
        for (auto* display : {left_, right_}) {
            display->textcolor(color);
            display->redraw();
        }
        redraw();
    }

    void UpdateLabels(const std::string& acquisition, uint32_t wrappedBits)
    {
        const char* acquisitionLabel = acquisition_->label();
        if (!acquisitionLabel || acquisition != acquisitionLabel)
            acquisition_->copy_label(acquisition.c_str());
        wrapped_->Update(wrappedBits);
    }
private:
    Fl_Box* heading_ = nullptr;
    Fl_Box* acquisition_ = nullptr;
    InventoryButton* wrapped_ = nullptr;
    Fl_Text_Display* left_ = nullptr;
    Fl_Text_Display* right_ = nullptr;
};

// A choice popup may run a nested event loop; a check button has
// transient pressed state between mouse events. Defer snapshot updates
// until either native interaction completes, but check current permission
// again in the callback before transmitting an edit.
template <class Widget, bool TrackPress = false>
class SettingButton : public Widget {
public:
    SettingButton(int X, int Y, int W, int H) : Widget(X, Y, W, H) {}
    bool handling() const { return depth_ != 0 || pressed_; }
    void DeferSync() { deferred_ = true; }
    void OnSettled(void (*callback)(void*), void* data) { settled_ = callback; data_ = data; }
    int handle(int event) override
    {
        ++depth_;
        if constexpr (TrackPress) {
            if (event == FL_PUSH && Fl::event_button() == FL_LEFT_MOUSE) pressed_ = true;
            if (event == FL_RELEASE || event == FL_HIDE || event == FL_DEACTIVATE ||
                event == FL_UNFOCUS) pressed_ = false;
        }
        const int result = Widget::handle(event);
        if constexpr (TrackPress) {
            if (event == FL_PUSH && !result) pressed_ = false;
        }
        --depth_;
        if (!handling() && deferred_) {
            deferred_ = false;
            if (settled_) settled_(data_);
        }
        return result;
    }
private:
    unsigned depth_ = 0;
    bool deferred_ = false, pressed_ = false;
    void (*settled_)(void*) = nullptr;
    void* data_ = nullptr;
};
using SettingChoice = SettingButton<Fl_Choice>;
using SettingCheck = SettingButton<Fl_Check_Button, true>;
using SettingAction = SettingButton<Fl_Button, true>;

// Draft input is not authoritative state. Enter/focus loss submit once;
// Escape cancels. Programmatic value changes never invoke a callback.
class FpsInput : public Fl_Input {
public:
    FpsInput(int X, int Y, int W, int H) : Fl_Input(X, Y, W, H)
    {
        when(FL_WHEN_NEVER);
        maximum_size(static_cast<int>(Wire::kMaxFpsText));
    }
    bool cancelled() const { return cancelled_; }
    void Sync(const std::string& text, bool editable)
    {
        if (editable && dirty_) return;
        dirty_ = false;
        if (text != value()) Fl_Input::value(text.c_str());
    }
    int handle(int event) override
    {
        if (event == FL_KEYDOWN) {
            const int key = Fl::event_key();
            if (key == FL_Escape) {
                if (dirty_) Commit(true);
                return 1;
            }
            if (key == FL_Enter || key == FL_KP_Enter) {
                if (dirty_) Commit(false);
                return 1;
            }
        }
        if (event == FL_UNFOCUS) {
            const int result = Fl_Input::handle(event);
            if (dirty_) Commit(false);
            return result;
        }
        const std::string previous = value();
        const int result = Fl_Input::handle(event);
        if (active_r() && previous != value()) dirty_ = true;
        return result;
    }
private:
    bool dirty_ = false, cancelled_ = false;
    void Commit(bool cancel)
    {
        dirty_ = false;
        cancelled_ = cancel;
        do_callback();
        cancelled_ = false;
    }
};

struct SettingRow {
    Ui::Field field = Ui::Field::Count;
    SettingCheck* check = nullptr;
    SettingAction* action = nullptr;
    SettingChoice* choice = nullptr;
    FpsInput* fps = nullptr;
    Fl_Box* caption = nullptr;
    Rpr::SettingItems items;
    std::string placeholder;
    Fl_Widget* Editor() const
    {
        if (check) return check;
        if (action) return action;
        if (choice) return choice;
        return fps;
    }
    Fl_Widget* Caption() const { return caption ? static_cast<Fl_Widget*>(caption) : Editor(); }
};
using SettingRows = std::array<SettingRow, Ui::FieldCount>;

class SettingsPanel : public Fl_Group {
public:
    SettingsPanel(int X, int Y, int W, int H, const Ui::Group& group, SettingRows& rows)
        : Fl_Group(X, Y, W, H), group_(group), rows_(rows)
    {
        begin();
        const auto headingField = Presentation::HeadingField(group_);
        if (headingField != Ui::Field::Count) {
            heading_ = CreateRow(headingField, X, Y, color()).Editor();
            const auto actionField = Presentation::HeadingAction(group_);
            if (actionField != Ui::Field::Count)
                action_ = CreateRow(actionField, X, Y, color()).action;
        } else {
            auto* title = new Fl_Box(X, Y, W, PanelHeader, group.title);
            title->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
            title->labelfont(FL_HELVETICA);
            heading_ = title;
        }
        scroll_ = new Fl_Scroll(X, Y + PanelHeader, W, H - PanelHeader);
        scroll_->type(Fl_Scroll::VERTICAL);
        scroll_->box(FL_DOWN_BOX);
        scroll_->begin();
        for (size_t i = 0; i < group_.count; ++i) {
            const auto field = group_.fields[i];
            if (field == Ui::Field::CountSleep) {
                sleepFrame_ = new Fl_Box(X, Y, 1, 1);
                sleepFrame_->box(FL_ENGRAVED_FRAME);
                CreateRow(field, X, Y, scroll_->color());
                CreateRow(Ui::Field::SuppressSleep, X, Y, scroll_->color());
                sleepLabel_ = new Fl_Box(X, Y, 1, 1, Ui::ReflexSleepCalls.text);
                sleepLabel_->labelsize(SettingFontSize);
                sleepLabel_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
            } else if (Presentation::PanelRow(group_, field))
                CreateRow(field, X, Y, scroll_->color());
        }
        scroll_->end();
        end();
        resizable(nullptr);
        resize(X, Y, W, H);
    }

    void resize(int X, int Y, int W, int H) override
    {
        const int previousY = scroll_->yposition();
        scroll_->scroll_to(0, 0);
        Fl_Widget::resize(X, Y, W, H);
        if (action_) {
            const int width = ForceApplyWidth();
            heading_->resize(X, Y, W - width - ActionGap, PanelHeader);
            action_->resize(X + W - width, Y + 1, width, PanelHeader - 2);
        } else {
            heading_->resize(X, Y, W, PanelHeader);
        }
        scroll_->resize(X, Y + PanelHeader, W, H - PanelHeader);
        const int rowHeight = SettingRowHeight();
        const int left = X + SettingInset;
        const int width = std::max(1, W - 2 * SettingInset - Fl::scrollbar_size());
        const int editorWidth = std::min(ChoiceWidth, std::max(1, width / 2));
        int top = Y + PanelHeader + SettingInset;
        for (size_t i = 0; i < group_.count; ++i) {
            const auto field = group_.fields[i];
            if (!Presentation::PanelRow(group_, field)) continue;
            auto& row = rows_[Ui::Index(field)];
            if (field == Ui::Field::CountSleep) {
                fl_font(FL_HELVETICA_BOLD, SettingFontSize);
                const int countWidth = static_cast<int>(std::ceil(fl_width(Ui::Count.text))) + 22;
                const int suppressWidth = static_cast<int>(std::ceil(fl_width(Ui::Suppress.text))) + 22;
                const int boxWidth = countWidth + suppressWidth + 8;
                sleepFrame_->resize(left, top, boxWidth, rowHeight);
                row.check->resize(left + 4, top + 2, countWidth, rowHeight - 4);
                rows_[Ui::Index(Ui::Field::SuppressSleep)].check->resize(
                    left + 4 + countWidth, top + 2, suppressWidth, rowHeight - 4);
                sleepLabel_->resize(left + boxWidth + 4, top, std::max(1, width - boxWidth - 4), rowHeight);
            } else if (row.check) {
                row.check->resize(left, top, width, rowHeight);
            } else {
                row.caption->resize(left, top, std::max(1, width - editorWidth - 6), rowHeight);
                row.Editor()->resize(left + width - editorWidth, top + 1, editorWidth, rowHeight - 2);
            }
            top += rowHeight;
        }
        scroll_->init_sizes();
        const int maxScroll = std::max(0, top - (Y + H) + SettingInset + 4);
        scroll_->scroll_to(0, std::clamp(previousY, 0, maxScroll));
        init_sizes();
        redraw();
    }
private:
    const Ui::Group& group_;
    SettingRows& rows_;
    Fl_Widget* heading_ = nullptr;
    SettingAction* action_ = nullptr;
    Fl_Scroll* scroll_ = nullptr;
    Fl_Box* sleepFrame_ = nullptr;
    Fl_Box* sleepLabel_ = nullptr;

    SettingRow& CreateRow(Ui::Field field, int X, int Y, Fl_Color background)
    {
        auto& row = rows_[Ui::Index(field)];
        row.field = field;
        if (Ui::Kind(field) == Ui::ControlKind::Action) {
            row.action = new SettingAction(X, Y, 1, 1);
            row.action->copy_label(Ui::Describe(field).caption.text);
            row.action->labelsize(SettingFontSize);
            row.action->deactivate();
            return row;
        }
        if (Ui::Kind(field) == Ui::ControlKind::Checkbox) {
            row.check = new SettingCheck(X, Y, 1, 1);
        } else {
            row.caption = new Fl_Box(X, Y, 1, 1);
            if (field == Ui::Field::Fps) {
                row.fps = new FpsInput(X, Y, 1, 1);
                row.fps->textsize(SettingFontSize);
            } else {
                row.choice = new SettingChoice(X, Y, 1, 1);
                row.choice->textsize(SettingFontSize);
            }
        }
        // Paint the matching background on every draw so changing
        // availability and captions cannot leave old text behind.
        row.Caption()->box(FL_FLAT_BOX);
        row.Caption()->color(background);
        row.Caption()->copy_label(field == Ui::Field::CountSleep ? Ui::Count.text :
            field == Ui::Field::SuppressSleep ? Ui::Suppress.text : Presentation::RowName(field).c_str());
        row.Caption()->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
        row.Caption()->labelsize(SettingFontSize);
        row.Editor()->deactivate();
        return row;
    }
};

// Only this horizontal bar initiates a resize. No implicit tile edges,
// no diagonal intersections and no dependency on Fl_Tile damage tracking.
class Splitter : public Fl_Box {
public:
    Splitter(int X, int Y, int W, int H) : Fl_Box(X, Y, W, H)
    {
        box(FL_ENGRAVED_FRAME);
    }
    int requested_y() const { return requestedY_; }
    int handle(int event) override
    {
        switch (event) {
        case FL_ENTER:
        case FL_MOVE:
            if (window()) window()->cursor(FL_CURSOR_NS);
            return 1;
        case FL_LEAVE:
            if (!dragging_ && window()) window()->cursor(FL_CURSOR_DEFAULT);
            return 1;
        case FL_PUSH:
            if (Fl::event_button() != FL_LEFT_MOUSE) return 0;
            offset_ = Fl::event_y() - y();
            dragging_ = true;
            return 1;
        case FL_DRAG:
        case FL_RELEASE:
            if (!dragging_) return 0;
            requestedY_ = Fl::event_y() - offset_;
            do_callback();
            if (event == FL_RELEASE) {
                dragging_ = false;
                if (window()) window()->cursor(FL_CURSOR_DEFAULT);
            }
            return 1;
        default:
            return Fl_Box::handle(event);
        }
    }
private:
    int offset_ = 0, requestedY_ = 0;
    bool dragging_ = false;
};

// The existing configuration page keeps its independently scrolling panels.
// Diagnostic pages share this lower region, not the operational labels.
class ConfigurationPane : public Fl_Group {
public:
    ConfigurationPane(int X, int Y, int W, int H,
        const std::array<int, Ui::GroupCount>& desired, SettingRows& rows)
        : Fl_Group(X, Y, W, H, "Configuration"), desired_(desired)
    {
        box(FL_FLAT_BOX);
        color(FL_BACKGROUND_COLOR);
        begin();
        heading_ = new Fl_Box(X, Y, W, ConfigurationHeader, "Controller configuration | disconnected");
        heading_->box(FL_FLAT_BOX);
        heading_->color(color());
        heading_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
        heading_->labelfont(FL_HELVETICA);
        // Creation order follows the actual visual column-major order.
        for (size_t i = 0; i < panels_.size(); ++i)
            panels_[i] = new SettingsPanel(X, Y, W / 2, desired_[i], Ui::Groups[i], rows);
        end();
        resizable(nullptr);
        resize(X, Y, W, H);
    }

    void SetStatus(const std::string& text)
    {
        if (text != heading_->label()) {
            heading_->copy_label(text.c_str());
            heading_->redraw();
        }
    }

    void resize(int X, int Y, int W, int H) override
    {
        Fl_Widget::resize(X, Y, W, H);
        heading_->resize(X, Y, W, ConfigurationHeader);
        const int top = Y + ConfigurationHeader;
        const int available = std::max(LeftMinimum, H - ConfigurationHeader);
        const int leftWidth = (w() - ColumnGap) / 2;
        const int rightX = x() + leftWidth + ColumnGap;
        const int rightWidth = w() - leftWidth - ColumnGap;
        const int leftBudget = available - 2 * ColumnGap;
        const int totalDesired = desired_[0] + desired_[1] + desired_[2];
        std::array<int, 3> heights{desired_[0], desired_[1], desired_[2]};
        if (leftBudget < totalDesired) {
            const int extra = leftBudget - 3 * PanelMinimum;
            const int totalExtra = totalDesired - 3 * PanelMinimum;
            int used = 0;
            for (size_t i = 0; i < heights.size(); ++i) {
                const int share = i == heights.size() - 1 ? extra - used :
                    extra * (desired_[i] - PanelMinimum) / totalExtra;
                heights[i] = PanelMinimum + share;
                used += share;
            }
        }
        int panelY = top;
        for (size_t i = 0; i < heights.size(); ++i) {
            panels_[i]->resize(x(), panelY, leftWidth, heights[i]);
            panelY += heights[i] + ColumnGap;
        }
        panels_[3]->resize(rightX, top, rightWidth, std::min(available, desired_[3]));
        init_sizes();
        redraw();
    }

private:
    Fl_Box* heading_ = nullptr;
    std::array<SettingsPanel*, Ui::GroupCount> panels_{};
    std::array<int, Ui::GroupCount> desired_;
};

class BodyPane : public Fl_Group {
public:
    BodyPane(int X, int Y, int W, int H, const InitialSize& initial,
        Fl_Text_Buffer& left, Fl_Text_Buffer& right, SettingRows& rows)
        : Fl_Group(X, Y, W, H), preferredOpHeight_(initial.operationalHeight),
          desired_(initial.panelHeights), operationalCeiling_(initial.operationalCeiling)
    {
        box(FL_FLAT_BOX);
        color(FL_BACKGROUND_COLOR);
        begin();
        operational_ = new OperationalPane(X, Y, W, initial.operationalHeight, left, right);
        splitter_ = new Splitter(X, Y + initial.operationalHeight, W, SplitterHeight);
        splitter_->callback(Drag, this);

        const int tabY = Y + initial.operationalHeight + SplitterHeight;
        const int tabH = Y + H - tabY;
        tabs_ = new Fl_Tabs(X, tabY, W, tabH);
        tabs_->begin();
        configuration_ = new ConfigurationPane(X + TabInset, tabY + TabHeight,
            W - 2 * TabInset, tabH - TabOverhead, desired_, rows);
        log_ = new Rpr::LogPane(X + TabInset, tabY + TabHeight,
            W - 2 * TabInset, tabH - TabOverhead);
        fgInputs_ = new Rpr::FgInputsPane(X + TabInset, tabY + TabHeight,
            W - 2 * TabInset, tabH - TabOverhead);
        tabs_->end();
        tabs_->resizable(nullptr);
        tabs_->value(configuration_);
        end();
        resizable(nullptr);
        Layout();
    }

    OperationalPane* operational() const { return operational_; }
    bool LogVisible() const { return log_->visible(); }
    bool FgInputsVisible() const { return fgInputs_->visible(); }
    void ShowFgReport(const ReflexProbeFgInputStatus::Report& report) { fgInputs_->SetReport(report); }
    void ShowFgMessage(const char* message) { fgInputs_->SetMessage(message); }
    void OnPageChange(Fl_Callback* callback, void* data) { tabs_->callback(callback, data); }
    void AppendLog(const std::string& text) { log_->Append(text); }
    void EndLogSession() { log_->EndSession(); }

    void SetStale(bool stale) { operational_->SetStale(stale); }
    void ConfigurationStatus(const std::string& text)
    {
        configuration_->SetStatus(text);
    }

    void resize(int X, int Y, int W, int H) override
    {
        Fl_Widget::resize(X, Y, W, H);
        Layout();
    }

private:
    OperationalPane* operational_ = nullptr;
    Splitter* splitter_ = nullptr;
    Fl_Tabs* tabs_ = nullptr;
    ConfigurationPane* configuration_ = nullptr;
    Rpr::LogPane* log_ = nullptr;
    Rpr::FgInputsPane* fgInputs_ = nullptr;
    int preferredOpHeight_;
    std::array<int, Ui::GroupCount> desired_;
    int operationalCeiling_;

    int MaximumOp() const
    {
        const int complete = std::max(desired_[0] + desired_[1] + desired_[2] +
            2 * ColumnGap, desired_[3]);
        return Presentation::MaximumOperationalHeight(h(),
            SplitterHeight + TabOverhead + ConfigurationHeader, complete,
            OperationalMinimum, operationalCeiling_);
    }

    void Layout()
    {
        const int op = std::clamp(preferredOpHeight_, OperationalMinimum, MaximumOp());
        operational_->resize(x(), y(), w(), op);
        splitter_->resize(x(), y() + op, w(), SplitterHeight);
        const int tabY = y() + op + SplitterHeight;
        const int tabH = y() + h() - tabY;
        tabs_->resize(x(), tabY, w(), tabH);
        for (int i = 0; i < tabs_->children(); ++i)
            tabs_->child(i)->resize(x() + TabInset, tabY + TabHeight,
                w() - 2 * TabInset, tabH - TabOverhead);
        tabs_->init_sizes();
        init_sizes();
        redraw();
        if (window()) window()->redraw();
    }

    static void Drag(Fl_Widget* widget, void* data)
    {
        auto& self = *static_cast<BodyPane*>(data);
        const int requested = static_cast<Splitter*>(widget)->requested_y() - self.y();
        const int next = std::clamp(requested, OperationalMinimum, self.MaximumOp());
        if (next == self.operational_->h()) return;
        self.preferredOpHeight_ = next;
        self.Layout();
    }
};

class ClientWindow {
public:
    ClientWindow() : window_(880, 740, "ReflexProbe Remote - v" REFLEXPROBE_VERSION_STRING) {
        const auto initial = MeasureInitialSize();
        window_.size(initial.width, initial.height);
        const int contentWidth = initial.width - 2 * Margin;
        const int contentHeight = initial.height - ContentTop - Margin;
        window_.begin();
        auto* toolbar = new Fl_Group(Margin, 10, contentWidth, 26);
        toolbar->begin();
        host_ = new Fl_Input(62, 10, 144, 26, "Host:");
        host_->value("127.0.0.1");
        host_->maximum_size(254);
        host_->tooltip("IPv4 address or DNS hostname");
        port_ = new Fl_Input(250, 10, 64, 26, "Port:");
        port_->value("52191");
        port_->maximum_size(15);
        button_ = new Fl_Button(326, 10, 104, 26, "Connect");
        status_ = new Fl_Box(442, 10, initial.width - Margin - 442, 26, "Disconnected");
        status_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
        status_->tooltip("Plain TCP. The controller authorizes and validates every edit.");
        toolbar->end();
        toolbar->resizable(status_);

        body_ = new BodyPane(Margin, ContentTop, contentWidth, contentHeight,
            initial, leftLabels_, rightLabels_, rows_);
        operational_ = body_->operational();
        for (auto& row : rows_) {
            if (!row.Editor()) continue;
            row.Editor()->callback(Edit, this);
            if (row.choice) row.choice->OnSettled(RefreshAfterInteraction, this);
            if (row.check) row.check->OnSettled(RefreshAfterInteraction, this);
            if (row.action) row.action->OnSettled(RefreshAfterInteraction, this);
        }
        window_.end();
        window_.resizable(body_);
        window_.size_range(initial.minimumWidth, initial.height);
        body_->OnPageChange(PageChanged, this);
        button_->callback(Toggle, this);
        host_->when(FL_WHEN_ENTER_KEY_ALWAYS);
        port_->when(FL_WHEN_ENTER_KEY_ALWAYS);
        host_->callback(ConnectFromInput, this);
        port_->callback(ConnectFromInput, this);
        window_.callback(Close, this);
        leftText_ = "Start Listening in the controller's Remote Management. Non-loopback connections require local approval.";
        leftLabels_.text(leftText_.c_str());
        SyncControls();
    }
    ~ClientWindow() { Fl::remove_timeout(Tick, this); }
    void Show() { window_.show(); }
private:
    Rpr::Connection connection_;
    Rpr::Snapshot snapshot_;
    Fl_Text_Buffer leftLabels_, rightLabels_;
    SettingRows rows_{};
    Rpr::RecentRows recent_;
    Fl_Double_Window window_;
    Fl_Input* host_ = nullptr;
    Fl_Input* port_ = nullptr;
    Fl_Button* button_ = nullptr;
    Fl_Box* status_ = nullptr;
    BodyPane* body_ = nullptr;
    OperationalPane* operational_ = nullptr;
    bool haveSnapshot_ = false, stale_ = false, syncing_ = false;
    // The transport supports one subscription per connection. Once opted
    // in, keep collecting even when the Configuration page is selected.
    bool receiveLog_ = false;
    std::string logBatch_;
    ReflexProbeFgInputStatus::Report fgReport_{};
    bool receiveFg_ = false, haveFgReport_ = false, fgDirty_ = false;
    Ui::Field pendingField_ = Ui::Field::Count;
    std::string notice_;
    Rpr::RecentRows::Time noticeUntil_{};
    std::string leftText_, rightText_, statusText_;

    void RefreshStatus() {
        std::string text = connection_.Status();
        if (text != statusText_) { statusText_ = text; status_->copy_label(text.c_str()); }
        if (connection_.Active()) { host_->deactivate(); port_->deactivate(); }
        else { host_->activate(); port_->activate(); }
        const char* caption = connection_.Active() ? "Disconnect" : "Connect";
        if (std::string(button_->label()) != caption) button_->copy_label(caption);
    }
    bool Live() const { return haveSnapshot_ && !stale_ && connection_.Active(); }
    void Notice(Ui::Field field, const char* message)
    {
        notice_.clear();
        if (*message) {
            if (Ui::IsDisplayedField(field)) notice_ = Presentation::RowName(field) + ": ";
            notice_ += message;
            noticeUntil_ = Rpr::RecentRows::Clock::now() + std::chrono::seconds(4);
        }
    }
    void SyncControls()
    {
        if (syncing_) return;
        syncing_ = true;
        const bool live = Live(), pending = connection_.SettingPending();
        std::string heading = "Controller configuration | ";
        if (stale_) heading += "stale snapshot";
        else if (!live) heading += connection_.Active() ? "awaiting snapshot" : "disconnected";
        else heading += snapshot_.access == Wire::Access::ReadWrite ? "read-write" : "read-only";
        if (live && pending) heading += " | Applying...";
        else if (live && !notice_.empty()) heading += " | " + notice_;
        body_->ConfigurationStatus(heading);
        for (auto& row : rows_) {
            auto* editor = row.Editor();
            if (!editor) continue;
            if (row.choice && row.choice->handling()) {
                row.choice->DeferSync();
                continue;
            }
            if (row.check && row.check->handling()) {
                row.check->DeferSync();
                continue;
            }
            if (row.action && row.action->handling()) {
                row.action->DeferSync();
                continue;
            }
            const auto field = row.field;
            auto items = Rpr::ChoicesFor(snapshot_, field);
            const auto view = Rpr::ViewSetting(snapshot_, field, items, haveSnapshot_);
            const bool editable = Rpr::CanEditSetting(snapshot_, view, live, pending);
            const std::string caption = field == Ui::Field::CountSleep ? Ui::Count.text :
                field == Ui::Field::SuppressSleep ? Ui::Suppress.text : Rpr::SettingCaption(field, view, haveSnapshot_);
            if (caption != row.Caption()->label()) row.Caption()->copy_label(caption.c_str());
            const auto font = !row.action && !stale_ && recent_.Bold(Ui::Index(field)) ? FL_HELVETICA_BOLD : FL_HELVETICA;
            if (row.Caption()->labelfont() != font) {
                row.Caption()->labelfont(font);
                row.Caption()->redraw();
            }
            const char* tooltip = !haveSnapshot_ ? "Awaiting Controller configuration" :
                !live ? "Disconnected; last known value" :
                view.availability == Wire::Availability::Locked ? "Locked by controller" :
                !Wire::IsAvailable(view.availability) ? "Unavailable at controller" :
                snapshot_.access != Wire::Access::ReadWrite ? "Read-only permission" :
                pending ? "Awaiting controller result" :
                row.fps ? "Enter or focus loss commits; Escape cancels" :
                field == Ui::Field::Multiplier && snapshot_.fgMultiplierMax == 4
                    ? "5X/6X unavailable: interposer version not eligible" : nullptr;
            editor->tooltip(tooltip);
            if (row.caption) {
                row.caption->tooltip(tooltip);
                const auto color = !haveSnapshot_ || stale_ || !Wire::IsAvailable(view.availability)
                    ? FL_INACTIVE_COLOR : FL_FOREGROUND_COLOR;
                if (row.caption->labelcolor() != color) {
                    row.caption->labelcolor(color);
                    row.caption->redraw();
                }
            }
            if (row.check) {
                if (row.check->value() != (view.selected == 1)) row.check->value(view.selected == 1);
            } else if (row.choice) {
                const std::string placeholder = view.selected < 0 ? view.text : "";
                if (items != row.items || placeholder != row.placeholder) {
                    row.choice->clear();
                    for (const auto& item : items)
                        row.choice->add(item.label.c_str(), 0, nullptr, nullptr,
                            item.enabled ? 0 : FL_MENU_INACTIVE);
                    if (!placeholder.empty()) row.choice->add(placeholder.c_str(), 0, nullptr, nullptr, FL_MENU_INACTIVE);
                    row.items = std::move(items);
                    row.placeholder = placeholder;
                }
                const int selected = view.selected >= 0 ? view.selected :
                    !placeholder.empty() ? static_cast<int>(row.items.size()) : -1;
                if (row.choice->value() != selected) row.choice->value(selected);
            } else if (row.fps) {
                // Cancel a draft before deactivation can deliver FL_UNFOCUS.
                row.fps->Sync(view.text, editable);
            }
            if (editable && !editor->active()) editor->activate();
            else if (!editable && editor->active()) editor->deactivate();
        }
        syncing_ = false;
    }
    static void RefreshAfterInteraction(void* data)
    {
        static_cast<ClientWindow*>(data)->SyncControls();
    }
    static void Edit(Fl_Widget* widget, void* data)
    {
        auto& self = *static_cast<ClientWindow*>(data);
        if (self.syncing_) return;
        for (auto& row : self.rows_) {
            if (row.Editor() != widget) continue;
            self.Submit(row);
            break;
        }
    }
    void Submit(SettingRow& row)
    {
        const auto field = row.field;
        const auto view = Rpr::ViewSetting(snapshot_, field, Rpr::ChoicesFor(snapshot_, field));
        if (row.fps && row.fps->cancelled()) { SyncControls(); return; }
        if (!Rpr::CanEditSetting(snapshot_, view, Live(), connection_.SettingPending())) {
            SyncControls();
            return;
        }
        uint32_t value = 0;
        std::string fps;
        if (row.action) value = 1;
        else if (row.check) value = row.check->value() ? 1u : 0u;
        else if (row.choice) {
            // Read the menu's displayed value, not an index into a newer
            // snapshot that might have arrived inside its popup loop.
            const int index = row.choice->value();
            if (index < 0 || static_cast<size_t>(index) >= row.items.size() ||
                !row.items[static_cast<size_t>(index)].enabled) {
                SyncControls();
                return;
            }
            value = row.items[static_cast<size_t>(index)].value;
            // The source may have changed while FLTK's popup was open.
            if (field == Ui::Field::Multiplier && value > snapshot_.fgMultiplierMax) {
                SyncControls();
                return;
            }
        } else if (row.fps) {
            fps = row.fps->value();
            if (!Wire::ValidFpsText(fps)) {
                Notice(field, "Invalid value");
                SyncControls();
                return;
            }
        }
        if (connection_.RequestSetting(field, value, fps)) {
            pendingField_ = field;
            notice_.clear();
        } else {
            Notice(field, "Change not sent");
        }
        SyncControls();
    }

    void MarkStale() {
        if (!haveSnapshot_ || stale_) return;
        stale_ = true;
        recent_.Clear();
        body_->SetStale(true);
        operational_->UpdateLabels(std::string("Acquisition: ") + Acquisition[snapshot_.acquisition] +
            " (last known)", snapshot_.wrappedFunctionBits);
        pendingField_ = Ui::Field::Count;
        notice_.clear();
        SyncControls();
    }

    void Render(bool baseline, Rpr::RecentRows::Time now) {
        const auto& v = snapshot_;
        const std::string left = v.texts[1] + '\n' + v.texts[2];
        const std::string right = v.texts[3] + '\n' + v.texts[4];
        if (left != leftText_) { leftText_ = left; leftLabels_.text(left.c_str()); }
        if (right != rightText_) { rightText_ = right; rightLabels_.text(right.c_str()); }
        std::string acquisition = std::string("Acquisition: ") + Acquisition[v.acquisition];
        if (v.acquisition == 1) acquisition += " | Settings locked";
        operational_->UpdateLabels(acquisition, v.wrappedFunctionBits);
        for (const auto& row : rows_) {
            if (!row.Editor() || row.action) continue;
            const auto view = Rpr::ViewSetting(v, row.field, Rpr::ChoicesFor(v, row.field));
            recent_.Observe(Ui::Index(row.field), view.text + Wire::AvailabilitySuffix(view.availability), baseline, now);
        }
        SyncControls();
    }
    static void PageChanged(Fl_Widget*, void* data) {
        auto& self = *static_cast<ClientWindow*>(data);
        if (self.connection_.Active() && self.body_->LogVisible()) self.receiveLog_ = true;
        if (self.connection_.Active() && self.body_->FgInputsVisible()) self.receiveFg_ = true;
        self.RefreshFgPane();
    }
    void EndLogSession() {
        receiveLog_ = false;
        body_->EndLogSession();
    }
    void EndFgSession() {
        receiveFg_ = false;
        haveFgReport_ = false;
        fgDirty_ = false;
        fgReport_ = {};
    }
    void RefreshFgPane() {
        if (!body_->FgInputsVisible()) return;
        if (!connection_.Active()) body_->ShowFgMessage("Disconnected");
        else if (!haveFgReport_) body_->ShowFgMessage("Waiting for FG status");
        else if (fgDirty_) {
            body_->ShowFgReport(fgReport_);
            fgDirty_ = false;
        }
    }
    static void Tick(void* data) {
        auto& self = *static_cast<ClientWindow*>(data);
        bool updated = false, fgUpdated = false;
        if (self.body_->LogVisible()) self.receiveLog_ = true;
        if (self.body_->FgInputsVisible()) self.receiveFg_ = true;
        const bool active = self.connection_.Poll(self.snapshot_, updated,
            self.receiveLog_ ? &self.logBatch_ : nullptr,
            self.receiveFg_ ? &self.fgReport_ : nullptr, self.receiveFg_ ? &fgUpdated : nullptr);
        if (fgUpdated) {
            self.haveFgReport_ = true;
            self.fgDirty_ = true;
        }
        // Process validated text even if the last recv also detected a
        // disconnect. Never clear the client's display when a peer leaves.
        if (self.receiveLog_ && !self.logBatch_.empty()) self.body_->AppendLog(self.logBatch_);
        const auto now = Rpr::RecentRows::Clock::now();
        if (active) {
            const bool expired = self.recent_.Expire(now);
            bool feedbackChanged = false;
            Wire::SettingResult result{};
            if (self.connection_.TakeSettingResult(result)) {
                self.Notice(self.pendingField_, Rpr::SettingFailure(result.outcome));
                self.pendingField_ = Ui::Field::Count;
                feedbackChanged = true;
            }
            if (!self.notice_.empty() && now >= self.noticeUntil_) {
                self.notice_.clear();
                feedbackChanged = true;
            }
            if (updated) {
                const bool baseline = !self.haveSnapshot_ || self.stale_;
                self.haveSnapshot_ = true;
                if (self.stale_) self.body_->SetStale(false);
                self.stale_ = false;
                self.Render(baseline, now);
            } else if (expired || feedbackChanged) {
                self.SyncControls();
            }
        } else {
            self.EndLogSession();
            self.EndFgSession();
            self.MarkStale();
            self.SyncControls();
        }
        self.RefreshStatus();
        self.RefreshFgPane();
        if (active) Fl::repeat_timeout(0.05, Tick, data);
    }
    static void ConnectFromInput(Fl_Widget* widget, void* data) {
        auto& self = *static_cast<ClientWindow*>(data);
        if (!self.connection_.Active()) Toggle(widget, data);
    }
    static void Toggle(Fl_Widget*, void* data) {
        auto& self = *static_cast<ClientWindow*>(data);
        Fl::remove_timeout(Tick, data);
        self.MarkStale();
        self.EndLogSession();
        self.EndFgSession();
        if (self.connection_.Active()) self.connection_.Stop();
        else if (self.connection_.Start(self.host_->value(), self.port_->value())) Fl::add_timeout(0.0, Tick, data);
        self.SyncControls();
        self.RefreshStatus();
        self.RefreshFgPane();
    }
    static void Close(Fl_Widget*, void* data) {
        auto& self = *static_cast<ClientWindow*>(data);
        Fl::remove_timeout(Tick, data);
        self.connection_.Stop();
        self.EndLogSession();
        self.EndFgSession();
        self.window_.hide();
    }
};
} // namespace

int main()
{
    ClientWindow client;
    client.Show();
    return Fl::run();
}
