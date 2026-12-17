#pragma once
#include <string>

namespace ral {
// Editor thread only. No credentials in project state or the preferences file.
std::string loadToken(const std::string& origin);
bool saveToken(const std::string& origin, const std::string& token);
}
