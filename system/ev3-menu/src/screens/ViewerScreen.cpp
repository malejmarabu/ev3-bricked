#include "screens/ViewerScreen.hpp"
#include "ScreenManager.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>

namespace ev3menu {

namespace {
constexpr int kVisibleLines = 9;
constexpr int kLineHeight = 10;
constexpr int kStartY = 25;
constexpr int kGutterX = 19;
constexpr int kVisibleCols = 22;
constexpr int kHorizStep = 4;
} // namespace

ViewerScreen::ViewerScreen(std::string title,
                           std::vector<std::string> lines,
                           std::string size_label)
    : title_(std::move(title)),
      lines_(std::move(lines)),
      size_label_(std::move(size_label)) {
    if (lines_.empty()) {
        lines_.emplace_back("(empty)");
    }
    for (const auto& line : lines_) {
        max_line_len_ = std::max(max_line_len_, static_cast<int>(line.size()));
    }
}

ViewerScreen::ViewerScreen(const std::filesystem::path& file_path)
    : title_(file_path.filename().string()) {
    if (title_.empty()) {
        title_ = file_path.string();
    }

    // A pipe or a device would never end and a big file does not fit in the memory.
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file_path, ec)) {
        size_label_ = "0B";
        lines_.emplace_back("(not a text file)");
        return;
    }
    const auto size = std::filesystem::file_size(file_path, ec);
    size_label_ = ec ? "0B" : format_size(size);

    std::ifstream in(file_path, std::ios::binary);
    if (!in.is_open()) {
        lines_.emplace_back("(unable to open file)");
        return;
    }
    constexpr size_t kMaxBytes = 64 * 1024, kMaxLines = 500;
    std::string text(kMaxBytes, '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<size_t>(in.gcount()));

    std::istringstream content(text);
    for (std::string line; lines_.size() < kMaxLines && std::getline(content, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string clean;
        clean.reserve(line.size());
        for (const char ch : line) {
            if (ch == '\t') clean += "  "; // short tabs, the display is small
            else clean += ch;
        }
        max_line_len_ = std::max(max_line_len_, static_cast<int>(clean.size()));
        lines_.push_back(std::move(clean));
    }
    if (lines_.empty()) lines_.emplace_back("(empty file)");
    else if (!content.eof() || text.size() == kMaxBytes) lines_.emplace_back("(only the beginning)");
}

std::string ViewerScreen::format_size(std::uintmax_t bytes) {
    char buf[32];
    if (bytes < 1024) {
        std::snprintf(buf, sizeof(buf), "%lluB", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024 * 1024) {
        std::snprintf(buf, sizeof(buf), "%.1fK", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%.1fM", static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    return buf;
}

void ViewerScreen::draw(Canvas& canvas) {
    // Header with back indicator and title
    canvas.text("<", 4, 13, true);
    canvas.text(title_, 11, 13, true, 141);
    canvas.rect(0, 22, LCD_WIDTH, 1, true);

    // RO badge
    canvas.round_rect(156, 12, 18, 9, 1, true);
    canvas.text("RO", 159, 13, true);

    // Line number gutter divider
    canvas.rect(kGutterX, 23, 1, 93, true);

    const int total_lines = static_cast<int>(lines_.size());
    for (int i = 0; i < kVisibleLines; ++i) {
        int line_idx = top_line_ + i;
        if (line_idx >= total_lines) break;

        int ly = kStartY + i * kLineHeight;
        char num_buf[8];
        int display_num = (line_idx + 1) % 100;
        std::snprintf(num_buf, sizeof(num_buf), "%02d", display_num);
        canvas.text(num_buf, 4, ly, true);

        const std::string& raw = lines_[line_idx];
        if (left_col_ < static_cast<int>(raw.size())) {
            std::string_view slice(raw.data() + left_col_, raw.size() - left_col_);
            canvas.text(slice, kGutterX + 4, ly, true, 174 - kGutterX - 6);
        }
    }

    // Vertical scrollbar
    if (total_lines > kVisibleLines) {
        constexpr int sb_x = 175;
        constexpr int sb_y = 24;
        constexpr int sb_h = 91;
        for (int y = sb_y; y < sb_y + sb_h; y += 2) {
            canvas.px(sb_x, y, true);
        }
        int thumb_h = std::max(6, (kVisibleLines * sb_h) / total_lines);
        int max_top = std::max(1, total_lines - kVisibleLines);
        int thumb_y = sb_y + (top_line_ * (sb_h - thumb_h)) / max_top;
        canvas.rect(sb_x - 1, thumb_y, 2, thumb_h, true);
    }

    // Footer bar
    canvas.rect(0, 117, LCD_WIDTH, 1, true);
    std::string pos_info = "L" + std::to_string(top_line_ + 1) + "/" + std::to_string(total_lines);
    canvas.text(pos_info, 4, 119, true);

    if (left_col_ > 0) {
        canvas.text("+" + std::to_string(left_col_) + "c", 64, 119, true);
    }

    if (!size_label_.empty()) {
        int sz_w = canvas.measure_text(size_label_);
        canvas.text(size_label_, 174 - sz_w, 119, true);
    }
}

bool ViewerScreen::on_key(Key key) {
    const int max_top = std::max(0, static_cast<int>(lines_.size()) - kVisibleLines);
    const int max_left = std::max(0, max_line_len_ - kVisibleCols);

    switch (key) {
        case Key::Up:
            top_line_ = std::max(0, top_line_ - 1);
            return true;
        case Key::Down:
            top_line_ = std::min(max_top, top_line_ + 1);
            return true;
        case Key::Left:
            left_col_ = std::max(0, left_col_ - kHorizStep);
            return true;
        case Key::Right:
            left_col_ = std::min(max_left, left_col_ + kHorizStep);
            return true;
        case Key::Escape:
        case Key::Enter:
            ScreenManager::instance().pop_screen();
            return true;
        default:
            return false;
    }
}

} // namespace ev3menu
