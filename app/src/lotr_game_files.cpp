// LOTR: the game's files checked at start, with a screen that says what is wrong (lotr_game_file_check, on by default;
// from the earlier Switch build, lotr360-nx main's platform_switch.cpp, lsw_switch_check_game_files, log107).
//
// A player copies the files of their own disc into the game folder (game_data_root, sdmc:/lotr by default). A missing
// file, a file of another size, or one whose first or last 64 KB differ from the disc's shows a full-screen message
// and the program ends, where the game would otherwise stop with no word (the earlier build's second console session:
// a GAME.DAT with the right size and start but foreign bytes in its last MB crashed 4 s in on a garbage count).
// The supported release is the World disc (En, Fr, De, Es, It, Nl, Pt, Da, Pl, Ru; Redump), title 0x5752081D: the
// sizes, and FNV-1a 64 of each DAT's first and last 64 KB, are that disc's (docs/00-feasibility.md on main). The check
// reads 768 KB in all. Switch only (the PC's test runs name their folders on the command line).

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#if REX_PLATFORM_SWITCH
#include <switch.h>
#endif

REXCVAR_DEFINE_BOOL(lotr_game_file_check, true, "LOTR",
                    "At start, check that default.xex and GAME.DAT, GAME0-4.DAT are in the game folder with the World "
                    "disc's sizes and contents (their first and last 64 KB); a screen says what is wrong. false: no "
                    "check")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace lotr {
namespace {

constexpr uint64_t kXexBytes = 6631424;
struct DataFile {
  const char* name;
  uint64_t bytes, head, tail;
};
constexpr DataFile kDataFiles[] = {
    {"GAME.DAT", 1714858271ull, 0xA9F6592ADD5EB6FFull, 0xABDACE4FE033CD79ull},
    {"GAME0.DAT", 158022866ull, 0xEA8F3318C04C5FB0ull, 0xEE5E0D256862DCB6ull},
    {"GAME1.DAT", 1390883446ull, 0x2BB87811728E23CEull, 0xE333CB73531BC84Dull},
    {"GAME2.DAT", 1403796905ull, 0x1EE52AA788C32B8Cull, 0xFEEB8A3A0026DC14ull},
    {"GAME3.DAT", 1408289018ull, 0x3A49CE633EB5239Dull, 0x26000F75C8192CDBull},
    {"GAME4.DAT", 192108526ull, 0x0708FE8313B1E559ull, 0xDFFFAA1B4936D329ull}};
constexpr uint32_t kCheckBytes = 65536;

uint64_t Fnv1a(const uint8_t* d, size_t n) {
  uint64_t h = 14695981039346656037ull;
  for (size_t i = 0; i < n; ++i) h = (h ^ d[i]) * 1099511628211ull;
  return h;
}

bool Seek(FILE* fp, uint64_t at) {
#if defined(_WIN32)
  return _fseeki64(fp, int64_t(at), SEEK_SET) == 0;
#else
  return fseeko(fp, off_t(at), SEEK_SET) == 0;
#endif
}

// 0: the first and last 64 KB match; 1: they differ (where says which); -1: could not be read.
int Fingerprint(const std::filesystem::path& path, const DataFile& f, std::string& where) {
  FILE* fp = std::fopen(path.string().c_str(), "rb");
  if (!fp) return -1;
  std::vector<uint8_t> buf(kCheckBytes);
  uint64_t h = 0, t = 0;
  bool ok = std::fread(buf.data(), 1, kCheckBytes, fp) == kCheckBytes;
  if (ok) h = Fnv1a(buf.data(), kCheckBytes);
  ok = ok && Seek(fp, f.bytes - kCheckBytes) &&
       std::fread(buf.data(), 1, kCheckBytes, fp) == kCheckBytes;
  if (ok) t = Fnv1a(buf.data(), kCheckBytes);
  std::fclose(fp);
  if (!ok) return -1;
  REXLOG_INFO("[game-files] {} fingerprint: head {:016X} tail {:016X} ({})", f.name, h, t,
              h == f.head && t == f.tail ? "ok" : "DIFFERS");
  if (h == f.head && t == f.tail) return 0;
  where = h != f.head ? "start" : "end";
  return 1;
}

// A full-screen message (libnx's console, before the renderer takes the screen) that waits for Plus.
// The console is 80 columns and each line is indented by 2: keep the body's lines at 76 characters or fewer (the 0.2.1
// emulator check showed longer ones wrapping mid-word).
void FatalScreen(const std::string& title, const std::string& body) {
  REXLOG_ERROR("[game-files] {}: {}", title, body);
#if REX_PLATFORM_SWITCH
  consoleInit(nullptr);
  std::printf("\n\n  LEGO The Lord of the Rings\n\n  %s\n\n", title.c_str());
  size_t p = 0;
  while (p < body.size()) {
    const size_t nl = body.find('\n', p);
    std::printf("  %s\n", body.substr(p, nl == std::string::npos ? std::string::npos : nl - p).c_str());
    if (nl == std::string::npos) break;
    p = nl + 1;
  }
  std::printf("\n  Press + to close.\n");
  consoleUpdate(nullptr);
  padConfigureInput(8, HidNpadStyleSet_NpadStandard);
  PadState pad;
  padInitializeAny(&pad);
  while (appletMainLoop()) {
    padUpdate(&pad);
    if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
    consoleUpdate(nullptr);
    svcSleepThread(16'000'000);
  }
  consoleExit(nullptr);
#endif
}

std::filesystem::path Find(const std::filesystem::path& root, const char* name) {
  // The disc's own names are mixed case (Default.xex); the SD card's FAT is not case-sensitive, a copy elsewhere may be.
  std::error_code ec;
  const auto direct = root / name;
  if (std::filesystem::exists(direct, ec)) return direct;
  for (const auto& e : std::filesystem::directory_iterator(root, ec)) {
    const std::string n = e.path().filename().string();
    if (n.size() != std::char_traits<char>::length(name)) continue;
    bool same = true;
    for (size_t i = 0; i < n.size() && same; ++i)
      same = std::tolower(static_cast<unsigned char>(n[i])) == std::tolower(static_cast<unsigned char>(name[i]));
    if (same) return e.path();
  }
  return {};
}

}  // namespace

// True when the game can start; false after the screen (the caller ends the program).
bool CheckGameFiles(const std::filesystem::path& root) {
#if !REX_PLATFORM_SWITCH
  (void)root;
  return true;
#else
  if (!REXCVAR_GET(lotr_game_file_check)) return true;
  const std::string folder = root.empty() ? std::string("(no game folder set)") : root.string();
  std::error_code ec;
  std::string missing, wrong, damaged;
  const auto xex = Find(root, "default.xex");
  if (xex.empty()) {
    missing += "default.xex\n";
  } else if (const uint64_t n = std::filesystem::file_size(xex, ec); !ec && n != kXexBytes) {
    wrong += "default.xex: " + std::to_string(n) + " bytes, the supported release has " + std::to_string(kXexBytes) +
             "\n";
  }
  for (const DataFile& f : kDataFiles) {
    const auto path = Find(root, f.name);
    if (path.empty()) {
      missing += std::string(f.name) + "\n";
      continue;
    }
    const uint64_t n = std::filesystem::file_size(path, ec);
    if (ec || n != f.bytes) {
      wrong += std::string(f.name) + ": " + (ec ? std::string("size unreadable") : std::to_string(n) + " bytes") +
               ", the supported release has " + std::to_string(f.bytes) + "\n";
      continue;
    }
    std::string where;
    const int r = Fingerprint(path, f, where);
    if (r != 0)
      damaged += std::string(f.name) + (r < 0 ? ": could not be read\n" : ": its " + where + " differs from the disc\n");
  }
  if (!missing.empty()) {
    FatalScreen("Game files not found",
                "These files from your own Xbox 360 disc are missing in\n  " + folder + ":\n\n" + missing +
                    "\nCopy them from the disc, then start the game again.");
    return false;
  }
  if (!wrong.empty()) {
    FatalScreen("Incomplete game files",
                wrong + "\nCopy them again from your disc. The port supports the World release\n"
                        "(title 5752081D).");
    return false;
  }
  if (!damaged.empty()) {
    FatalScreen("Damaged game files",
                damaged +
                    "\nThese files have the right size but different content: the copy to the\n"
                    "SD card went wrong. Delete them from " + folder + " and copy them\n"
                    "again from your disc (eject the card safely afterwards). If it happens\n"
                    "again, check the card for errors.");
    return false;
  }
  REXLOG_INFO("[game-files] {}: default.xex, GAME.DAT, GAME0-4.DAT present, sizes and fingerprints as the disc's",
              folder);
#if defined(LOTR_RELEASE_SHADERS)
  // The release NRO carries none of the game's shaders: the web installer makes deko3d_glsl.bin from the player's own
  // disc and puts it beside the NRO. Without it every surface would be skipped (a black screen with sound).
  const auto package = rex::filesystem::GetExecutableFolder() / "deko3d_glsl.bin";
  if (!std::filesystem::is_regular_file(package, ec)) {
    FatalScreen("Shaders not installed",
                "This version makes the game's shaders from your own disc, with this page:\n\n"
                "  g-brrzzn.github.io/lego-lord-of-the-rings-nx-installer\n\n"
                "Open it on a PC, choose your disc image or game folder, and extract the\n"
                "zip it makes to the SD card's root. It writes\n"
                "  " + package.string() + "\n"
                "and the other shader files beside it.");
    return false;
  }
#endif
  return true;
#endif
}

}  // namespace lotr
