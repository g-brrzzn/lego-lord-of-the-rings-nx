// Copied from the TCS port (lswtcs-nx), source/LSWTCSRuntime/include/lsw_save_platform.h, on 27 November 2026.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace lsw_save {
// Keep this identity identical in the HOME launcher and native account saves.
// LOTR build 279: LOTR's own save container (0x05 "LOTR"). Up to build 278 LOTR used TCS's ID below, so both games shared one
// container and each listed the other's saves (the maintainer, 9 December 2026). save_switch.cpp moves LOTR's packages out of it.
constexpr uint64_t application_id = 0x054C4F5452000000ull;
constexpr int64_t data_bytes = 16ll << 20;
constexpr int64_t journal_bytes = 16ll << 20;
constexpr const char* mount_name = "lotrsave";
constexpr const char* root = "lotrsave:/";
// TCS's container, which held LOTR's saves up to build 278 (opened only to move them).
constexpr uint64_t tcs_application_id = 0x054C535443530000ull;
constexpr const char* tcs_mount_name = "tcsold";
constexpr const char* tcs_root = "tcsold:/";
// LOTR names its save packages "savegame_<slot>" (TCS: "savegame_<slot>_<hex>").
inline bool lotr_package(const std::string& s) {
    const std::string p = "savegame_";
    if (s.size() <= p.size() || s.compare(0, p.size(), p) != 0) return false;
    for (size_t i = p.size(); i < s.size(); ++i) if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

inline bool package_name(const std::string& s) {
    if (s.empty() || s.size() > 42 || s == "." || s == "..") return false;
    for (unsigned char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) return false;
    return true;
}

// Content paths must remain inside their selected slot. Never fall back to disc paths.
inline bool relative_path(std::string& s) {
    for (char& c : s) if (c == '\\') c = '/';
    if (s.find(':') != std::string::npos) return false;
    size_t p = 0;
    while (p <= s.size()) {
        const size_t end = s.find('/', p);
        const auto part = s.substr(p, end == std::string::npos ? end : end - p);
        if (part == ".." || part == ".") return false;
        if (end == std::string::npos) break;
        p = end + 1;
    }
    return true;
}
}

#ifdef __SWITCH__
extern "C" {
bool lsw_save_init();
void lsw_save_shutdown();
uint32_t lsw_save_commit();
bool lsw_save_space(uint64_t* total, uint64_t* available);
int lsw_save_profile(char* name, int capacity, uint8_t uid[16]);
uint32_t lsw_save_last_error();
const char* lsw_save_error_stage();
}
#endif
