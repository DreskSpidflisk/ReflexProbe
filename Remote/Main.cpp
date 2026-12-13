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
            display->textsize(14);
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
    {FL_FOREGROUND_COLOR, FL_COURIER, 13, 0, FL_BACKGROUND2_COLOR},
    {FL_FOREGROUND_COLOR, FL_COURIER_BOLD, 13, 0, FL_BACKGROUND2_COLOR}
};

class ClientWindow {
public:
    ClientWindow() : window_(880, 740, "ReflexProbe Remote") {
        window_.begin();
        auto* toolbar = new Fl_Group(12, 10, 856, 26);
        toolbar->begin();
        host_ = new Fl_Input(62, 10, 144, 26, "IPv4:");
        host_->value("127.0.0.1");
        host_->maximum_size(31);
        port_ = new Fl_Input(250, 10, 64, 26, "Port:");
        port_->value("52191");
        port_->maximum_size(15);
        button_ = new Fl_Button(326, 10, 104, 26, "Connect");
        status_ = new Fl_Box(442, 10, 426, 26, "Disconnected");
        status_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
        toolbar->end();
        toolbar->resizable(status_);

        auto* tile = new Fl_Tile(12, 44, 856, 684);
        tile->begin();
        operational_ = new OperationalPane(12, 44, 856, 140, leftLabels_, rightLabels_);
        auto* configuration = new Fl_Group(12, 184, 856, 544);
        configuration->begin();
        auto* divider = new Fl_Box(12, 184, 856, 4);
        divider->box(FL_ENGRAVED_FRAME);
        auto* settingsHeading = new Fl_Box(12, 190, 856, 22, "Controller configuration | read-only");
        settingsHeading->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
        settingsDisplay_ = new Fl_Text_Display(12, 214, 856, 514);
        settingsDisplay_->buffer(&settings_);
        settingsDisplay_->textfont(FL_COURIER);
        settingsDisplay_->textsize(13);
        // FLTK creates a horizontal scrollbar whenever a vertical one is
        // visible in unwrapped mode. Bounds wrapping keeps ordinary columns
        // intact and makes unusually long values readable without that bar.
        settingsDisplay_->wrap_mode(Fl_Text_Display::WRAP_AT_BOUNDS, 0);
        configuration->end();
        configuration->resizable(settingsDisplay_);
        tile->end();
        tile->init_size_range(100, 80);
        tile->size_range(operational_, 100, 100);
        tile->size_range(configuration, 100, 100);
        tile->resizable(configuration);
        window_.end();
        window_.resizable(tile);
        window_.size_range(740, 430);
        button_->callback(Toggle, this);
        window_.callback(Close, this);
        leftLabels_.text("No snapshot received.");
        const std::string instruction = "Connect to a ReflexProbe controller in Listening Mode. LAN connections require local approval.";
        ApplySettings(instruction, std::string(instruction.size(), 'A'));
    }
    ~ClientWindow() { Fl::remove_timeout(Tick, this); }
    void Show() { window_.show(); }
private:
    Rpr::Connection connection_;
    Rpr::Snapshot snapshot_;
    Fl_Text_Buffer leftLabels_, rightLabels_, settings_, styles_;
    Rpr::RecentRows recent_;
    Fl_Double_Window window_;
    Fl_Input* host_ = nullptr;
    Fl_Input* port_ = nullptr;
    Fl_Button* button_ = nullptr;
    Fl_Box* status_ = nullptr;
    OperationalPane* operational_ = nullptr;
    Fl_Text_Display* settingsDisplay_ = nullptr;
    bool haveSnapshot_ = false, stale_ = false;
    std::string leftText_, rightText_, settingText_, styleText_, statusText_;

    void RefreshStatus() {
        std::string text = connection_.Status();
        if (haveSnapshot_ && stale_) text += " | state stale";
        if (text != statusText_) { statusText_ = text; status_->copy_label(text.c_str()); }
        if (connection_.Active()) { host_->deactivate(); port_->deactivate(); }
        else { host_->activate(); port_->activate(); }
        const char* caption = connection_.Active() ? "Disconnect" : "Connect";
        if (std::string(button_->label()) != caption) button_->copy_label(caption);
    }
    void ApplySettings(const std::string& text, const std::string& styles) {
        if (text == settingText_ && styles == styleText_) return;
        const int top = settingsDisplay_->scroll_row();
        const bool textChanged = text != settingText_;
        if (textChanged) {
            // Do not let the text-buffer modification callbacks see mismatched
            // old/new byte offsets in the parallel style buffer.
            settingsDisplay_->highlight_data(nullptr, nullptr, 0, 0, nullptr, nullptr);
            settings_.text(text.c_str());
            settingText_ = text;
        }
        styles_.text(styles.c_str());
        styleText_ = styles;
        settingsDisplay_->highlight_data(&styles_, SettingStyles, 2, 0, nullptr, nullptr);
        settingsDisplay_->resize(settingsDisplay_->x(), settingsDisplay_->y(),
            settingsDisplay_->w(), settingsDisplay_->h());
        if (textChanged) settingsDisplay_->scroll(top, 0);
        settingsDisplay_->redisplay_range(0, settings_.length());
    }

    void ClearHighlights() {
        recent_.Clear();
        ApplySettings(settingText_, std::string(settingText_.size(), 'A'));
    }

    void Render(bool baseline, Rpr::RecentRows::Time now) {
        const auto& v = snapshot_;
        const std::string left = v.texts[1] + '\n' + v.texts[2];
        const std::string right = v.texts[3] + '\n' + v.texts[4];
        if (left != leftText_) { leftText_ = left; leftLabels_.text(left.c_str()); }
        if (right != rightText_) { rightText_ = right; rightLabels_.text(right.c_str()); }
        operational_->UpdateLabels(std::string("Acquisition: ") + Acquisition[v.acquisition], v.texts[5]);
        std::string settings, styles;
        size_t index = 0;
        auto heading = [&](const char* text) {
            settings += text;
            styles.append(std::char_traits<char>::length(text), 'A');
        };
        auto row = [&](const char* name, const std::string& value, bool available) {
            std::string line = name;
            if (line.size() < 30) line.append(30-line.size(), ' ');
            line += value + (available ? "" : "  [unavailable]");
            recent_.Observe(index, line, baseline, now);
            settings += line + '\n';
            styles.append(line.size(), recent_.Bold(index) ? 'B' : 'A');
            styles += 'A';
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
        heading("\nDLSS Frame Generation\n");
        for (size_t i = 4; i < 18; ++i) check(i);
        choice(1, "FG multiplier", std::to_string(v.choices[1].index + 2) + "X");
        choice(2, "FG Off mode", v.choices[2].index < 0 ? "" : OffMode[v.choices[2].index]);
        heading("\nDXGI Presentation\n");
        for (size_t i = 18; i < 23; ++i) check(i);
        choice(3, "SyncInterval", std::to_string(v.choices[3].index));
        heading("\nController\n");
        choice(4, "Capture Mode", v.choices[4].index < 0 ? "" : Capture[v.choices[4].index]);
        check(23);
        ApplySettings(settings, styles);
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
