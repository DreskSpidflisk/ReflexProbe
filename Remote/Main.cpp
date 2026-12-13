#include "Connection.h"
#include "RecentRows.h"
#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Tile.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Text_Display.H>
#include <FL/fl_draw.H>
#include <algorithm>
#include <cmath>

namespace {
constexpr const char* Checks[] = {
    "Reflex probing", "Override FPS", "Force Boost", "Count Reflex Sleep",
    "FG probing", "Auto to On", "Override FG multiplier", "Override FG Off",
    "Override menu detection", "Menu detection Off", "Menu detection On",
    "Override resource retention", "Retention Off", "Retention On", "FG GetState",
    "FG Input Tracing", "Synthetic FG Inputs", "Detailed FG Diagnostics",
    "DXGI probing", "Override SyncInterval", "Override ALLOW_TEARING",
    "Allow Tearing Off", "Allow Tearing On", "Enable Hotkeys (server)"
};
constexpr const char* Acquisition[] = {"Idle", "Watching", "Active"};
constexpr const char* Capture[] = {"State Changes", "Raw Debug", "Bootstrap Only"};
constexpr const char* OffMode[] = {"After Success", "Always"};
constexpr int Margin = 12;
constexpr int ColumnGap = 8;
constexpr int ConfigurationHeader = 30;
constexpr int ContentTop = 44;
constexpr int SettingFontSize = 13;
constexpr int OperationalFontSize = 14;
constexpr int NameColumns = 30;
// Left: three headings, fourteen rows, two separators. Right: one
// heading and sixteen rows. Allow one additional end-of-buffer line.
constexpr int ConfigurationLines = 20;

struct InitialSize {
    int width;
    int height;
    int operationalHeight;
};

InitialSize MeasureInitialSize()
{
    int x = 0, y = 0, workWidth = 0, workHeight = 0;
    Fl::screen_work_area(x, y, workWidth, workHeight);
    // Reserve width for ordinary values, the unavailable suffix,
    // text widget insets and a possible vertical scrollbar.
    const std::string sample(NameColumns + 30, 'M');
    fl_font(FL_COURIER, SettingFontSize);
    const double regularWidth = fl_width(sample.c_str());
    const int regularHeight = fl_height();
    fl_font(FL_COURIER_BOLD, SettingFontSize);
    const double boldWidth = fl_width(sample.c_str());
    const int lineHeight = std::max(regularHeight, fl_height());
    const int columnWidth = static_cast<int>(std::ceil(std::max(regularWidth, boldWidth))) +
        Fl::scrollbar_size() + 16;
    const int operationalHeight = std::max(120,
        50 + 4 * fl_height(FL_HELVETICA, OperationalFontSize) + 12);
    const int desiredWidth = std::max(880, 2 * Margin + ColumnGap + 2 * columnWidth);
    const int desiredHeight = ContentTop + operationalHeight + ConfigurationHeader +
        ConfigurationLines * lineHeight + 16 + Margin;
    return {std::min(desiredWidth, std::max(740, workWidth - 40)),
        std::min(std::max(430, desiredHeight), std::max(430, workHeight - 64)),
        operationalHeight};
}

std::string WrappedCaption(const std::string& text)
{
    // The native controller's wrapped-functions button ends in U+25BE.
    // This client displays a caption, not a dropdown.
    constexpr char suffix[] = " \xe2\x96\xbe";
    constexpr size_t length = sizeof(suffix) - 1;
    if (text.size() >= length &&
        text.compare(text.size() - length, length, suffix) == 0)
        return text.substr(0, text.size() - length);
    return text;
}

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
        acquisition_ = new Fl_Box(X + W / 2, Y, W - W / 2, 22, "Acquisition: Unknown");
        acquisition_->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
        left_ = new Fl_Text_Display(X, Y + 24, W / 2 - 4, H - 50);
        left_->buffer(&left);
        right_ = new Fl_Text_Display(X + W / 2 + 4, Y + 24, W - W / 2 - 4, H - 50);
        right_->buffer(&right);
        for (auto* display : {left_, right_}) {
            display->textsize(OperationalFontSize);
            display->wrap_mode(Fl_Text_Display::WRAP_AT_BOUNDS, 0);
        }
        wrapped_ = new Fl_Box(X, Y + H - 24, W, 20, "");
        wrapped_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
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
        wrapped_->resize(X, Y + H - 24, W, 20);
        init_sizes();
        redraw();
    }

    void UpdateLabels(const std::string& acquisition, const std::string& wrapped)
    {
        const char* acquisitionLabel = acquisition_->label();
        const char* wrappedLabel = wrapped_->label();
        if (!acquisitionLabel || acquisition != acquisitionLabel)
            acquisition_->copy_label(acquisition.c_str());
        if (!wrappedLabel || wrapped != wrappedLabel)
            wrapped_->copy_label(wrapped.c_str());
    }
private:
    Fl_Box* heading_ = nullptr;
    Fl_Box* acquisition_ = nullptr;
    Fl_Box* wrapped_ = nullptr;
    Fl_Text_Display* left_ = nullptr;
    Fl_Text_Display* right_ = nullptr;
};

constexpr Fl_Text_Display::Style_Table_Entry SettingStyles[] = {
    {FL_FOREGROUND_COLOR, FL_COURIER, SettingFontSize, 0, FL_BACKGROUND2_COLOR},
    {FL_FOREGROUND_COLOR, FL_COURIER_BOLD, SettingFontSize, 0, FL_BACKGROUND2_COLOR}
};

struct SettingsColumn {
    Fl_Text_Buffer text, styles;
    Fl_Text_Display* display = nullptr;
    std::string renderedText, renderedStyles;
};

// Both columns start on the same baseline; subsequent section headings
// are independent. Each display maintains its own scroll position.
class ConfigurationPane : public Fl_Group {
public:
    ConfigurationPane(int X, int Y, int W, int H, std::array<SettingsColumn, 2>& columns)
        : Fl_Group(X, Y, W, H)
    {
        begin();
        divider_ = new Fl_Box(X, Y, W, 4);
        divider_->box(FL_ENGRAVED_FRAME);
        heading_ = new Fl_Box(X, Y + 6, W, 22, "Controller configuration | read-only");
        heading_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
        const int half = (W - ColumnGap) / 2;
        for (size_t i = 0; i < columns.size(); ++i) {
            auto& column = columns[i];
            const int offset = i == 0 ? 0 : half + ColumnGap;
            column.display = new Fl_Text_Display(X + offset, Y + ConfigurationHeader,
                i == 0 ? half : W - offset, H - ConfigurationHeader);
            column.display->buffer(&column.text);
            column.display->textfont(FL_COURIER);
            column.display->textsize(SettingFontSize);
            column.display->wrap_mode(Fl_Text_Display::WRAP_AT_BOUNDS, 0);
            displays_[i] = column.display;
        }
        end();
        resizable(nullptr);
    }

    void resize(int X, int Y, int W, int H) override
    {
        Fl_Widget::resize(X, Y, W, H);
        divider_->resize(X, Y, W, 4);
        heading_->resize(X, Y + 6, W, 22);
        const int half = (W - ColumnGap) / 2;
        displays_[0]->resize(X, Y + ConfigurationHeader, half, H - ConfigurationHeader);
        displays_[1]->resize(X + half + ColumnGap, Y + ConfigurationHeader,
            W - half - ColumnGap, H - ConfigurationHeader);
        init_sizes();
        redraw();
    }
private:
    Fl_Box* divider_ = nullptr;
    Fl_Box* heading_ = nullptr;
    std::array<Fl_Text_Display*, 2> displays_{};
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
        toolbar->end();
        toolbar->resizable(status_);

        auto* tile = new Fl_Tile(Margin, ContentTop, contentWidth, contentHeight);
        tile->begin();
        operational_ = new OperationalPane(Margin, ContentTop, contentWidth,
            initial.operationalHeight, leftLabels_, rightLabels_);
        auto* configuration = new ConfigurationPane(Margin, ContentTop + initial.operationalHeight,
            contentWidth, contentHeight - initial.operationalHeight, columns_);
        tile->end();
        tile->init_size_range(100, 80);
        tile->size_range(operational_, 100, 100);
        tile->size_range(configuration, 100, 100);
        tile->resizable(configuration);
        window_.end();
        window_.resizable(tile);
        window_.size_range(740, 430);
        button_->callback(Toggle, this);
        host_->when(FL_WHEN_ENTER_KEY_ALWAYS);
        port_->when(FL_WHEN_ENTER_KEY_ALWAYS);
        host_->callback(ConnectFromInput, this);
        port_->callback(ConnectFromInput, this);
        window_.callback(Close, this);
        leftLabels_.text("No snapshot received.");
        const std::string instruction = "Connect to a ReflexProbe controller in Listening Mode. LAN connections require local approval.";
        ApplySettings(columns_[0], instruction, std::string(instruction.size(), 'A'));
    }
    ~ClientWindow() { Fl::remove_timeout(Tick, this); }
    void Show() { window_.show(); }
private:
    Rpr::Connection connection_;
    Rpr::Snapshot snapshot_;
    Fl_Text_Buffer leftLabels_, rightLabels_;
    std::array<SettingsColumn, 2> columns_;
    Rpr::RecentRows recent_;
    Fl_Double_Window window_;
    Fl_Input* host_ = nullptr;
    Fl_Input* port_ = nullptr;
    Fl_Button* button_ = nullptr;
    Fl_Box* status_ = nullptr;
    OperationalPane* operational_ = nullptr;
    bool haveSnapshot_ = false, stale_ = false;
    std::string leftText_, rightText_, statusText_;

    void RefreshStatus() {
        std::string text = connection_.Status();
        if (haveSnapshot_ && stale_) text += " | state stale";
        if (text != statusText_) { statusText_ = text; status_->copy_label(text.c_str()); }
        if (connection_.Active()) { host_->deactivate(); port_->deactivate(); }
        else { host_->activate(); port_->activate(); }
        const char* caption = connection_.Active() ? "Disconnect" : "Connect";
        if (std::string(button_->label()) != caption) button_->copy_label(caption);
    }
    void ApplySettings(SettingsColumn& column, const std::string& text, const std::string& styles) {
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
        display->highlight_data(&column.styles, SettingStyles, 2, 0, nullptr, nullptr);
        display->resize(display->x(), display->y(), display->w(), display->h());
        if (textChanged) display->scroll(top, 0);
        display->redisplay_range(0, column.text.length());
    }

    void ClearHighlights() {
        recent_.Clear();
        for (auto& column : columns_)
            ApplySettings(column, column.renderedText, std::string(column.renderedText.size(), 'A'));
    }

    void Render(bool baseline, Rpr::RecentRows::Time now) {
        const auto& v = snapshot_;
        const std::string left = v.texts[1] + '\n' + v.texts[2];
        const std::string right = v.texts[3] + '\n' + v.texts[4];
        if (left != leftText_) { leftText_ = left; leftLabels_.text(left.c_str()); }
        if (right != rightText_) { rightText_ = right; rightLabels_.text(right.c_str()); }
        operational_->UpdateLabels(std::string("Acquisition: ") + Acquisition[v.acquisition],
            WrappedCaption(v.texts[5]));
        std::array<std::string, 2> settings, styles;
        size_t index = 0, column = 0;
        auto heading = [&](const char* text) {
            settings[column] += text;
            styles[column].append(std::char_traits<char>::length(text), 'A');
        };
        auto row = [&](const char* name, const std::string& value, bool available) {
            std::string line = name;
            if (line.size() < NameColumns) line.append(NameColumns-line.size(), ' ');
            line += value + (available ? "" : "  [unavailable]");
            recent_.Observe(index, line, baseline, now);
            settings[column] += line + '\n';
            styles[column].append(line.size(), recent_.Bold(index) ? 'B' : 'A');
            styles[column] += 'A';
            ++index;
        };
        auto check = [&](size_t i) { row(Checks[i], v.checks[i].checked ? "On" : "Off", v.checks[i].available); };
        auto choice = [&](size_t i, const char* name, const std::string& value) {
            row(name, v.choices[i].index < 0 ? "(none)" : value, v.choices[i].available);
        };
        heading("NVIDIA Reflex\n");
        for (size_t i = 0; i < 4; ++i) check(i);
        const int refreshIndex = v.choices[0].index;
        const uint32_t hz = refreshIndex < 0 ? 0 : v.refreshChoices[static_cast<size_t>(refreshIndex)];
        choice(0, "Refresh preset", hz ? std::to_string(hz) + " Hz" : "Custom");
        row("FPS edit text", v.texts[0], v.fpsAvailable);
        heading("\nDXGI Presentation\n");
        for (size_t i = 18; i < 23; ++i) check(i);
        choice(3, "SyncInterval", std::to_string(v.choices[3].index));
        heading("\nController\n");
        choice(4, "Capture Mode", v.choices[4].index < 0 ? "" : Capture[v.choices[4].index]);
        check(23);

        column = 1;
        heading("DLSS Frame Generation\n");
        for (size_t i = 4; i < 18; ++i) check(i);
        choice(1, "FG multiplier", std::to_string(v.choices[1].index + 2) + "X");
        choice(2, "FG Off mode", v.choices[2].index < 0 ? "" : OffMode[v.choices[2].index]);
        for (size_t i = 0; i < columns_.size(); ++i)
            ApplySettings(columns_[i], settings[i], styles[i]);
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
                self.stale_ = false;
                self.Render(baseline, now);
            } else if (expired && self.haveSnapshot_ && !self.stale_) {
                self.Render(false, now);
            }
        } else {
            self.stale_ = self.haveSnapshot_;
            self.ClearHighlights();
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
        self.stale_ = self.haveSnapshot_;
        self.ClearHighlights();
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
