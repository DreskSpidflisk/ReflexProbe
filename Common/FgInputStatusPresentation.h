#pragma once

#include "FgInputStatus.h"
#include <array>
#include <string>
#include <vector>

namespace ReflexProbeFgInputPresentation {
namespace Model = ReflexProbeFgInputStatus;

inline constexpr size_t kColumnCount = 5;
inline constexpr const char* kColumnNames[kColumnCount] = {
    "Input", "Game", "Game lifetime", "Effective", "Effective lifetime"
};
struct Row {
    std::array<std::string, kColumnCount> cells{};
    bool section = false;
};

inline std::string StateText(const Model::Value& value)
{
    const char* name = "Unknown";
    switch (value.state) {
    case Model::State::Game: name = "Game"; break;
    case Model::State::ExplicitNull: name = "No native pointer"; break;
    case Model::State::Synthetic: name = "Synthetic"; break;
    case Model::State::TagOnly: name = "Tag only"; break;
    case Model::State::Unknown: break;
    }
    return value.stale ? std::string(name) + " (stale)" : name;
}

inline const char* LifetimeText(Model::Lifetime lifetime)
{
    switch (lifetime) {
    case Model::Lifetime::OnlyNow: return "Only now";
    case Model::Lifetime::UntilEvaluate: return "Until evaluate";
    case Model::Lifetime::UntilPresent: return "Until present";
    default: return "-";
    }
}

inline bool Same(const Model::Value& a, const Model::Value& b)
{
    return a.state == b.state && a.lifetime == b.lifetime && a.stale == b.stale;
}
inline bool Same(const Model::Pair& a, const Model::Pair& b)
{
    return Same(a.game, b.game) && Same(a.effective, b.effective);
}
inline bool Same(const Model::Report& a, const Model::Report& b)
{
    if (a.activity != b.activity || a.observationGap != b.observationGap ||
        a.viewportOverflow != b.viewportOverflow || a.count != b.count ||
        !Same(a.frameToken, b.frameToken)) return false;
    for (size_t i = 0; i < a.count && i < Model::kMaxViewports; ++i) {
        const auto& x = a.viewports[i];
        const auto& y = b.viewports[i];
        if (x.id != y.id || x.fgOptionsSeen != y.fgOptionsSeen ||
            x.frameKnown != y.frameKnown || x.frameTagsSeen != y.frameTagsSeen ||
            x.legacyTagsSeen != y.legacyTagsSeen || !Same(x.constants, y.constants)) return false;
        for (size_t j = 0; j < Model::kResourceCount; ++j)
            if (!Same(x.frameTags[j], y.frameTags[j]) || !Same(x.legacyTags[j], y.legacyTags[j]))
                return false;
    }
    return true;
}

// UI-only projection. Nothing here runs in the injected DLL; callers update
// on presentation demand and unchanged reports neither format nor allocate.
class View {
public:
    const std::string& Summary() const { return summary_; }
    const std::vector<Row>& Rows() const { return rows_; }

    bool SetMessage(const char* message)
    {
        if (!haveReport_ && summary_ == message) return false;
        haveReport_ = false;
        rows_.clear();
        summary_ = message;
        return true;
    }

    bool SetReport(const Model::Report& report)
    {
        if (haveReport_ && Same(last_, report)) return false;
        last_ = report;
        haveReport_ = true;
        rows_.clear();
        switch (report.activity) {
        case Model::Activity::Disabled: summary_ = "FG Input Status disabled"; break;
        case Model::Activity::Waiting: summary_ = "Waiting for FG inputs"; break;
        case Model::Activity::Observed: summary_ = "FG inputs observed"; break;
        }
        if (report.observationGap) summary_ += " | Observation gap";
        if (report.viewportOverflow) summary_ += " | Viewport limit reached";
        if (report.activity != Model::Activity::Observed) return true;
        Section("Process-wide");
        Input("Frame token", report.frameToken);
        for (size_t i = 0; i < report.count && i < Model::kMaxViewports; ++i) {
            const auto& viewport = report.viewports[i];
            Section("Viewport " + std::to_string(viewport.id),
                viewport.fgOptionsSeen ? "FG options seen" : "No FG options seen");
            Input(viewport.frameKnown ? "Constants (frame)" : "Constants", viewport.constants);
            if (viewport.frameTagsSeen || viewport.frameKnown || !viewport.legacyTagsSeen) {
                Section(viewport.frameTagsSeen ? "Frame tags" : "Frame tags (not observed)");
                Resources(viewport.frameTags);
            }
            if (viewport.legacyTagsSeen) {
                Section("Legacy tags (latest)");
                Resources(viewport.legacyTags);
            }
        }
        return true;
    }

private:
    bool haveReport_ = false;
    Model::Report last_{};
    std::string summary_;
    std::vector<Row> rows_;

    void Section(const std::string& title, const char* detail = "")
    {
        rows_.push_back({{title, detail, "", "", ""}, true});
    }
    void Input(const char* name, const Model::Pair& pair)
    {
        rows_.push_back({{name, StateText(pair.game), LifetimeText(pair.game.lifetime),
            StateText(pair.effective), LifetimeText(pair.effective.lifetime)}, false});
    }
    void Resources(const Model::Pair (&pairs)[Model::kResourceCount])
    {
        for (size_t i = 0; i < Model::kResourceCount; ++i)
            Input(Model::kResourceNames[i], pairs[i]);
    }
};
} // namespace ReflexProbeFgInputPresentation
