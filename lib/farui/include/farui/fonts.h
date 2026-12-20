#pragma once

#include <string>
#include <vector>

namespace farui {

// The installed fonts that a character grid can use: outlines with characters of one width, by name.
// current is there too, first of all if it is another one.
std::vector<std::wstring> fixed_fonts(const std::wstring& current = {});

} // namespace farui
