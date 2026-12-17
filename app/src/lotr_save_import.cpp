// LOTR: saves of the earlier Switch build (lotr360-nx) copied into this build's save folder.
//
// The earlier build kept the game's saves in a Switch account save container (application id 0x054C4F5452000000,
// before its build 279 TCS's 0x054C535443530000), laid out as <content type 8 hex>/<package>/<files> plus
// <content type>/<package>.xcd (the package's XCONTENT_DATA). This build keeps them on the SD card:
// <user_data_root>/<xuid 16 hex>/<title id>/<content type>/<package>/<files> (sdk ContentManager).
//
// Once per card (the marker file old_saves_imported beside the saved-game type folder), each package folder of the old
// container is copied there, files only (not the old build's .lswtime date files). A package of the same name made by
// this build before the import (a new game started while the old saves were not looked for) is moved to
// <title>/old_saves_import_backup/<package> first, and the earlier build's package takes its place: the old progress
// is what the import is for. The old container is opened read-only in effect: nothing in it is written, deleted or
// committed, so the earlier build keeps working with it. [save-import] lines report each package and the result.
// Off with lotr_import_old_saves = false.

#include <rex/cvar.h>
#include <rex/logging.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#if REX_PLATFORM_SWITCH
#include <switch.h>
#include <cstdio>
#endif

REXCVAR_DEFINE_BOOL(lotr_import_old_saves, true, "LOTR",
                    "At start, with no saved game yet, copy the saves of the earlier Switch build (its account save "
                    "container) into this build's save folder. The old container is only read")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace lotr {

#if REX_PLATFORM_SWITCH
namespace {

constexpr uint64_t kOldAppIds[] = {0x054C4F5452000000ull, 0x054C535443530000ull};
constexpr const char* kMount = "lotrold";
constexpr const char* kXuid = "B13EBABEBABEBABE";  // sdk user_profile.cpp: the default profile's xuid
constexpr const char* kTitle = "5752081D";
constexpr const char* kSavedGame = "00000001";

bool CopyFile(const std::filesystem::path& from, const std::filesystem::path& to, uint64_t& bytes) {
  FILE* in = fopen(from.c_str(), "rb");
  if (!in) return false;
  FILE* out = fopen(to.c_str(), "wb");
  if (!out) {
    fclose(in);
    return false;
  }
  std::vector<char> buf(64 * 1024);
  bool ok = true;
  for (size_t k; (k = fread(buf.data(), 1, buf.size(), in)) > 0;) {
    if (fwrite(buf.data(), 1, k, out) != k) {
      ok = false;
      break;
    }
    bytes += k;
  }
  if (ferror(in)) ok = false;
  fclose(in);
  if (fclose(out) != 0) ok = false;
  return ok;
}

// Files of from (and its subfolders) into to. False at the first failure.
bool CopyTree(const std::filesystem::path& from, const std::filesystem::path& to, unsigned& files, uint64_t& bytes) {
  std::error_code ec;
  std::filesystem::create_directories(to, ec);
  for (const auto& e : std::filesystem::directory_iterator(from, ec)) {
    std::error_code ec2;
    const auto target = to / e.path().filename();
    if (e.is_directory(ec2)) {
      if (!CopyTree(e.path(), target, files, bytes)) return false;
    } else if (e.is_regular_file(ec2) && e.path().extension() != ".lswtime") {
      if (!CopyFile(e.path(), target, bytes)) {
        REXSYS_WARN("[save-import] could not copy {} -> {}", e.path().string(), target.string());
        return false;
      }
      ++files;
    }
  }
  return !ec;
}

bool PickUser(AccountUid& user) {
  if (R_FAILED(accountInitialize(AccountServiceType_Application))) return false;
  bool ok = R_SUCCEEDED(accountGetPreselectedUser(&user)) && accountUidIsValid(&user);
  if (!ok) ok = R_SUCCEEDED(accountTrySelectUserWithoutInteraction(&user, false)) && accountUidIsValid(&user);
  if (!ok) {
    // More than one user and none preselected (the album, or a title launched without the user picker).
    PselUserSelectionSettings settings{};
    settings.is_unqualified_user_selectable = 1;
    ok = R_SUCCEEDED(pselShowUserSelector(&user, &settings)) && accountUidIsValid(&user);
  }
  accountExit();
  return ok;
}

// LOTR's package names, savegame_<digits> (the earlier build's lsw_save::lotr_package): TCS's container also holds
// TCS's own, savegame_<digits>_<hex>, which are not LOTR's.
bool LotrPackage(const std::string& n) {
  constexpr std::string_view kPrefix = "savegame_";
  if (n.size() <= kPrefix.size() || n.compare(0, kPrefix.size(), kPrefix) != 0) return false;
  for (size_t i = kPrefix.size(); i < n.size(); ++i)
    if (n[i] < '0' || n[i] > '9') return false;
  return true;
}

}  // namespace

void ImportOldSaves(const std::filesystem::path& user_data_root) {
  if (!REXCVAR_GET(lotr_import_old_saves) || user_data_root.empty()) return;
  const auto title_dir = user_data_root / kXuid / kTitle;
  const auto dest_type = title_dir / kSavedGame;
  const auto marker = title_dir / "old_saves_imported";
  std::error_code ec;
  if (std::filesystem::exists(marker, ec)) return;  // done once on this card

  AccountUid user{};
  if (!PickUser(user)) {
    REXSYS_INFO("[save-import] no Switch user selected: the earlier build's saves are not looked for");
    return;
  }
  bool any_container = false;
  for (const uint64_t app_id : kOldAppIds) {
    const Result rc = fsdevMountSaveData(kMount, app_id, user);
    if (R_FAILED(rc)) {
      REXSYS_INFO("[save-import] no save container of application {:016X} for this user (0x{:X})", app_id, rc);
      continue;
    }
    any_container = true;
    const std::filesystem::path src_type = std::string(kMount) + ":/" + kSavedGame;
    unsigned packages = 0, files = 0, failed = 0;
    uint64_t bytes = 0;
    if (std::filesystem::is_directory(src_type, ec)) {
      for (const auto& e : std::filesystem::directory_iterator(src_type, ec)) {
        std::error_code ec2;
        if (!e.is_directory(ec2)) continue;  // <package>.xcd: this build lists packages by their folders
        const auto name = e.path().filename();
        if (!LotrPackage(name.string())) continue;
        const auto target = dest_type / name;
        if (std::filesystem::exists(target, ec2)) {
          const auto backup = title_dir / "old_saves_import_backup" / name;
          std::filesystem::create_directories(backup.parent_path(), ec2);
          std::filesystem::remove_all(backup, ec2);
          std::filesystem::rename(target, backup, ec2);
          if (ec2) {
            REXSYS_WARN("[save-import] {} exists here and could not be moved aside ({}): kept, not imported",
                        target.string(), ec2.message());
            ++failed;
            continue;
          }
          REXSYS_INFO("[save-import] this build's {} moved to {}", target.string(), backup.string());
        }
        if (CopyTree(e.path(), target, files, bytes)) {
          ++packages;
          REXSYS_INFO("[save-import] {} -> {}", e.path().string(), target.string());
        } else {
          ++failed;
          std::filesystem::remove_all(target, ec2);  // no half package
        }
      }
    }
    fsdevUnmountDevice(kMount);  // nothing written there, nothing committed
    REXSYS_INFO("[save-import] application {:016X}: {} save(s), {} file(s), {} bytes copied to {}; {} failed", app_id,
                packages, files, bytes, dest_type.string(), failed);
    if (packages && !failed) break;  // the newer container had them; the older one is TCS's shared one
  }
  if (any_container) {  // looked once; a container that never existed is looked for again next start
    std::filesystem::create_directories(title_dir, ec);
    if (FILE* f = fopen(marker.c_str(), "wb")) fclose(f);
  }
}

#else
void ImportOldSaves(const std::filesystem::path&) {}
#endif

}  // namespace lotr
