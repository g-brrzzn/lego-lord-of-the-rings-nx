// LOTR: the game's language and country, as the earlier Switch build picked them (its LSWTCS_LANGUAGE, build 280).
//
// The game takes its language from two console settings: XCONFIG_USER_LANGUAGE (3/9, the SDK's `language` key) and
// XCONFIG_USER_COUNTRY (3/0x0E, `user_country`). Its sub_82449790 combines them into its own language number: English
// is UK English, or American English for a country in the Americas; Spanish is Latin American Spanish with Mexico;
// French is Canadian French with Canada; Portuguese is Brazilian with Brazil (the game has no European Portuguese
// text); Dutch and Danish come from the country alone (with English as the language). The game's text has 13
// languages: English (UK), American, French, German, Spanish, Italian, Danish, Russian, Polish, Canadian French, Latin
// American Spanish, Brazilian Portuguese and Dutch.
//
// lotr_language: "auto" (the default) follows the Switch's system language, American English when the game has no
// text for it; or one of the codes below ('_' and case ignored; an unknown region falls back to its language: "fr-be"
// -> "fr"). At start, before the game reads them, it sets `language` and `user_country`. The in-game menu's Language
// row writes this key (a restart applies it).

#include <rex/cvar.h>
#include <rex/logging.h>

#include <cstdint>
#include <cstring>
#include <string>

#if REX_PLATFORM_SWITCH
#include <switch.h>
#endif

REXCVAR_DEFINE_STRING(lotr_language, "auto", "LOTR",
                      "The game's language: auto (the Switch's), en-us, en-gb, fr, fr-ca, de, es, es-419, it, nl, da, "
                      "pl, ru or pt-br. Sets language and user_country at start")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace lotr {
namespace {

struct LanguagePick {
  const char* code;
  const char* language;  // the SDK's language key value (an XLanguage name)
  uint32_t country;      // XCONFIG_USER_COUNTRY
  const char* name;
};

const LanguagePick kPicks[] = {
    {"en-us", "English", 103, "English (US)"},  // first: the fallback
    {"en", "English", 103, "English (US)"},
    {"en-gb", "English", 35, "English (UK)"},
    {"fr", "French", 34, "French"},
    {"fr-ca", "French", 16, "French (Canada)"},
    {"de", "German", 24, "German"},
    {"es", "Spanish", 31, "Spanish"},
    {"es-419", "Spanish", 71, "Spanish (Latin America)"},
    {"es-mx", "Spanish", 71, "Spanish (Latin America)"},
    {"it", "Italian", 50, "Italian"},
    {"nl", "English", 74, "Dutch"},
    {"da", "English", 25, "Danish"},
    {"pl", "Polish", 82, "Polish"},
    {"ru", "Russian", 88, "Russian"},
    {"pt-br", "Portuguese", 13, "Portuguese (Brazil)"},
    {"pt", "Portuguese", 13, "Portuguese (Brazil)"},  // no European Portuguese text in the game
};

std::string Normalise(const std::string& in) {
  std::string out;
  for (char c : in) {
    if (c == '_')
      c = '-';
    if (c >= 'A' && c <= 'Z')
      c = char(c + 32);
    if (c != ' ')
      out.push_back(c);
  }
  return out;
}

const LanguagePick* Find(const std::string& code) {
  for (const LanguagePick& p : kPicks)
    if (code == p.code)
      return &p;
  return nullptr;
}

std::string SystemLanguageCode() {
#if REX_PLATFORM_SWITCH
  std::string code;
  if (R_SUCCEEDED(setInitialize())) {
    u64 tag = 0;
    if (R_SUCCEEDED(setGetSystemLanguage(&tag))) {
      char text[9] = {};
      std::memcpy(text, &tag, 8);
      code = text;
    }
    setExit();
  }
  return code;
#else
  return {};
#endif
}

}  // namespace

void ApplyLanguage() {
  const std::string key = Normalise(REXCVAR_GET(lotr_language));
  const bool is_auto = key.empty() || key == "auto" || key == "system";
  const std::string system = is_auto ? Normalise(SystemLanguageCode()) : std::string();
  const std::string want = is_auto ? system : key;
  const LanguagePick* pick = Find(want);
  if (!pick && want.find('-') != std::string::npos)
    pick = Find(want.substr(0, want.find('-')));  // "fr-be" -> "fr"
  if (!pick)
    pick = &kPicks[0];
  // Before the game starts (init-only keys: nothing in this build calls rex::cvar::FinalizeInit).
  rex::cvar::SetFlagByName("language", pick->language);
  rex::cvar::SetFlagByName("user_country", std::to_string(pick->country));
  REXLOG_INFO("[lotr] language: {} (lotr_language \"{}\"{}{}): language {}, country {}", pick->name,
              REXCVAR_GET(lotr_language), is_auto ? ", the Switch's " : "", is_auto ? system : std::string(),
              pick->language, pick->country);
}

}  // namespace lotr
