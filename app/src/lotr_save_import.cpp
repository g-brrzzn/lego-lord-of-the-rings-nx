// LOTR: saves of the earlier Switch build (lotr360-nx) copied into this build's save folder.
//
// The earlier build kept the game's saves in a Switch account save container (application id 0x054C4F5452000000,
// before its build 279 TCS's 0x054C535443530000), laid out as <content type 8 hex>/<package>/<files> plus
// <content type>/<package>.xcd (the package's XCONTENT_DATA). This build keeps them on the SD card:
// <user_data_root>/<xuid 16 hex>/<title id>/<content type>/<package>/<files> (sdk ContentManager).
//
// At start, when this build has no saved game yet (no package folder under the default profile's saved-game type),
// each package folder of the old container is copied there, files only. The old container is opened read-only in
// effect: nothing in it is written, deleted or committed, so the earlier build keeps working with it. A package that
// already exists here is never overwritten. [save-import] lines report each file and the result.
// Off with lotr_import_old_saves = false.

#include <rex/cvar.h>
#include <rex/logging.h>

#include <filesystem>
#include <string>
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

bool HasPackage(const std::filesystem::path& dir) {
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) return false;
  for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
    std::error_code ec2;
    if (e.is_directory(ec2)) return true;
  }
  return false;
}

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
    } else if (e.is_regular_file(ec2)) {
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

}  // namespace

void ImportOldSaves(const std::filesystem::path& user_data_root) {
  if (!REXCVAR_GET(lotr_import_old_saves) || user_data_root.empty()) return;
  const auto dest_type = user_data_root / kXuid / kTitle / kSavedGame;
  if (HasPackage(dest_type)) return;  // this build has saves already: nothing is imported

  AccountUid user{};
  if (!PickUser(user)) {
    REXSYS_INFO("[save-import] no Switch user selected: the earlier build's saves are not looked for");
    return;
  }
  for (const uint64_t app_id : kOldAppIds) {
    const Result rc = fsdevMountSaveData(kMount, app_id, user);
    if (R_FAILED(rc)) {
      REXSYS_INFO("[save-import] no save container of application {:016X} for this user (0x{:X})", app_id, rc);
      continue;
    }
    const std::filesystem::path src_type = std::string(kMount) + ":/" + kSavedGame;
    unsigned packages = 0, files = 0;
    uint64_t bytes = 0;
    std::error_code ec;
    if (std::filesystem::is_directory(src_type, ec)) {
      for (const auto& e : std::filesystem::directory_iterator(src_type, ec)) {
        std::error_code ec2;
        if (!e.is_directory(ec2)) continue;  // <package>.xcd: this build lists packages by their folders
        const auto target = dest_type / e.path().filename();
        if (std::filesystem::exists(target, ec2)) continue;
        if (CopyTree(e.path(), target, files, bytes)) {
          ++packages;
          REXSYS_INFO("[save-import] {} -> {}", e.path().string(), target.string());
        } else {
          std::filesystem::remove_all(target, ec2);  // no half package
        }
      }
    }
    fsdevUnmountDevice(kMount);  // nothing written there, nothing committed
    REXSYS_INFO("[save-import] application {:016X}: {} save(s), {} file(s), {} bytes copied to {}", app_id, packages,
                files, bytes, dest_type.string());
    if (packages) return;
  }
}

#else
void ImportOldSaves(const std::filesystem::path&) {}
#endif

}  // namespace lotr
