// LOTR: the console's name in the game's text, "Xbox 360" -> "Switch" (from the earlier Switch build, lotr360-nx's
// kernel_stubs.cpp, build 268).
//
// The game's text table is a UTF-8 CSV inside GAME.DAT / GAME0.DAT ("360_GAMELOADING", "360_AUTOSAVE_WARNING" and
// others). Every read of a GAME*.DAT file passes through the base's read filter (rex/filesystem/read_filter.h); a read
// that looks like text is scanned for the console's name in ASCII / UTF-8 and in UTF-16 of either byte order (at even
// file offsets), and the phrase is replaced in place by one no longer than it. The rest of the string moves left and
// its end is padded (NULs before a NUL, spaces before a quote or a line end), so no other string moves. A string that
// runs past the end of the read is replaced without moving anything, padded with spaces. 38 of the table's 39 lines
// join the words with U+00AC (C2 AC, the LEGO fonts' non-breaking space): "Xbox\xC2\xAC360\xC2\xACKonsole".
// "Text-like": one of four 256-byte windows is 90 % printable, tab, line end or NUL bytes, at least a quarter printable.
// Off with lotr_text_patch = false. [text-patch] lines report the first replacements.
//
// The camera's turn speed (lotr_camera_speed, a percentage): the game loads its chase cameras by the names in
// stuff\chasecam\_chasecam_list.txt ("stuff\chasecam\%s.txt" in the executable); the list names one,
// on_foot_close_freecam.txt (GAME.DAT), whose right stick turn speed is "pan_user_rotate_speed 1.00000". The same read
// filter scales that number (and yaw_look_* / pitch_look_* of GAME0.DAT's stalk_camera_*.txt, which the executable does
// not name), each written back in its own width, so the file keeps its size. [camera] lines report them.

#include <rex/cvar.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/read_filter.h>
#include <rex/logging.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string_view>

REXCVAR_DEFINE_BOOL(lotr_text_patch, true, "LOTR",
                    "The game's text names the Nintendo Switch where it named the Xbox 360 (GAME*.DAT reads patched "
                    "in place). false: the text as on the disc")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(lotr_camera_speed, 125, "LOTR",
                     "The right stick's camera turn speed, in percent of the game's (on_foot_close_freecam.txt's "
                     "pan_user_rotate_speed, GAME.DAT reads patched in place). 100: as on the disc; 125 by default")
    .range(50, 300)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace lotr {
namespace {

struct TextRep {
  const char* from;
  const char* to;
};
const TextRep kTextRep[] = {
    // longest first where one starts another
    {"Xbox 360 Controller", "Controller"},
    {"Xbox 360 controller", "controller"},
    {"Xbox 360 Hard Drive", "System Memory"},
    {"Xbox 360 hard drive", "system memory"},
    {"Xbox 360 console", "Nintendo Switch"},
    {"Xbox 360 Console", "Nintendo Switch"},
    {"XBOX 360", "SWITCH"},
    {"Xbox 360", "Switch"},
    {"Xbox\xC2\xAC" "360\xC2\xAC" "Konsole", "Nintendo\xC2\xAC" "Switch"},
    {"Xbox\xC2\xAC" "360\xC2\xAC" "console", "Nintendo\xC2\xAC" "Switch"},
    {"XBOX\xC2\xAC" "360", "SWITCH"},
    {"Xbox\xC2\xAC" "360", "Switch"},
};
std::atomic<uint32_t> g_patched{0};

bool TextWindow(const uint8_t* p, size_t n) {
  size_t ok = 0, print = 0;
  for (size_t i = 0; i < n; ++i) {
    const uint8_t c = p[i];
    const bool pr = c >= 0x20 && c < 0x7F;
    print += pr;
    ok += pr || c == 0 || c == 9 || c == 10 || c == 13;
  }
  return ok * 10 >= n * 9 && print * 4 >= n;
}
bool TextLike(const uint8_t* p, size_t n) {
  if (n < 16) return false;
  const size_t w = std::min<size_t>(256, n);
  for (int k = 0; k < 4; ++k) {
    if (TextWindow(p + (n - w) * k / 4, w)) return true;
  }
  return false;
}
// Unit u: 1 ASCII / UTF-8, 2 UTF-16 little-endian, 3 UTF-16 big-endian.
inline uint32_t Unit(const uint8_t* p, int u) {
  return u == 1 ? p[0] : u == 2 ? uint32_t(p[0] | (p[1] << 8)) : uint32_t((p[0] << 8) | p[1]);
}
inline void Put(uint8_t* p, int u, uint32_t c) {
  if (u == 1) {
    p[0] = uint8_t(c);
  } else if (u == 2) {
    p[0] = uint8_t(c);
    p[1] = uint8_t(c >> 8);
  } else {
    p[0] = uint8_t(c >> 8);
    p[1] = uint8_t(c);
  }
}
uint8_t* Find(uint8_t* h, size_t hn, const uint8_t* nd, size_t nn) {
  if (!nn || hn < nn) return nullptr;
  uint8_t* const last = h + (hn - nn);
  for (uint8_t* p = h; p <= last; ++p) {
    p = static_cast<uint8_t*>(memchr(p, nd[0], size_t(last - p) + 1));
    if (!p) return nullptr;
    if (memcmp(p, nd, nn) == 0) return p;
  }
  return nullptr;
}
bool Match(const uint8_t* p, const uint8_t* end, int u, const char* s) {
  const size_t w = u == 1 ? 1 : 2;
  for (; *s; ++s, p += w) {
    if (p + w > end || Unit(p, u) != uint8_t(*s)) return false;
  }
  return true;
}

void Patch(uint8_t* buf, size_t n, uint64_t file_off) {
  uint8_t* const end = buf + n;
  static const char* const kEnc[4] = {"", "UTF-8", "UTF-16LE", "UTF-16BE"};
  for (int u = 1; u <= 3; ++u) {
    const size_t w = u == 1 ? 1 : 2;
    // "Xbox" / "XBOX" checked below; the U+00AC forms only in UTF-8 text (unit 1).
    static const char* const kNeedles[4] = {"box 360", "BOX 360", "box\xC2\xAC" "360", "BOX\xC2\xAC" "360"};
    for (int pass = 0; pass < (u == 1 ? 4 : 2); ++pass) {
      uint8_t nd[32];
      size_t ndl = 0;
      for (const char* c = kNeedles[pass]; *c; ++c) {
        Put(nd + ndl, u, uint8_t(*c));
        ndl += w;
      }
      uint8_t* from = buf + w;
      while (from < end) {
        uint8_t* hit = Find(from, size_t(end - from), nd, ndl);
        if (!hit) break;
        from = hit + 1;
        uint8_t* p = hit - w;  // the 'X'
        if (w == 2 && ((file_off + uint64_t(p - buf)) & 1)) continue;
        const TextRep* rep = nullptr;
        for (const TextRep& t : kTextRep) {
          if (Match(p, end, u, t.from)) {
            rep = &t;
            break;
          }
        }
        if (!rep) continue;
        const size_t lf = strlen(rep->from), lt = strlen(rep->to);
        uint8_t* after = p + lf * w;
        uint8_t* q = after;  // the string's end: NUL, quote or line end within 1024 units
        uint32_t term = ~0u;
        for (size_t k = 0; k < 1024 && q + w <= end; ++k, q += w) {
          const uint32_t c = Unit(q, u);
          if (c == 0 || c == '"' || c == '\n' || c == '\r') {
            term = c;
            break;
          }
        }
        for (size_t k = 0; k < lt; ++k) Put(p + k * w, u, uint8_t(rep->to[k]));
        if (term == ~0u) {
          for (size_t k = lt; k < lf; ++k) Put(p + k * w, u, ' ');
        } else {
          memmove(p + lt * w, after, size_t(q - after));
          for (uint8_t* z = q - (lf - lt) * w; z < q; z += w) Put(z, u, term == 0 ? 0u : uint32_t(' '));
        }
        const uint32_t k = g_patched.fetch_add(1, std::memory_order_relaxed);
        if (k < 40) {
          REXSYS_INFO("[text-patch] #{} {} at file offset {}: \"{}\" -> \"{}\"{}", k + 1, kEnc[u],
                      file_off + uint64_t(p - buf), rep->from, rep->to, term == ~0u ? " (padded in place)" : "");
        }
      }
    }
  }
}

bool GameDat(const std::string& name) {
  if (name.size() < 8) return false;
  auto ieq = [](char a, char b) { return std::tolower(uint8_t(a)) == std::tolower(uint8_t(b)); };
  return ieq(name[0], 'g') && ieq(name[1], 'a') && ieq(name[2], 'm') && ieq(name[3], 'e') &&
         ieq(name[name.size() - 4], '.') && ieq(name[name.size() - 3], 'd') && ieq(name[name.size() - 2], 'a') &&
         ieq(name[name.size() - 1], 't');
}

// "<key> <number>" at a line's start: the number scaled by pct / 100 and written back in the same characters.
void ScaleSetting(uint8_t* buf, size_t n, const char* key, int pct) {
  const size_t kn = std::strlen(key);
  for (uint8_t* p = buf; (p = Find(p, size_t(buf + n - p), reinterpret_cast<const uint8_t*>(key), kn)) != nullptr;
       p += kn) {
    if (p != buf && p[-1] != '\n' && p[-1] != '\r') continue;
    uint8_t* v = p + kn;
    uint8_t* const end = buf + n;
    if (v >= end || (*v != ' ' && *v != '\t')) continue;
    while (v < end && (*v == ' ' || *v == '\t')) ++v;
    uint8_t* e = v;
    while (e < end && (std::isdigit(*e) || *e == '.' || *e == '-')) ++e;
    const size_t width = size_t(e - v);
    if (width == 0 || width > 31 || e == end) continue;  // a number cut by the read's end stays as it is
    char old[32] = {};
    std::memcpy(old, v, width);
    const double value = std::strtod(old, nullptr) * pct / 100.0;
    char out[48] = {};
    int len = -1;
    for (int prec = 6; prec >= 0; --prec) {
      len = std::snprintf(out, sizeof(out), "%.*f", prec, value);
      if (len > 0 && size_t(len) <= width) break;
      len = -1;
    }
    if (len < 0) continue;
    const bool dot = std::memchr(out, '.', size_t(len)) != nullptr;
    for (size_t i = size_t(len); i < width; ++i) out[i] = dot ? '0' : ' ';
    std::memcpy(v, out, width);
    static std::atomic<uint32_t> logged{0};
    if (logged.fetch_add(1) < 16)
      REXSYS_INFO("[camera] {} {} -> {} (lotr_camera_speed {})", std::string_view(key, kn),
                  std::string_view(old, width), std::string_view(out, width), pct);
  }
}

void ScaleCamera(uint8_t* buf, size_t n, int pct) {
  for (const char* key : {"pan_user_rotate_speed", "yaw_look_speed", "yaw_look_acceleration", "pitch_look_speed",
                          "pitch_look_acceleration"})
    ScaleSetting(buf, n, key, pct);
}

void Filter(rex::filesystem::Entry& entry, uint64_t offset, std::span<uint8_t> data) {
  static const bool on = REXCVAR_GET(lotr_text_patch);  // the first read comes after the config is loaded
  static const int camera = REXCVAR_GET(lotr_camera_speed);
  if (data.size() < 16 || !GameDat(entry.name())) return;
  if (on && TextLike(data.data(), data.size())) Patch(data.data(), data.size(), offset);
  if (camera != 100) ScaleCamera(data.data(), data.size(), camera);
}

}  // namespace

void InstallTextPatch() { rex::filesystem::SetReadFilter(&Filter); }

}  // namespace lotr
