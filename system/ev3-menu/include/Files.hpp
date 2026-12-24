#ifndef EV3_MENU_FILES_HPP
#define EV3_MENU_FILES_HPP

#include <filesystem>
#include <vector>

namespace ev3menu {

// Everything in a directory. A damaged card or a process that has just ended makes the list
// shorter; the iterator of the library would throw.
inline std::vector<std::filesystem::directory_entry> list_directory(const std::filesystem::path& dir) {
    std::vector<std::filesystem::directory_entry> entries;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(*it);
    return entries;
}

} // namespace ev3menu

#endif // EV3_MENU_FILES_HPP
