#pragma once

#include "../Common/FgInputStatusPresentation.h"
#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Table.H>
#include <FL/fl_draw.H>
#include <algorithm>

namespace Rpr {
namespace FgPresentation = ReflexProbeFgInputPresentation;

// The input report is a small, bounded table, not an append-only text buffer.
// FLTK draws only visible cells; report updates never change the scroll
// position when the row count is unchanged.
class FgInputsTable : public Fl_Table {
public:
    FgInputsTable(int X, int Y, int W, int H, const FgPresentation::View& view)
        : Fl_Table(X, Y, W, H), view_(view)
    {
        cols(static_cast<int>(FgPresentation::kColumnCount));
        row_header(0);
        col_header(1);
        col_header_height(24);
        row_resize(0);
        col_resize(0);
        end();
        LayoutColumns(W);
    }

    void Update()
    {
        const int count = static_cast<int>(view_.Rows().size());
        if (rows() != count) {
            rows(count);
            row_height_all(20);
        }
        redraw();
    }

    void resize(int X, int Y, int W, int H) override
    {
        Fl_Table::resize(X, Y, W, H);
        LayoutColumns(W);
    }

protected:
    void draw_cell(TableContext context, int R, int C, int X, int Y, int W, int H) override
    {
        if (C < 0 || static_cast<size_t>(C) >= FgPresentation::kColumnCount) return;
        const auto column = static_cast<size_t>(C);
        if (context == CONTEXT_COL_HEADER) {
            fl_push_clip(X, Y, W, H);
            fl_draw_box(FL_THIN_UP_BOX, X, Y, W, H, FL_BACKGROUND_COLOR);
            fl_color(FL_FOREGROUND_COLOR);
            fl_font(FL_HELVETICA, 13);
            fl_draw(FgPresentation::kColumnNames[column], X + 4, Y, W - 8, H,
                FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
            fl_pop_clip();
        } else if (context == CONTEXT_CELL && R >= 0 &&
            static_cast<size_t>(R) < view_.Rows().size()) {
            const auto& row = view_.Rows()[static_cast<size_t>(R)];
            fl_push_clip(X, Y, W, H);
            fl_color(row.section ? FL_BACKGROUND_COLOR : FL_BACKGROUND2_COLOR);
            fl_rectf(X, Y, W, H);
            fl_color(FL_FOREGROUND_COLOR);
            fl_font(row.section && column == 0 ? FL_HELVETICA_BOLD : FL_HELVETICA, 13);
            fl_draw(row.cells[column].c_str(), X + 4, Y, W - 8, H,
                FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
            fl_color(FL_DARK3);
            fl_line(X + W - 1, Y, X + W - 1, Y + H - 1);
            fl_pop_clip();
        }
    }

private:
    const FgPresentation::View& view_;

    void LayoutColumns(int width)
    {
        // Fit at the existing minimum window width, even if more viewports
        // make the vertical scrollbar necessary. Reserve its width so rows
        // arriving or disappearing cannot trigger horizontal scrolling.
        constexpr int preferred[] = {168, 150, 95, 150, 111};
        constexpr int total = 674;
        const int available = std::max(0, width - Fl::box_dw(box()) -
            Fl::box_dw(table_box()) - Fl::scrollbar_size() - 2);
        const int fitted = std::min(available, total);
        int prefix = 0;
        for (size_t i = 0; i < FgPresentation::kColumnCount; ++i) {
            const int index = static_cast<int>(i);
            const int previous = prefix;
            prefix += preferred[i];
            // Use cumulative rounding so the columns cannot exceed the
            // available width. Give larger windows' surplus to Input.
            const int desired = fitted * prefix / total - fitted * previous / total +
                (i == 0 ? available - fitted : 0);
            if (col_width(index) != desired) col_width(index, desired);
        }
    }
};

class FgInputsPane : public Fl_Group {
public:
    FgInputsPane(int X, int Y, int W, int H) : Fl_Group(X, Y, W, H, "FG Inputs")
    {
        box(FL_FLAT_BOX);
        color(FL_BACKGROUND_COLOR);
        begin();
        summary_ = new Fl_Box(X, Y, W, kSummaryHeight, "Disconnected");
        summary_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
        summary_->labelsize(13);
        table_ = new FgInputsTable(X, Y + kSummaryHeight, W, std::max(1, H - kSummaryHeight), view_);
        end();
        resizable(nullptr);
    }

    void SetReport(const FgPresentation::Model::Report& report)
    {
        if (view_.SetReport(report)) Update();
    }
    void SetMessage(const char* message)
    {
        if (view_.SetMessage(message)) Update();
    }

    void resize(int X, int Y, int W, int H) override
    {
        Fl_Widget::resize(X, Y, W, H);
        summary_->resize(X, Y, W, kSummaryHeight);
        table_->resize(X, Y + kSummaryHeight, W, std::max(1, H - kSummaryHeight));
        init_sizes();
    }

private:
    static constexpr int kSummaryHeight = 26;
    FgPresentation::View view_;
    Fl_Box* summary_ = nullptr;
    FgInputsTable* table_ = nullptr;

    void Update()
    {
        summary_->copy_label(view_.Summary().c_str());
        table_->Update();
    }
};
} // namespace Rpr
