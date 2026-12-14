#include "Connection.h"
#include "RecentRows.h"
#include "Presentation.h"
#include "../Common/ControlDescriptions.h"
#include "../Common/WrappedFunctions.h"
#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Text_Display.H>
#include <FL/fl_draw.H>
#include <algorithm>
#include <cmath>

namespace {
namespace Ui = ReflexProbeUi;
namespace Wire = ReflexProbeRemoteProtocol;
namespace Presentation = Rpr::Presentation;
constexpr const char* Acquisition[] = {"Idle", "Watching", "Active"};
constexpr int Margin = 12, ColumnGap = 8, ContentTop = 44;
constexpr int SettingFontSize = 13, OperationalFontSize = 14;
constexpr int PanelHeader = 22, PanelMinimum = 52;
constexpr int SplitterHeight = 6, ConfigurationHeader = 24;
constexpr int OperationalMinimum = 100;
constexpr int LeftMinimum = 3 * PanelMinimum + 2 * ColumnGap;
static_assert(Ui::GroupCount == 4);

struct InitialSize {
    int width;
    int height;
    int operationalHeight;
    int operationalCeiling;
    std::array<int, Ui::GroupCount> panelHeights;
};

InitialSize MeasureInitialSize()
{
    int x = 0, y = 0, workWidth = 0, workHeight = 0;
    Fl::screen_work_area(x, y, workWidth, workHeight);
    const int lineHeight = std::max(fl_height(FL_COURIER, SettingFontSize),
        fl_height(FL_COURIER_BOLD, SettingFontSize));
    double widest = 0;
    for (size_t panel = 0; panel < Ui::GroupCount; ++panel) {
        const auto& group = Ui::Groups[panel];
        for (size_t i = 0; i < group.count; ++i) {
            const auto field = group.fields[i];
            if (!Presentation::DisplayField(field)) continue;
            const char* value = "(none)";
            if (Presentation::FindRadio(field)) value = "(invalid)";
            else if (field == Ui::Field::Refresh) value = "1000 Hz";
            else if (field == Ui::Field::Fps) value = "10000.000";
            else if (field == Ui::Field::FgOffMode) value = "After Success";
            else if (field == Ui::Field::CaptureMode) value = "Bootstrap Only";
            // Measure an ordinary longest row including disabled state,
            // in both fonts. Exceptional longer values still wrap.
            const auto sample = Presentation::FormatRow(panel, field, value, Wire::Availability::Unavailable);
            for (auto font : {FL_COURIER, FL_COURIER_BOLD}) {
                fl_font(font, SettingFontSize);
                widest = std::max(widest, fl_width(sample.c_str()));
            }
        }
    }
    const int columnWidth = static_cast<int>(std::ceil(widest)) +
        Fl::scrollbar_size() + 16;
    const int opLineHeight = fl_height(FL_HELVETICA, OperationalFontSize);
    const int operationalHeight = std::max(OperationalMinimum, 50 + 3 * opLineHeight + 12);
    const int operationalCeiling = std::max(operationalHeight, 50 + 6 * opLineHeight + 12);
    std::array<int, Ui::GroupCount> heights{};
    for (size_t i = 0; i < heights.size(); ++i)
        heights[i] = PanelHeader + static_cast<int>(Presentation::RowCount(i) + 1) * lineHeight + 12;
    const int leftHeight = heights[0] + heights[1] + heights[2] + 2 * ColumnGap;
    const int desiredWidth = std::max(880, 2 * Margin + ColumnGap + 2 * columnWidth);
    const int desiredHeight = ContentTop + operationalHeight + SplitterHeight +
        ConfigurationHeader + std::max(leftHeight, heights[3]) + Margin;
    return {std::min(desiredWidth, std::max(740, workWidth - 40)),
        std::min(std::max(430, desiredHeight), std::max(430, workHeight - 64)),
        operationalHeight, operationalCeiling, heights};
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

constexpr Fl_Text_Display::Style_Table_Entry SettingStyles[] = {
    {FL_FOREGROUND_COLOR, FL_COURIER, SettingFontSize, 0, FL_BACKGROUND2_COLOR},
    {FL_FOREGROUND_COLOR, FL_COURIER_BOLD, SettingFontSize, 0, FL_BACKGROUND2_COLOR},
    {FL_INACTIVE_COLOR, FL_COURIER, SettingFontSize, 0, FL_BACKGROUND2_COLOR}
};

struct SettingsPanelData {
    Fl_Text_Buffer text, styles;
    Fl_Text_Display* display = nullptr;
    std::string renderedText, renderedStyles;
};

class SettingsPanel : public Fl_Group {
public:
    SettingsPanel(int X, int Y, int W, int H, const char* title, SettingsPanelData& data)
        : Fl_Group(X, Y, W, H)
    {
        begin();
        heading_ = new Fl_Box(X, Y, W, PanelHeader, title);
        heading_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
        heading_->labelfont(FL_HELVETICA);
        display_ = new Fl_Text_Display(X, Y + PanelHeader, W, H - PanelHeader);
        display_->buffer(&data.text);
        display_->textfont(FL_COURIER);
        display_->textsize(SettingFontSize);
        display_->wrap_mode(Fl_Text_Display::WRAP_AT_BOUNDS, 0);
        data.display = display_;
        end();
        resizable(nullptr);
    }

    void resize(int X, int Y, int W, int H) override
    {
        Fl_Widget::resize(X, Y, W, H);
        heading_->resize(X, Y, W, PanelHeader);
        display_->resize(X, Y + PanelHeader, W, H - PanelHeader);
        init_sizes();
    }
private:
    Fl_Box* heading_ = nullptr;
    Fl_Text_Display* display_ = nullptr;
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

class BodyPane : public Fl_Group {
public:
    BodyPane(int X, int Y, int W, int H, const InitialSize& initial,
        Fl_Text_Buffer& left, Fl_Text_Buffer& right,
        std::array<SettingsPanelData, Ui::GroupCount>& data)
        : Fl_Group(X, Y, W, H), preferredOpHeight_(initial.operationalHeight),
          desired_(initial.panelHeights), operationalCeiling_(initial.operationalCeiling)
    {
        // Paint exposed background as well as children on every full redraw.
        box(FL_FLAT_BOX);
        color(FL_BACKGROUND_COLOR);
        begin();
        operational_ = new OperationalPane(X, Y, W, initial.operationalHeight, left, right);
        splitter_ = new Splitter(X, Y + initial.operationalHeight, W, SplitterHeight);
        splitter_->callback(Drag, this);
        heading_ = new Fl_Box(X, Y, W, ConfigurationHeader, "Controller configuration | read-only");
        heading_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
        heading_->labelfont(FL_HELVETICA);
        // Creation order follows the actual visual column-major order.
        for (size_t i = 0; i < panels_.size(); ++i)
            panels_[i] = new SettingsPanel(X, Y, W / 2, desired_[i], Ui::Groups[i].title, data[i]);
        end();
        resizable(nullptr);
        Layout();
    }

    OperationalPane* operational() const { return operational_; }

    void SetStale(bool stale)
    {
        heading_->copy_label(stale ? "Controller configuration | stale snapshot" :
            "Controller configuration | read-only");
        operational_->SetStale(stale);
        redraw();
    }

    void resize(int X, int Y, int W, int H) override
    {
        Fl_Widget::resize(X, Y, W, H);
        Layout();
    }

private:
    OperationalPane* operational_ = nullptr;
    Splitter* splitter_ = nullptr;
    Fl_Box* heading_ = nullptr;
    std::array<SettingsPanel*, Ui::GroupCount> panels_{};
    int preferredOpHeight_;
    std::array<int, Ui::GroupCount> desired_;
    int operationalCeiling_;

    int MaximumOp() const
    {
        const int complete = std::max(desired_[0] + desired_[1] + desired_[2] +
            2 * ColumnGap, desired_[3]);
        return Presentation::MaximumOperationalHeight(h(),
            SplitterHeight + ConfigurationHeader, complete,
            OperationalMinimum, operationalCeiling_);
    }

    void Layout()
    {
        const int op = std::clamp(preferredOpHeight_, OperationalMinimum, MaximumOp());
        operational_->resize(x(), y(), w(), op);
        splitter_->resize(x(), y() + op, w(), SplitterHeight);
        const int headingY = y() + op + SplitterHeight;
        heading_->resize(x(), headingY, w(), ConfigurationHeader);
        const int top = headingY + ConfigurationHeader;
        const int available = std::max(LeftMinimum, y() + h() - top);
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
    ClientWindow() : window_(880, 740, "ReflexProbe Remote") {
        const auto initial = MeasureInitialSize();
        window_.size(initial.width, initial.height);
        const int contentWidth = initial.width - 2 * Margin;
        const int contentHeight = initial.height - ContentTop - Margin;
        window_.begin();
        auto* toolbar = new Fl_Group(Margin, 10, contentWidth, 26);
        toolbar->begin();
        host_ = new Fl_Input(62, 10, 144, 26, "IPv4:");
        host_->value("127.0.0.1");
        host_->maximum_size(31);
        port_ = new Fl_Input(250, 10, 64, 26, "Port:");
        port_->value("52191");
        port_->maximum_size(15);
        button_ = new Fl_Button(326, 10, 104, 26, "Connect");
        status_ = new Fl_Box(442, 10, initial.width - Margin - 442, 26, "Disconnected");
        status_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
        status_->tooltip("Plain TCP. Read-write permission is reported, but editing is not implemented at this checkpoint.");
        toolbar->end();
        toolbar->resizable(status_);

        body_ = new BodyPane(Margin, ContentTop, contentWidth, contentHeight,
            initial, leftLabels_, rightLabels_, panels_);
        operational_ = body_->operational();
        window_.end();
        window_.resizable(body_);
        window_.size_range(740, 430);
        button_->callback(Toggle, this);
        host_->when(FL_WHEN_ENTER_KEY_ALWAYS);
        port_->when(FL_WHEN_ENTER_KEY_ALWAYS);
        host_->callback(ConnectFromInput, this);
        port_->callback(ConnectFromInput, this);
        window_.callback(Close, this);
        leftText_ = "Start Listening in the controller's Remote Management. LAN connections require local approval.";
        leftLabels_.text(leftText_.c_str());
    }
    ~ClientWindow() { Fl::remove_timeout(Tick, this); }
    void Show() { window_.show(); }
private:
    Rpr::Connection connection_;
    Rpr::Snapshot snapshot_;
    Fl_Text_Buffer leftLabels_, rightLabels_;
    std::array<SettingsPanelData, Ui::GroupCount> panels_;
    Rpr::RecentRows recent_;
    Fl_Double_Window window_;
    Fl_Input* host_ = nullptr;
    Fl_Input* port_ = nullptr;
    Fl_Button* button_ = nullptr;
    Fl_Box* status_ = nullptr;
    BodyPane* body_ = nullptr;
    OperationalPane* operational_ = nullptr;
    bool haveSnapshot_ = false, stale_ = false;
    std::string leftText_, rightText_, statusText_;

    void RefreshStatus() {
        std::string text = connection_.Status();
        if (text != statusText_) { statusText_ = text; status_->copy_label(text.c_str()); }
        if (connection_.Active()) { host_->deactivate(); port_->deactivate(); }
        else { host_->activate(); port_->activate(); }
        const char* caption = connection_.Active() ? "Disconnect" : "Connect";
        if (std::string(button_->label()) != caption) button_->copy_label(caption);
    }
    void ApplySettings(SettingsPanelData& column, const std::string& text, const std::string& styles) {
        if (text == column.renderedText && styles == column.renderedStyles) return;
        auto* display = column.display;
        const int top = display->scroll_row();
        const bool textChanged = text != column.renderedText;
        if (textChanged) {
            // Do not expose mismatched byte offsets to the text callbacks.
            display->highlight_data(nullptr, nullptr, 0, 0, nullptr, nullptr);
            column.text.text(text.c_str());
            column.renderedText = text;
        }
        column.styles.text(styles.c_str());
        column.renderedStyles = styles;
        display->highlight_data(&column.styles, SettingStyles, 3, 0, nullptr, nullptr);
        display->resize(display->x(), display->y(), display->w(), display->h());
        if (textChanged) display->scroll(top, 0);
        display->redisplay_range(0, column.text.length());
    }

    void MarkStale() {
        if (!haveSnapshot_ || stale_) return;
        stale_ = true;
        recent_.Clear();
        body_->SetStale(true);
        operational_->UpdateLabels(std::string("Acquisition: ") + Acquisition[snapshot_.acquisition] +
            " (last known)", snapshot_.wrappedFunctionBits);
        for (auto& column : panels_)
            ApplySettings(column, column.renderedText, std::string(column.renderedText.size(), 'C'));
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
        for (size_t panel = 0; panel < Ui::GroupCount; ++panel) {
            std::string settings, styles;
            const auto& group = Ui::Groups[panel];
            for (size_t i = 0; i < group.count; ++i) {
                const auto field = group.fields[i];
                if (!Presentation::DisplayField(field)) continue;
                const auto index = Ui::Index(field);
                auto availability = Wire::Availability::Unavailable;
                std::string value;
                if (const auto* pair = Presentation::FindRadio(field)) {
                    const auto& off = v.checks[Ui::Index(pair->off)];
                    const auto& on = v.checks[Ui::Index(pair->on)];
                    availability = Wire::CombineAvailability(off.availability, on.availability);
                    value = Presentation::RadioValue(off.checked, on.checked);
                } else if (index < Ui::CheckCount) {
                    const auto& check = v.checks[index];
                    availability = check.availability;
                    value = check.checked ? Ui::On.text : Ui::Off.text;
                } else if (field == Ui::Field::Fps) {
                    availability = v.fpsAvailability;
                    value = v.texts[0];
                } else {
                    const auto& choice = v.choices[index - Ui::CheckCount];
                    availability = choice.availability;
                    const int selected = choice.index;
                    if (selected < 0) {
                        value = "(none)";
                    } else {
                        switch (field) {
                        case Ui::Field::Refresh: {
                            const auto hz = v.refreshChoices[static_cast<size_t>(selected)];
                            value = hz ? std::to_string(hz) + " Hz" : Ui::Custom.text;
                            break;
                        }
                        case Ui::Field::Multiplier: value = Ui::Multipliers[selected].text; break;
                        case Ui::Field::FgOffMode: value = Ui::FgOffModes[selected].text; break;
                        case Ui::Field::SyncInterval: value = Ui::SyncIntervals[selected].text; break;
                        case Ui::Field::CaptureMode: value = Ui::CaptureModes[selected].text; break;
                        default: break;
                        }
                    }
                }
                const auto line = Presentation::FormatRow(panel, field, value, availability);
                recent_.Observe(index, line, baseline, now);
                if (!settings.empty()) { settings += '\n'; styles += 'A'; }
                settings += line;
                styles.append(line.size(), recent_.Bold(index) ? 'B' : 'A');
            }
            ApplySettings(panels_[panel], settings, styles);
        }
    }
    static void Tick(void* data) {
        auto& self = *static_cast<ClientWindow*>(data);
        bool updated = false;
        const bool active = self.connection_.Poll(self.snapshot_, updated);
        const auto now = Rpr::RecentRows::Clock::now();
        if (active) {
            const bool expired = self.recent_.Expire(now);
            if (updated) {
                const bool baseline = !self.haveSnapshot_ || self.stale_;
                self.haveSnapshot_ = true;
                if (self.stale_) self.body_->SetStale(false);
                self.stale_ = false;
                self.Render(baseline, now);
            } else if (expired && self.haveSnapshot_ && !self.stale_) {
                self.Render(false, now);
            }
        } else {
            self.MarkStale();
        }
        self.RefreshStatus();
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
        if (self.connection_.Active()) self.connection_.Stop();
        else if (self.connection_.Start(self.host_->value(), self.port_->value())) Fl::add_timeout(0.0, Tick, data);
        self.RefreshStatus();
    }
    static void Close(Fl_Widget*, void* data) {
        auto& self = *static_cast<ClientWindow*>(data);
        Fl::remove_timeout(Tick, data);
        self.connection_.Stop();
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
