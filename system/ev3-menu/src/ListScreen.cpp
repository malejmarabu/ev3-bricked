#include "ListScreen.hpp"
#include "ScreenManager.hpp"
#include <algorithm>
#include <cmath>

namespace ev3menu {

ListScreen::ListScreen(std::string title, bool is_home)
    : title_(std::move(title)), is_home_(is_home) {}

void ListScreen::set_items(std::vector<MenuItem> items) {
    // New rows can appear while somebody is choosing: the cursor stays at its item.
    if (selected_idx_ < static_cast<int>(items_.size())) {
        const auto& old = items_[static_cast<size_t>(selected_idx_)];
        int best = -1;
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const auto& item = items[static_cast<size_t>(i)];
            if (item.label == old.label && item.kind == old.kind &&
                (best < 0 || std::abs(i - selected_idx_) < std::abs(best - selected_idx_))) best = i;
        }
        if (best >= 0) {
            // at the same place of the screen, unless the list is at its start
            if (top_visible_idx_ > 0) top_visible_idx_ = std::max(0, top_visible_idx_ + best - selected_idx_);
            selected_idx_ = best;
        }
    }
    items_ = std::move(items);
    if (selected_idx_ >= static_cast<int>(items_.size())) {
        selected_idx_ = std::max(0, static_cast<int>(items_.size()) - 1);
    }
}

void ListScreen::draw_header(Canvas& canvas, const std::string& text, bool has_back) {
    int x = 4;
    if (has_back) {
        canvas.text("<", x, 14, true);
        x += 7;
    }
    canvas.text(text, x, 14, true, 150 - x);
    canvas.rect(0, 23, LCD_WIDTH, 1, true);
}

void ListScreen::draw(Canvas& canvas) {
    if (!is_home_) {
        draw_header(canvas, title_, true);
    }

    const int row_h = 14;
    const int list_top = is_home_ ? 14 : 25;
    const int vis_rows = is_home_ ? 8 : 7;
    const int total_items = static_cast<int>(items_.size());

    if (selected_idx_ < top_visible_idx_) {
        top_visible_idx_ = selected_idx_;
    }
    if (selected_idx_ >= top_visible_idx_ + vis_rows) {
        top_visible_idx_ = selected_idx_ - vis_rows + 1;
    }

    bool has_scroll = total_items > vis_rows;
    int content_w = has_scroll ? 170 : 174;

    for (int r = 0; r < vis_rows; ++r) {
        int idx = top_visible_idx_ + r;
        if (idx >= total_items) break;

        const auto& it = items_[idx];
        int ry = list_top + r * row_h;
        bool is_sel = (idx == selected_idx_);
        int text_y = ry + 3;

        if (is_sel) {
            canvas.round_rect(2, ry, content_w, row_h - 1, 2, true);
        }

        int left_x = 6;
        if (!it.icon.empty()) {
            canvas.icon7(it.icon, 5, text_y, true);
            left_x = 15;
        }

        int right_w = 0;
        if (it.kind == ItemKind::Toggle) {
            int sw_x = content_w - 19, sw_y = ry + 2;
            canvas.round_rect(sw_x, sw_y, 16, 9, 2, true);
            bool state = it.bool_val ? *it.bool_val : false;
            if (state) {
                canvas.fill_round_rect(sw_x + 2, sw_y + 2, 12, 5, 1, true);
                canvas.rect(sw_x + 9, sw_y + 3, 4, 3, false);
            } else {
                canvas.rect(sw_x + 3, sw_y + 3, 4, 3, true);
            }
            right_w = 23;
        } else if (it.kind == ItemKind::Slider) {
            int cur_v = it.int_val ? *it.int_val : 0;
            std::string val_str = std::to_string(cur_v) + it.unit;
            int vw = canvas.measure_text(val_str);
            int bar_w = 24;
            int bar_x = content_w - vw - bar_w - 7;
            int bar_y = ry + 4;
            canvas.round_rect(bar_x, bar_y, bar_w, 5, 1, true);
            int fill_w = 0;
            if (it.max_val > it.min_val) {
                fill_w = static_cast<int>(std::round(((float)(cur_v - it.min_val) / (it.max_val - it.min_val)) * (bar_w - 2)));
            }
            if (fill_w > 0) canvas.rect(bar_x + 1, bar_y + 1, fill_w, 3, true);
            canvas.text(val_str, content_w - vw - 3, text_y, true);
            right_w = vw + bar_w + 11;
        } else if (it.kind == ItemKind::Choice) {
            std::string val_str = it.choice_val ? *it.choice_val : "";
            int vw = canvas.measure_text(val_str);
            int pill_w = vw + 8;
            int pill_x = content_w - pill_w - 3;
            canvas.round_rect(pill_x, ry + 1, pill_w, 11, 2, true);
            canvas.text(val_str, pill_x + 4, text_y, true);
            right_w = pill_w + 7;
        } else {
            std::string v_str;
            if (it.kind == ItemKind::Nav) {
                v_str = it.value_str.empty() ? ">" : it.value_str;
            } else {
                v_str = it.value_str;
            }

            if (!v_str.empty()) {
                right_w = canvas.measure_text(v_str) + 7;
                canvas.text(v_str, content_w - right_w + 3, text_y, true);
            }
        }

        int max_label_w = content_w - right_w - left_x;
        canvas.text(it.label, left_x, text_y, true, max_label_w);
    }

    if (has_scroll) {
        int sb_x = 174, sb_y = list_top, sb_h = vis_rows * row_h;
        if (top_visible_idx_ > 0) {
            for (int dy = 0; dy < 3; ++dy) {
                canvas.rect(sb_x + 1 - dy, sb_y + dy, 1 + 2 * dy, 1, true);
            }
        }
        if (top_visible_idx_ + vis_rows < total_items) {
            for (int dy = 0; dy < 3; ++dy) {
                canvas.rect(sb_x + 1 - dy, sb_y + sb_h - 1 - dy, 1 + 2 * dy, 1, true);
            }
        }
        int tr_y = sb_y + 5;
        int tr_h = std::max(10, sb_h - 10);
        for (int y = tr_y; y < tr_y + tr_h; y += 2) canvas.px(sb_x + 1, y, true);
        int thumb_h = std::max(6, (vis_rows * tr_h) / total_items);
        int thumb_y = tr_y + (top_visible_idx_ * (tr_h - thumb_h)) / std::max(1, total_items - vis_rows);
        canvas.fill_round_rect(sb_x, thumb_y, 3, thumb_h, 1, true);
    }
}

// The action may replace the items, so it must not run from inside of one.
static void run(const MenuItem& item) {
    if (const auto action = item.on_action) action();
}

bool ListScreen::on_key(Key key) {
    if (items_.empty()) {
        if (key == Key::Escape && !is_home_) {
            ScreenManager::instance().pop_screen();
            return true;
        }
        return false;
    }

    const int total = static_cast<int>(items_.size());

    if (key == Key::Up) {
        selected_idx_ = (selected_idx_ + total - 1) % total;
        return true;
    }
    if (key == Key::Down) {
        selected_idx_ = (selected_idx_ + 1) % total;
        return true;
    }
    if (key == Key::Escape) {
        if (is_home_) {
            ScreenManager::instance().open_power_modal();
        } else {
            ScreenManager::instance().pop_screen();
        }
        return true;
    }

    auto& it = items_[selected_idx_];
    int d = (key == Key::Left) ? -1 : ((key == Key::Right) ? 1 : 0);

    if (it.kind == ItemKind::Toggle && (d != 0 || key == Key::Enter)) {
        if (it.bool_val) *it.bool_val = !(*it.bool_val);
        ScreenManager::instance().config().save();
        run(it);
        return true;
    }

    if (it.kind == ItemKind::Choice) {
        if (key == Key::Enter) {
            // HTML v7: pressing Enter on a choice item opens the selection modal list!
            ScreenManager::instance().open_choice_modal(it.choice_val, it.options, it.on_action);
            return true;
        }
        if (d != 0) {
            // Left/Right arrow cycling
            if (it.choice_val && !it.options.empty()) {
                auto cur_it = std::find(it.options.begin(), it.options.end(), *it.choice_val);
                int idx = (cur_it != it.options.end()) ? std::distance(it.options.begin(), cur_it) : 0;
                idx = (idx + d + static_cast<int>(it.options.size())) % static_cast<int>(it.options.size());
                *it.choice_val = it.options[idx];
                ScreenManager::instance().config().save();
                run(it);
            }
            return true;
        }
    }

    if (it.kind == ItemKind::Slider && d != 0) {
        if (it.int_val) {
            *it.int_val = std::min(it.max_val, std::max(it.min_val, *it.int_val + d * it.step));
            ScreenManager::instance().config().save();
            run(it);
        }
        return true;
    }

    if (key == Key::Enter && (it.kind == ItemKind::Action || it.kind == ItemKind::Nav) && it.on_action) {
        run(it);
        return true;
    }

    return false;
}

} // namespace ev3menu
