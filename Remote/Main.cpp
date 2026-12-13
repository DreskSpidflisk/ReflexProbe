#include "Connection.h"
#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Input.H>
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

class ClientWindow {
public:
    ClientWindow() : window_(740, 620, "ReflexProbe Remote") {
        window_.begin();
        host_ = new Fl_Input(62, 10, 144, 26, "IPv4:");
        host_->value("127.0.0.1");
        host_->maximum_size(31);
        port_ = new Fl_Input(250, 10, 64, 26, "Port:");
        port_->value("52191");
        port_->maximum_size(15);
        button_ = new Fl_Button(326, 10, 104, 26, "Connect");
        status_ = new Fl_Box(442, 10, 286, 26, "Disconnected");
        status_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
        auto* heading = new Fl_Box(12, 44, 716, 22, "Operational state");
        heading->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
        auto* labels = new Fl_Text_Display(12, 68, 716, 116);
        labels->buffer(&labels_);
        labels->textsize(14);
        labels->wrap_mode(Fl_Text_Display::WRAP_AT_BOUNDS, 0);
        auto* settingsHeading = new Fl_Box(12, 190, 716, 22, "Controller configuration | read-only");
        settingsHeading->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
        auto* settings = new Fl_Text_Display(12, 214, 716, 394);
        settings->buffer(&settings_);
        settings->textfont(FL_COURIER);
        settings->textsize(13);
        window_.end();
        window_.resizable(settings);
        window_.size_range(620, 430);
        button_->callback(Toggle, this);
        window_.callback(Close, this);
        labels_.text("No snapshot received.");
        settings_.text("Connect to a ReflexProbe controller in Listening Mode. LAN connections require local approval.");
    }
    ~ClientWindow() { Fl::remove_timeout(Tick, this); }
    void Show() { window_.show(); }
private:
    Rpr::Connection connection_;
    Rpr::Snapshot snapshot_;
    Fl_Text_Buffer labels_, settings_;
    Fl_Double_Window window_;
    Fl_Input* host_ = nullptr;
    Fl_Input* port_ = nullptr;
    Fl_Button* button_ = nullptr;
    Fl_Box* status_ = nullptr;
    bool haveSnapshot_ = false, stale_ = false;
    std::string labelText_, settingText_, statusText_;

    void RefreshStatus() {
        std::string text = connection_.Status();
        if (haveSnapshot_ && stale_) text += " | state stale";
        if (text != statusText_) { statusText_ = text; status_->copy_label(text.c_str()); }
        if (connection_.Active()) { host_->deactivate(); port_->deactivate(); }
        else { host_->activate(); port_->activate(); }
        const char* caption = connection_.Active() ? "Disconnect" : "Connect";
        if (std::string(button_->label()) != caption) button_->copy_label(caption);
    }
    void Render() {
        const auto& v = snapshot_;
        std::string labels = std::string("Acquisition: ") + Acquisition[v.acquisition] + '\n';
        for (size_t i = 1; i < v.texts.size(); ++i) labels += v.texts[i] + '\n';
        if (labels != labelText_) { labelText_ = labels; labels_.text(labels.c_str()); }
        std::string settings;
        auto row = [&](const char* name, const std::string& value, bool available) {
            settings += name;
            const size_t length = std::char_traits<char>::length(name);
            if (length < 30) settings.append(30-length, ' ');
            settings += value + (available ? "" : "  [unavailable]") + '\n';
        };
        auto check = [&](size_t i) { row(Checks[i], v.checks[i].checked ? "On" : "Off", v.checks[i].available); };
        auto choice = [&](size_t i, const char* name, const std::string& value) {
            row(name, v.choices[i].index < 0 ? "(none)" : value, v.choices[i].available);
        };
        settings += "NVIDIA Reflex\n";
        for (size_t i = 0; i < 4; ++i) check(i);
        const int refreshIndex = v.choices[0].index;
        const uint32_t hz = refreshIndex < 0 ? 0 : v.refreshChoices[static_cast<size_t>(refreshIndex)];
        choice(0, "Refresh preset", hz ? std::to_string(hz) + " Hz" : "Custom");
        row("FPS edit text", v.texts[0], v.fpsAvailable);
        settings += "\nDLSS Frame Generation\n";
        for (size_t i = 4; i < 18; ++i) check(i);
        choice(1, "FG multiplier", std::to_string(v.choices[1].index + 2) + "X");
        choice(2, "FG Off mode", v.choices[2].index < 0 ? "" : OffMode[v.choices[2].index]);
        settings += "\nDXGI Presentation\n";
        for (size_t i = 18; i < 23; ++i) check(i);
        choice(3, "SyncInterval", std::to_string(v.choices[3].index));
        settings += "\nController\n";
        choice(4, "Capture Mode", v.choices[4].index < 0 ? "" : Capture[v.choices[4].index]);
        check(23);
        if (settings != settingText_) { settingText_ = settings; settings_.text(settings.c_str()); }
    }
    static void Tick(void* data) {
        auto& self = *static_cast<ClientWindow*>(data);
        bool updated = false;
        const bool active = self.connection_.Poll(self.snapshot_, updated);
        if (updated) { self.haveSnapshot_ = true; self.stale_ = false; self.Render(); }
        if (!active) self.stale_ = self.haveSnapshot_;
        self.RefreshStatus();
        if (active) Fl::repeat_timeout(0.05, Tick, data);
    }
    static void Toggle(Fl_Widget*, void* data) {
        auto& self = *static_cast<ClientWindow*>(data);
        Fl::remove_timeout(Tick, data);
        self.stale_ = self.haveSnapshot_;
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
