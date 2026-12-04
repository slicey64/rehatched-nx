// Adapted from WriteNamesLocked() in masagrator's fnxf_xiii achievement popup
// (GPL-3.0): https://github.com/recomp-nx/fnxf_xiii/blob/main/app/src/renut_engine/gpu/backend/achievement_popup.cpp

#include "portzone_achievements.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

#include <fmt/format.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/util/xdbf_utils.h>
#include <rex/system/xcontent.h>

namespace rehatched {
namespace {

struct AchievementLanguage {
  std::string_view name;
  rex::system::XLanguage id;
};

constexpr std::array kLanguages = {
    AchievementLanguage{"english", rex::system::XLanguage::kEnglish},
    AchievementLanguage{"german", rex::system::XLanguage::kGerman},
    AchievementLanguage{"french", rex::system::XLanguage::kFrench},
    AchievementLanguage{"spanish", rex::system::XLanguage::kSpanish},
    AchievementLanguage{"italian", rex::system::XLanguage::kItalian},
};

std::string TomlString(std::string_view value) {
  std::string escaped;
  escaped.reserve(value.size() + 2);
  escaped.push_back('"');
  for (const unsigned char character : value) {
    switch (character) {
      case '\b':
        escaped += "\\b";
        break;
      case '\t':
        escaped += "\\t";
        break;
      case '\n':
        escaped += "\\n";
        break;
      case '\f':
        escaped += "\\f";
        break;
      case '\r':
        escaped += "\\r";
        break;
      case '"':
        escaped += "\\\"";
        break;
      case '\\':
        escaped += "\\\\";
        break;
      default:
        if (character < 0x20 || character == 0x7F) {
          escaped += fmt::format("\\u{:04X}", static_cast<unsigned int>(character));
        } else {
          escaped.push_back(static_cast<char>(character));
        }
        break;
    }
  }
  escaped.push_back('"');
  return escaped;
}

// True when the file already holds exactly these bytes: the SD card is not
// written at all on the starts after the first.
bool FileHasContents(const std::filesystem::path& path, const std::string& contents) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }
  std::ostringstream existing;
  existing << file.rdbuf();
  return file.good() && existing.str() == contents;
}

}  // namespace

std::string BuildPortZoneAchievementNames(const rex::system::util::XdbfGameData& db,
                                          uint32_t title_id, std::size_t* achievement_count) {
  const auto achievements = db.GetAchievements();
  if (achievement_count) {
    *achievement_count = achievements.size();
  }
  if (achievements.empty()) {
    // No XACH table: PortZone keeps its own fallback (the unlock count alone)
    // rather than reading a catalog that lists nothing.
    return {};
  }

  std::string contents = fmt::format("title_id = \"{:08X}\"\n\n", title_id);
  for (const auto& achievement : achievements) {
    contents += fmt::format("[[achievements]]\nid = {}\ngamerscore = {}\nflags = {}\n",
                            static_cast<uint16_t>(achievement.id),
                            static_cast<uint16_t>(achievement.gamerscore),
                            static_cast<uint32_t>(achievement.flags));

    for (const auto& language : kLanguages) {
      // A language the game does not ship has no string table: writing the
      // title's default language under its name would pass English off as a
      // translation. Left out, PortZone picks its own fallback.
      if (db.title(language.id).empty()) {
        continue;
      }
      const auto label = db.GetStringTableEntry(language.id, achievement.label_id);
      const auto description = db.GetStringTableEntry(language.id, achievement.description_id);
      const auto locked = db.GetStringTableEntry(language.id, achievement.unachieved_id);
      contents += fmt::format("label_{} = {}\ndescription_{} = {}\nlocked_{} = {}\n",
                              language.name, TomlString(label), language.name,
                              TomlString(description), language.name, TomlString(locked));
    }
    contents.push_back('\n');
  }
  return contents;
}

bool WritePortZoneAchievementNamesFile(const std::filesystem::path& directory,
                                       const std::string& contents) {
  const auto path = directory / "names.toml";
  if (FileHasContents(path, contents)) {
    REXLOG_DEBUG("PortZone achievement names: {} is up to date", path.string());
    return true;
  }

  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) {
    REXLOG_WARN("PortZone achievement names: cannot create {}: {}", directory.string(),
                error.message());
    return false;
  }

  // Written whole, then renamed over the old file: a crash or a power-off mid
  // write leaves the player's existing names.toml intact, not a truncated one.
  auto temp_path = path;
  temp_path += ".tmp";
  {
    std::ofstream file(temp_path, std::ios::binary | std::ios::trunc);
    if (!file) {
      REXLOG_WARN("PortZone achievement names: cannot write {}", temp_path.string());
      return false;
    }
    file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    file.close();
    if (!file) {
      REXLOG_WARN("PortZone achievement names: failed writing {}", temp_path.string());
      std::filesystem::remove(temp_path, error);
      return false;
    }
  }

  // Horizon's rename does not replace an existing file.
  std::filesystem::remove(path, error);
  std::filesystem::rename(temp_path, path, error);
  if (error) {
    REXLOG_WARN("PortZone achievement names: cannot rename {} to {}: {}", temp_path.string(),
                path.string(), error.message());
    std::filesystem::remove(temp_path, error);
    return false;
  }
  return true;
}

void WritePortZoneAchievementNames(rex::Runtime* runtime) {
  if (!runtime || !runtime->kernel_state() || runtime->user_data_root().empty()) {
    return;
  }

  const auto* kernel_state = runtime->kernel_state();
  const auto db = kernel_state->title_xdbf();
  if (!db.is_valid()) {
    REXLOG_WARN("PortZone achievement names: title XDBF is unavailable");
    return;
  }

  std::size_t achievement_count = 0;
  const auto contents = BuildPortZoneAchievementNames(db, kernel_state->title_id(),
                                                      &achievement_count);
  if (contents.empty()) {
    return;
  }

  const auto directory = runtime->user_data_root() / "achievements";
  if (WritePortZoneAchievementNamesFile(directory, contents)) {
    REXLOG_DEBUG("PortZone achievement names: {} entries in {}", achievement_count,
                 (directory / "names.toml").string());
  }
}

}  // namespace rehatched
