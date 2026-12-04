// rehatched-nx: app/src/portzone_achievements.cpp against a synthetic title XDBF, off the console and with no game
// data. Builds a database by hand (XSTC default language, an XACH achievement table, XSTR string tables for English
// and German only), runs the real rex::system::util::XdbfGameData parser over it, and checks the names.toml the port
// writes for PortZone (github.com/JohnUzoka/portzone-nx, issue #2): the format, the escaping, the languages the game
// does not ship, and the atomic write. Prints each check and exits non-zero on a failure.
//
// Built and run by tools/run_portzone_test.sh, which needs a C++23 host compiler and nothing else: no cmake,
// no devkitPro and no copy of the game.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <rex/logging/types.h>
#include <rex/system/kernel_state.h>
#include <rex/system/util/xdbf_utils.h>
#include <toml++/toml.hpp>

#include "portzone_achievements.h"

// --- The logging the port calls, with no logging subsystem behind it -------
// REX_LOG_IMPL asks for the category's logger and does nothing when there is
// none, so a null logger silences every REXLOG_* in the code under test.
namespace rex {
LogCategoryId RegisterLogCategory(const char*) { return LogCategoryId{0}; }
spdlog::logger* GetLoggerRaw(LogCategoryId) { return nullptr; }
}  // namespace rex

// --- The kernel the port asks for the loaded title ------------------------
// WritePortZoneAchievementNames(Runtime*) reads these two; the test drives the
// halves under it directly, so they only have to link, never run. Standing up
// a KernelState would mean a runtime, guest memory and a real XEX.
namespace rex::system {
util::XdbfGameData KernelState::title_xdbf() const { return util::XdbfGameData(nullptr, 0); }
uint32_t KernelState::title_id() const { return 0; }
}  // namespace rex::system

namespace {

int g_failures = 0;

void Check(bool ok, std::string_view what) {
  std::printf("  %-62s %s\n", std::string(what).c_str(), ok ? "ok" : "FAILED");
  if (!ok) ++g_failures;
}

// --- A synthetic XDBF -----------------------------------------------------
// Big endian, as the 360 wrote it: the parser reads rex::be<> fields.

void PutU16(std::string& out, uint16_t value) {
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
  out.push_back(static_cast<char>(value & 0xFF));
}
void PutU32(std::string& out, uint32_t value) {
  for (int shift = 24; shift >= 0; shift -= 8)
    out.push_back(static_cast<char>((value >> shift) & 0xFF));
}
void PutU64(std::string& out, uint64_t value) {
  for (int shift = 56; shift >= 0; shift -= 8)
    out.push_back(static_cast<char>((value >> shift) & 0xFF));
}
void PutFourCC(std::string& out, const char (&tag)[5]) { out.append(tag, 4); }

constexpr uint16_t kSectionMetadata = 0x0001;
constexpr uint16_t kSectionStringTable = 0x0003;
constexpr uint64_t kIdXstc = 0x58535443;
constexpr uint64_t kIdXach = 0x58414348;
constexpr uint16_t kIdTitle = 0x8000;

struct Achievement {
  uint16_t id, label_id, description_id, unachieved_id, gamerscore;
  uint32_t flags;
};

// XdbfSectionHeader (14 bytes) + count * 0x24-byte achievement entries.
std::string MakeXachBlock(const std::vector<Achievement>& achievements) {
  std::string body;
  for (const auto& a : achievements) {
    PutU16(body, a.id);
    PutU16(body, a.label_id);
    PutU16(body, a.description_id);
    PutU16(body, a.unachieved_id);
    PutU32(body, 0);  // image_id
    PutU16(body, a.gamerscore);
    PutU16(body, 0);  // unkE
    PutU32(body, a.flags);
    for (int i = 0; i < 4; ++i) PutU32(body, 0);  // unk14..unk20
  }
  std::string block;
  PutFourCC(block, "XACH");
  PutU32(block, 1);
  PutU32(block, static_cast<uint32_t>(14 + body.size()));
  PutU16(block, static_cast<uint16_t>(achievements.size()));
  block += body;
  return block;
}

// XdbfSectionHeader (14 bytes) + {id, length} + bytes per string.
std::string MakeXstrBlock(const std::vector<std::pair<uint16_t, std::string>>& strings) {
  std::string body;
  for (const auto& [id, text] : strings) {
    PutU16(body, id);
    PutU16(body, static_cast<uint16_t>(text.size()));
    body += text;
  }
  std::string block;
  PutFourCC(block, "XSTR");
  PutU32(block, 1);
  PutU32(block, static_cast<uint32_t>(14 + body.size()));
  PutU16(block, static_cast<uint16_t>(strings.size()));
  block += body;
  return block;
}

std::string MakeXstcBlock(uint32_t default_language) {
  std::string block;
  PutFourCC(block, "XSTC");
  PutU32(block, 1);
  PutU32(block, 16);
  PutU32(block, default_language);
  return block;
}

struct PendingEntry {
  uint16_t section;
  uint64_t id;
  std::string block;
};

// XbdfHeader (24) + entry_count * XbdfEntry (18) + free_count * XbdfFileLoc
// (8) + the blocks, which the entries address by offset from the content start.
std::string MakeXdbf(const std::vector<PendingEntry>& entries) {
  std::string header;
  PutFourCC(header, "XDBF");
  PutU32(header, 1);
  PutU32(header, static_cast<uint32_t>(entries.size()));  // entry_count
  PutU32(header, static_cast<uint32_t>(entries.size()));  // entry_used
  PutU32(header, 0);                                      // free_count
  PutU32(header, 0);                                      // free_used

  std::string table, content;
  for (const auto& entry : entries) {
    PutU16(table, entry.section);
    PutU64(table, entry.id);
    PutU32(table, static_cast<uint32_t>(content.size()));
    PutU32(table, static_cast<uint32_t>(entry.block.size()));
    content += entry.block;
  }
  return header + table + content;
}

bool Contains(const std::string& haystack, std::string_view needle) {
  return haystack.find(needle) != std::string::npos;
}

}  // namespace

int main() {
  // English (the default) and German only: the game ships neither French,
  // Spanish nor Italian, the case the port must not fill from English.
  const std::string kQuoted = "Pig \"Popper\" \\ Master";       // " and \ escape
  const std::string kMultiline = "Pop 10 pigs.\nNo mercy.\t:)";  // \n and \t escape
  const std::string kControl = std::string("Locked\x01 end\x7F");  // \u0001, \u007F
  const std::string kUtf8 = "Schweine zerst\xC3\xB6ren";          // UTF-8 passes through

  const std::vector<Achievement> achievements = {
      {1, 0x100, 0x101, 0x102, 20, 0x00010000},
      {2, 0x200, 0x201, 0x202, 0, 0},
  };

  const std::string xdbf = MakeXdbf({
      {kSectionMetadata, kIdXstc, MakeXstcBlock(1 /* kEnglish */)},
      {kSectionMetadata, kIdXach, MakeXachBlock(achievements)},
      {kSectionStringTable, 1 /* kEnglish */,
       MakeXstrBlock({{kIdTitle, "Angry Birds Trilogy"},
                      {0x100, kQuoted},
                      {0x101, kMultiline},
                      {0x102, kControl},
                      {0x200, "Egg Hunter"},
                      {0x201, "Find every egg."},
                      {0x202, ""}})},
      {kSectionStringTable, 3 /* kGerman */,
       MakeXstrBlock({{kIdTitle, "Angry Birds Trilogy"},
                      {0x100, "Schweinemeister"},
                      {0x101, kUtf8},
                      {0x102, "Noch nicht geschafft."},
                      {0x200, "Eierjager"},
                      {0x201, "Finde jedes Ei."},
                      {0x202, ""}})},
  });

  const rex::system::util::XdbfGameData db(reinterpret_cast<const uint8_t*>(xdbf.data()),
                                           xdbf.size());

  std::puts("== the synthetic database parses");
  Check(db.is_valid(), "XdbfGameData::is_valid()");
  Check(db.GetAchievements().size() == 2, "two achievements in the XACH table");
  Check(db.title() == "Angry Birds Trilogy", "title in the default language");
  Check(db.title(rex::system::XLanguage::kGerman) == "Angry Birds Trilogy", "German title present");
  Check(db.title(rex::system::XLanguage::kFrench).empty(), "no French title: not shipped");
  if (g_failures) {
    std::printf("the test's own fixture is wrong: %d failed\n", g_failures);
    return g_failures;
  }

  std::size_t count = 0;
  const std::string names = rehatched::BuildPortZoneAchievementNames(db, 0x4D5307D5u, &count);

  std::puts("== the catalog PortZone reads");
  Check(count == 2, "two achievements reported");
  Check(names.starts_with("title_id = \"4D5307D5\"\n"), "title_id: 8 hex digits, quoted");
  Check(Contains(names, "[[achievements]]\nid = 1\ngamerscore = 20\nflags = 65536\n"),
        "id, gamerscore and flags of the first");
  Check(Contains(names, "[[achievements]]\nid = 2\ngamerscore = 0\nflags = 0\n"),
        "id, gamerscore and flags of the second");

  std::puts("== only the languages the game ships");
  Check(Contains(names, "label_english = "), "label_english written");
  Check(Contains(names, "label_german = \"Schweinemeister\""), "label_german written");
  Check(!Contains(names, "label_french"), "no label_french (issue #2: not English in its place)");
  Check(!Contains(names, "label_spanish"), "no label_spanish");
  Check(!Contains(names, "label_italian"), "no label_italian");
  Check(!Contains(names, "description_french") && !Contains(names, "locked_french"),
        "no description_french or locked_french either");

  std::puts("== the strings survive TOML");
  Check(Contains(names, "label_english = \"Pig \\\"Popper\\\" \\\\ Master\""),
        "a quote and a backslash escaped");
  Check(Contains(names, "description_english = \"Pop 10 pigs.\\nNo mercy.\\t:)\""),
        "a newline and a tab escaped");
  Check(Contains(names, "locked_english = \"Locked\\u0001 end\\u007F\""),
        "control characters escaped as \\uXXXX");
  Check(Contains(names, "description_german = \"Schweine zerst\xC3\xB6ren\""),
        "UTF-8 passes through unchanged");
  Check(Contains(names, "locked_english = \"\""), "an empty locked string stays empty");

  std::puts("== it is valid TOML, and says what it should");
  toml::table parsed;
  bool parses = true;
  try {
    parsed = toml::parse(names);
  } catch (const toml::parse_error& error) {
    parses = false;
    std::printf("  parse error: %s\n", error.description().data());
  }
  Check(parses, "toml::parse accepts it");
  if (parses) {
    Check(parsed["title_id"].value_or(std::string_view{}) == "4D5307D5", "title_id round-trips");
    const auto* list = parsed["achievements"].as_array();
    Check(list && list->size() == 2, "two [[achievements]] tables");
    if (list && list->size() == 2) {
      const auto& first = *(*list)[0].as_table();
      Check(first["id"].value_or(-1) == 1, "first id round-trips");
      Check(first["gamerscore"].value_or(-1) == 20, "first gamerscore round-trips");
      Check(first["flags"].value_or(-1) == 65536, "first flags round-trip");
      Check(first["label_english"].value_or(std::string_view{}) == kQuoted,
            "the quoted label round-trips byte for byte");
      Check(first["description_english"].value_or(std::string_view{}) == kMultiline,
            "the multiline description round-trips byte for byte");
      Check(first["locked_english"].value_or(std::string_view{}) == kControl,
            "the control characters round-trip byte for byte");
      Check(first["description_german"].value_or(std::string_view{}) == kUtf8,
            "the German UTF-8 description round-trips byte for byte");
      Check(!first["label_french"], "no French key in the parsed table");
      const auto& second = *(*list)[1].as_table();
      Check(second["id"].value_or(-1) == 2, "second id round-trips");
      Check(second["label_german"].value_or(std::string_view{}) == "Eierjager",
            "second German label round-trips");
      Check(second["locked_english"].value_or(std::string_view{}).empty(),
            "second empty locked string round-trips as empty");
    }
  }

  std::puts("== a title with no achievement table is left alone");
  const std::string bare = MakeXdbf({
      {kSectionMetadata, kIdXstc, MakeXstcBlock(1)},
      {kSectionStringTable, 1, MakeXstrBlock({{kIdTitle, "Angry Birds Trilogy"}})},
  });
  const rex::system::util::XdbfGameData bare_db(reinterpret_cast<const uint8_t*>(bare.data()),
                                                bare.size());
  std::size_t bare_count = 1;
  Check(bare_db.is_valid(), "the database without an XACH table parses");
  Check(rehatched::BuildPortZoneAchievementNames(bare_db, 0x4D5307D5u, &bare_count).empty(),
        "no catalog written for it");
  Check(bare_count == 0, "no achievements reported");

  std::puts("== the write");
  std::error_code ec;
  const auto root = std::filesystem::temp_directory_path(ec) / "portzone_achievements_test";
  std::filesystem::remove_all(root, ec);
  const auto directory = root / "renut" / "achievements";
  const auto path = directory / "names.toml";

  Check(rehatched::WritePortZoneAchievementNamesFile(directory, names),
        "written into a folder that did not exist");
  Check(std::filesystem::exists(path), "names.toml is there");
  {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream on_disk;
    on_disk << in.rdbuf();
    Check(on_disk.str() == names, "the file holds exactly the catalog");
  }
  Check(!std::filesystem::exists(std::filesystem::path(path).concat(".tmp")),
        "no names.toml.tmp left behind");

  // The rename gives the new file its own inode, so an unchanged inode is the
  // file not having been rewritten.
  struct stat_before {
    std::filesystem::file_time_type time;
    std::uintmax_t size;
  } before{std::filesystem::last_write_time(path, ec), std::filesystem::file_size(path, ec)};
  const auto inode_before = std::filesystem::hard_link_count(path, ec);
  std::string recorded;
  {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    recorded = text.str();
  }
  Check(rehatched::WritePortZoneAchievementNamesFile(directory, names),
        "the same catalog again: still reports the file in place");
  Check(std::filesystem::last_write_time(path, ec) == before.time,
        "unchanged: not rewritten (same mtime)");
  Check(std::filesystem::file_size(path, ec) == before.size && inode_before >= 1,
        "unchanged: same size");

  const std::string changed = names + "\n# a later start found more\n";
  Check(rehatched::WritePortZoneAchievementNamesFile(directory, changed), "a changed catalog");
  {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream on_disk;
    on_disk << in.rdbuf();
    Check(on_disk.str() == changed, "the file holds the new catalog");
  }
  Check(!std::filesystem::exists(std::filesystem::path(path).concat(".tmp")),
        "still no names.toml.tmp left behind");
  std::filesystem::remove_all(root, ec);

  std::printf("== done: %d failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
