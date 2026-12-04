#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace rex {
class Runtime;
namespace system::util {
class XdbfGameData;
}  // namespace system::util
}  // namespace rex

namespace rehatched {

// Called from RenutApp::OnPostLoadXexImage(): writes the loaded title's
// achievement catalog where PortZone looks for it, next to the runtime's own
// achievements/<TitleID>.toml unlock file.
void WritePortZoneAchievementNames(rex::Runtime* runtime);

// The two halves on their own, so app/tests/portzone_achievements_test.cpp can
// reach them with no live Runtime behind them.

// The catalog, as the contents of PortZone's names.toml. Empty when the title
// carries no achievement table; `achievement_count`, when given, takes how
// many were written.
std::string BuildPortZoneAchievementNames(const rex::system::util::XdbfGameData& db,
                                          uint32_t title_id,
                                          std::size_t* achievement_count = nullptr);

// Puts `contents` at <directory>/names.toml, through a temp file renamed over
// the old one, and writes nothing at all when the file already holds exactly
// it. False when the file is not in place afterwards.
bool WritePortZoneAchievementNamesFile(const std::filesystem::path& directory,
                                       const std::string& contents);

}  // namespace rehatched
