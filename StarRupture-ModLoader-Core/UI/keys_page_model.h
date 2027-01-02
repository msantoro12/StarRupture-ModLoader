#pragma once

// What the loader's Keys page lists, with no ImGui, no Windows and no registry
// types, so joining, clash grouping, sorting and searching can be unit tested.
// The page feeds it plain data: the registered keys, the plugins' Keybind
// settings and the keys plugins declared in words, and a copy of the loader's
// key modes (named on/off states a key can be tied to).
//
// Combinations are compared through NormalizeCombo, which mirrors how the
// registry reads a combination string (hooks/input/keybind_registry.cpp,
// ParseComboString): case-insensitive, tokens split on '+' and trimmed of
// spaces, "ctrl" / "control" / "shift" / "alt" set modifiers, the last other
// token is the key. Differences:
//   - The registry ignores a token that is not in its key table; the model has
//     no key table and keeps it as the key. Registered combinations come from
//     the registry already spelled out, so this only shows for declared text,
//     which is checked with UsesKnownWords before it is kept.
//   - The model also knows the wheel and mouse-click words the registry does
//     not (declared text can mention them): "wheel" and "mousewheel" are
//     "wheel"; "click" and "leftclick" are "leftmousebutton"; "rightclick" and
//     "middleclick" are "rightmousebutton" and "middlemousebutton". The
//     registry's own button names ("RightMouseButton" and so on) are kept.
//   - Modifiers always come out in the order Ctrl, Shift, Alt.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../hooks/input/key_modes_rules.h"

namespace UI::KeysPageModel
{
    // What the Mod column says for the loader's own keys and for a callback in
    // no loaded plugin.
    inline constexpr const char* kLoaderModName  = "ModLoader";
    inline constexpr const char* kUnknownModName = "Unknown";
    // What the Mod column says for the game's own key bindings.
    inline constexpr const char* kGameModName    = "In game";

    enum class Source { Registered, Declared, Game };
    enum class SortBy { Key, Mod };

    // --- Input ---

    // One registered key. `owner` is the plugin's name, "" for the loader
    // itself and "unknown" when no plugin matched. `id` tells registrations
    // apart (the callback's address); 0 means unknown, and then each one
    // counts as its own. `description` is shown when no Keybind setting
    // supplies one. `noClash` keeps the entry out of clash grouping, for a
    // line that stands for a handler and not for one key.
    struct Registration
    {
        std::string combo;
        std::string owner;
        std::string description;
        bool        onRelease = false;
        bool        blocking  = false;
        bool        noClash   = false;
        uint64_t    id        = 0;
    };

    // A plugin's Keybind setting: its current value and its description.
    struct SettingRow
    {
        std::string mod;
        std::string section;
        std::string key;
        std::string value;
        std::string description;
    };

    // A key a plugin says it uses, in words ("Alt+Wheel").
    struct Declared
    {
        std::string mod;
        std::string combo;
        std::string description;
        std::string mode;          // the mode it works in; "" (or a mode nobody declared) is always
    };

    // One mode of the loader's table: a dotted id ("building.replace"), the label
    // the player reads, its path for the tooltip ("Building > Replacing a rail
    // piece"), the plugin that declared it ("" for the loader) and whether it is
    // on now. Passed in as a copy, so the model never reads the registry.
    struct ModeInfo
    {
        std::string id;
        std::string label;
        std::string path;
        std::string owner;
        bool        on    = false;
        bool        known = false;   // the loader has been told this mode's state at least once
        bool        full  = false;   // a full takeover: no other mod's key works while it is on
    };
    using ModeTable = std::vector<ModeInfo>;

    // A mode a row works in, as the row shows it.
    struct RowMode
    {
        std::string id;
        std::string label;
        std::string path;
        std::string owner;
        bool        on    = false;
        bool        known = false;
        bool        full  = false;
    };

    // A key two mods share on purpose: `mod` declared that it shares `combo` with
    // `otherMod`. Both mods' rows on that combination read "Shared with ..." and
    // are no clash. The note goes when either mod's key moves off the combination.
    struct SharedKey
    {
        std::string mod;
        std::string combo;
        std::string otherMod;
    };

    // One of the game's own key bindings, as the loader read it: the action as the
    // game's settings screen names it, the key and modifier set now (spelled as the
    // registry spells a combination) and the situation or category the game gives
    // ("" when it gives none).
    struct GameKey
    {
        std::string action;
        std::string combo;
        std::string situation;
    };

    // --- Output ---

    struct KeyRow
    {
        std::string combo;        // as shown
        std::string normalized;   // NormalizeCombo(combo)
        std::string mod;
        std::string description;  // empty when nothing declares one
        bool        fromSetting  = false;
        bool        loaderOwned  = false;
        bool        blocksGame   = false;
        std::string settingSection;
        std::string settingKey;
        Source      source       = Source::Registered;
        bool        onRelease    = false;
        bool        noClash      = false;
        uint64_t    regId        = 0;
        std::string situation;        // a game row: the game's situation for the key, "" = not known
        std::vector<RowMode> modes;   // empty = always
        // The mod declared this combination itself (any mode, or always). False only
        // for a registered key its mod never declared: the loader holds such a key
        // back for a full takeover and for nothing else.
        bool        declared     = true;
    };

    namespace Detail
    {
        constexpr unsigned kCtrl  = 1;
        constexpr unsigned kShift = 2;
        constexpr unsigned kAlt   = 4;

        inline char Lower(char c)
        {
            return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        }

        inline bool EqualNoCase(std::string_view a, std::string_view b)
        {
            if (a.size() != b.size())
                return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (Lower(a[i]) != Lower(b[i]))
                    return false;
            return true;
        }

        inline int CompareNoCase(std::string_view a, std::string_view b)
        {
            const size_t n = a.size() < b.size() ? a.size() : b.size();
            for (size_t i = 0; i < n; ++i)
            {
                const char ca = Lower(a[i]);
                const char cb = Lower(b[i]);
                if (ca != cb)
                    return ca < cb ? -1 : 1;
            }
            if (a.size() == b.size())
                return 0;
            return a.size() < b.size() ? -1 : 1;
        }

        inline bool ContainsNoCase(std::string_view hay, std::string_view needle)
        {
            if (needle.empty())
                return true;
            if (needle.size() > hay.size())
                return false;
            for (size_t i = 0; i + needle.size() <= hay.size(); ++i)
                if (EqualNoCase(hay.substr(i, needle.size()), needle))
                    return true;
            return false;
        }

        inline std::string_view TrimSpaces(std::string_view s)
        {
            while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
            while (!s.empty() && s.back() == ' ')  s.remove_suffix(1);
            return s;
        }

        // The modifier mask and key of a normalized combination.
        inline void SplitNormalized(std::string_view n, unsigned& mods, std::string_view& base)
        {
            mods = 0;
            base = std::string_view();
            while (!n.empty())
            {
                const size_t plus = n.find('+');
                const std::string_view tok = n.substr(0, plus);
                n = plus == std::string_view::npos ? std::string_view() : n.substr(plus + 1);
                if (tok == "ctrl")       mods |= kCtrl;
                else if (tok == "shift") mods |= kShift;
                else if (tok == "alt")   mods |= kAlt;
                else                     base = tok;
            }
        }

        // Where a key sorts: F-keys by number, then letters, then everything else by name.
        struct SortInfo
        {
            int              group  = 2;
            int              number = 0;
            unsigned         mods   = 0;
            std::string_view base;
            std::string_view mod;
            size_t           index  = 0;
        };

        inline SortInfo MakeSortInfo(const KeyRow& row, size_t index)
        {
            SortInfo info;
            info.index = index;
            info.mod   = row.mod;
            SplitNormalized(row.normalized, info.mods, info.base);

            const std::string_view b = info.base;
            if (b.size() >= 2 && b.size() <= 3 && b[0] == 'f')
            {
                int number = 0;
                bool digits = true;
                for (size_t i = 1; i < b.size(); ++i)
                {
                    if (b[i] < '0' || b[i] > '9') { digits = false; break; }
                    number = number * 10 + (b[i] - '0');
                }
                if (digits)
                {
                    info.group  = 0;
                    info.number = number;
                }
            }
            if (info.group != 0 && b.size() == 1 && b[0] >= 'a' && b[0] <= 'z')
                info.group = 1;
            return info;
        }

        // Key order: group, F-key number, key name, modifier set.
        inline int CompareKeys(const SortInfo& a, const SortInfo& b)
        {
            if (a.group != b.group)   return a.group < b.group ? -1 : 1;
            if (a.number != b.number) return a.number < b.number ? -1 : 1;
            const int byName = a.base.compare(b.base);
            if (byName != 0)          return byName < 0 ? -1 : 1;
            if (a.mods != b.mods)     return a.mods < b.mods ? -1 : 1;
            return 0;
        }

        inline int CompareRows(const SortInfo& a, const SortInfo& b, SortBy by)
        {
            if (by == SortBy::Mod)
            {
                const int byMod = CompareNoCase(a.mod, b.mod);
                if (byMod != 0)
                    return byMod;
                return CompareKeys(a, b);
            }
            const int byKey = CompareKeys(a, b);
            if (byKey != 0)
                return byKey;
            return CompareNoCase(a.mod, b.mod);
        }

        inline std::string DisplayMod(const std::string& owner, bool& loaderOwned)
        {
            loaderOwned = owner.empty();
            if (owner.empty())
                return kLoaderModName;
            if (owner == "unknown")
                return kUnknownModName;
            return owner;
        }

        inline bool SameSlot(const KeyRow& a, const KeyRow& b)
        {
            return !a.noClash && !b.noClash && !a.normalized.empty() &&
                   a.normalized == b.normalized && a.onRelease == b.onRelease;
        }
    }

    // The key a wheel or mouse-click word stands for, "" for any other word.
    // `t` is lower case.
    inline std::string_view PointerWord(std::string_view t)
    {
        if (t == "wheel" || t == "mousewheel") return "wheel";
        if (t == "click" || t == "leftclick")  return "leftmousebutton";
        if (t == "rightclick")                 return "rightmousebutton";
        if (t == "middleclick")                return "middlemousebutton";
        return std::string_view();
    }

    // "ctrl+shift+f5": lower case, modifiers in the order Ctrl, Shift, Alt, the
    // key last. "Shift+Ctrl+F5", "ctrl + shift + F5" and "CTRL+SHIFT+f5" all give
    // the same text. Empty in, or nothing but separators, gives "".
    inline std::string NormalizeCombo(std::string_view combo)
    {
        unsigned    mods = 0;
        std::string base;

        while (!combo.empty())
        {
            const size_t plus = combo.find('+');
            std::string_view tok = Detail::TrimSpaces(combo.substr(0, plus));
            combo = plus == std::string_view::npos ? std::string_view() : combo.substr(plus + 1);
            if (tok.empty())
                continue;

            std::string t(tok);
            for (char& c : t)
                c = Detail::Lower(c);

            if (t == "ctrl" || t == "control")      mods |= Detail::kCtrl;
            else if (t == "shift")                  mods |= Detail::kShift;
            else if (t == "alt")                    mods |= Detail::kAlt;
            else if (const std::string_view pointer = PointerWord(t); !pointer.empty())
                base = pointer;
            else
                base = std::move(t);
        }

        std::string out;
        if (mods & Detail::kCtrl)  out += "ctrl";
        if (mods & Detail::kShift) out += out.empty() ? "shift" : "+shift";
        if (mods & Detail::kAlt)   out += out.empty() ? "alt" : "+alt";
        if (!base.empty())
        {
            if (!out.empty())
                out += '+';
            out += base;
        }
        return out;
    }

    // True when every word of `combo` is a modifier, a wheel or click word, or a
    // key name `isKeyName(const std::string&)` accepts, and at least one word is
    // not a modifier. The model has no key table: the caller passes the
    // registry's own lookup, so "Esc" or "Space" (the registry says "Escape" and
    // "SpaceBar") and a lone "Ctrl" are not taken for keys.
    template <class IsKeyName>
    inline bool UsesKnownWords(std::string_view combo, IsKeyName isKeyName)
    {
        bool hasKey = false;
        while (!combo.empty())
        {
            const size_t plus = combo.find('+');
            const std::string_view tok = Detail::TrimSpaces(combo.substr(0, plus));
            combo = plus == std::string_view::npos ? std::string_view() : combo.substr(plus + 1);
            if (tok.empty())
                continue;

            std::string lower(tok);
            for (char& c : lower)
                c = Detail::Lower(c);
            if (lower == "ctrl" || lower == "control" || lower == "shift" || lower == "alt")
                continue;
            if (PointerWord(lower).empty() && !isKeyName(std::string(tok)))
                return false;
            hasKey = true;
        }
        return hasKey;
    }

    // One row per registered key, then one per declared key that no registered
    // key of the same mod already covers.
    //  - A registration joins the Keybind setting of the same mod whose value
    //    normalizes to the same combination; description and setting name come
    //    from the setting. A setting no other registration has taken is
    //    preferred, so two keys of one mod on one combination get their own.
    //  - The same callback listed again for the same combination (press and
    //    release) is one row.
    //  - A declared key attaches its description to the registered rows of the
    //    same mod and combination that have none, else it is a row of its own
    //    (Source::Declared, no setting). Declared twice by one mod is one row.
    //  - A declared key with a mode (one the table knows; any other counts as
    //    always) puts the mode on its row. The same mod and combination in
    //    several modes with one description is one row listing them all; a
    //    different description is a row of its own.
    inline std::vector<KeyRow> BuildRows(const std::vector<Registration>& registrations,
                                         const std::vector<SettingRow>&   settings,
                                         const std::vector<Declared>&     declared,
                                         const ModeTable&                 modes = ModeTable(),
                                         const std::vector<GameKey>&      game  = std::vector<GameKey>())
    {
        std::vector<KeyRow> rows;
        rows.reserve(registrations.size() + declared.size());

        std::vector<std::string> settingNorm;
        settingNorm.reserve(settings.size());
        for (const SettingRow& s : settings)
            settingNorm.push_back(NormalizeCombo(s.value));
        std::vector<char> taken(settings.size(), 0);

        for (const Registration& r : registrations)
        {
            std::string norm = NormalizeCombo(r.combo);
            if (norm.empty())
                continue;

            bool merged = false;
            if (r.id != 0)
            {
                for (KeyRow& existing : rows)
                {
                    if (existing.regId == r.id && existing.normalized == norm)
                    {
                        existing.blocksGame = existing.blocksGame || r.blocking;
                        merged = true;
                        break;
                    }
                }
            }
            if (merged)
                continue;

            KeyRow row;
            row.combo      = r.combo;
            row.normalized = std::move(norm);
            row.mod        = Detail::DisplayMod(r.owner, row.loaderOwned);
            row.blocksGame = r.blocking;
            row.onRelease  = r.onRelease;
            row.noClash    = r.noClash;
            row.description = r.description;
            row.regId      = r.id;

            size_t pick = settings.size();
            for (size_t i = 0; i < settings.size(); ++i)
            {
                if (settingNorm[i] != row.normalized || !Detail::EqualNoCase(settings[i].mod, row.mod))
                    continue;
                if (!taken[i]) { pick = i; break; }
                if (pick == settings.size())
                    pick = i;
            }
            if (pick != settings.size())
            {
                taken[pick]         = 1;
                row.fromSetting     = true;
                row.description     = settings[pick].description;
                row.settingSection  = settings[pick].section;
                row.settingKey      = settings[pick].key;
            }
            rows.push_back(std::move(row));
        }

        // What each row has taken from declarations so far.
        struct DeclState { bool any = false; bool always = false; std::string description; };
        std::vector<DeclState> state(rows.size());

        for (const Declared& d : declared)
        {
            std::string norm = NormalizeCombo(d.combo);
            if (norm.empty())
                continue;

            bool loaderOwned = false;
            const std::string mod = Detail::DisplayMod(d.mod, loaderOwned);

            const ModeInfo* mode = nullptr;
            if (!d.mode.empty())
                for (const ModeInfo& m : modes)
                    if (m.id == d.mode) { mode = &m; break; }
            const RowMode rowMode = mode ? RowMode{ mode->id, mode->label, mode->path.empty() ? mode->label : mode->path, mode->owner, mode->on, mode->known, mode->full } : RowMode();

            bool joined = false;
            for (size_t r = 0; r < rows.size(); ++r)
            {
                KeyRow& row = rows[r];
                if (row.normalized != norm || !Detail::EqualNoCase(row.mod, mod))
                    continue;
                DeclState& st = state[r];
                if (!st.any)
                {
                    st.any = true;
                    st.always = !mode;
                    st.description = d.description;
                    if (row.description.empty())
                        row.description = d.description;
                    if (mode)
                        row.modes.push_back(rowMode);
                    joined = true;
                }
                else if (st.description != d.description)
                    continue;                 // another action on this key: its own row, whatever the order
                else if (!mode)
                {
                    joined = true;
                    if (!st.always)           // it works in those modes and also in none: the row is Always
                    {
                        st.always = true;
                        row.modes.clear();
                    }
                }
                else if (!st.always)
                {
                    joined = true;
                    if (std::none_of(row.modes.begin(), row.modes.end(), [&](const RowMode& m) { return m.id == rowMode.id; }))
                        row.modes.push_back(rowMode);
                }
                else
                    joined = true;            // an Always row already covers this mode
            }
            if (joined)
                continue;

            KeyRow row;
            row.combo       = std::string(Detail::TrimSpaces(d.combo));
            row.normalized  = std::move(norm);
            row.mod         = mod;
            row.description = d.description;
            row.loaderOwned = loaderOwned;
            row.source      = Source::Declared;
            if (mode)
                row.modes.push_back(rowMode);
            rows.push_back(std::move(row));
            state.push_back({ true, !mode, d.description });
        }

        // The game's own keys: one row each, read-only, after every plugin row.
        for (const GameKey& g : game)
        {
            std::string norm = NormalizeCombo(g.combo);
            if (norm.empty())
                continue;
            KeyRow row;
            row.combo       = g.combo;
            row.normalized  = std::move(norm);
            row.mod         = kGameModName;
            row.description = g.action;
            row.situation   = g.situation;
            row.source      = Source::Game;
            rows.push_back(std::move(row));
        }

        // The loader judges a mod's use of a combination as a whole, so a row is declared
        // when its mod declared that combination anywhere, whatever the description.
        for (KeyRow& row : rows)
        {
            row.declared = false;
            for (const Declared& d : declared)
            {
                bool ignored = false;
                if (NormalizeCombo(d.combo) == row.normalized && Detail::EqualNoCase(Detail::DisplayMod(d.mod, ignored), row.mod))
                {
                    row.declared = true;
                    break;
                }
            }
        }
        return rows;
    }

    // "Always" or the labels of the row's modes joined with " / ".
    inline std::string WhenText(const KeyRow& row)
    {
        if (row.source == Source::Game)
            return row.situation.empty() ? std::string("situation not known") : row.situation;
        if (row.modes.empty())
            return "Always";
        std::string out;
        for (const RowMode& m : row.modes)
            out += (out.empty() ? "" : " / ") + m.label;
        return out;
    }

    // None: the two rows are never on together. Clash: both can be on and neither
    // wins. AWins / BWins: that row takes the key from the other while its mode
    // is on. Both: each takes it from the other in some mode. Shared: the mods
    // declared the key as shared on purpose. Also: both rows get the key at the
    // same time (an ordinary mode against a key its mod never declared): no win,
    // no clash, but the page says the key is used twice.
    enum class Rel { None, Clash, AWins, BWins, Both, Shared, Also };

    // How two rows on one slot (same combination, both press or both release)
    // relate through their modes. aLabels / bLabels are the labels of the modes
    // that take the key.
    struct RowRelation
    {
        Rel                      rel = Rel::None;
        std::vector<std::string> aLabels;
        std::vector<std::string> bLabels;
    };

    inline void AddOnce(std::vector<std::string>& v, const std::string& s)
    {
        if (std::find(v.begin(), v.end(), s) == v.end())
            v.push_back(s);
    }

    // Whether either mod declared the rows' combination as shared with the other.
    inline bool IsSharedPair(const KeyRow& a, const KeyRow& b, const std::vector<SharedKey>& shared)
    {
        for (const SharedKey& s : shared)
        {
            if (NormalizeCombo(s.combo) != a.normalized)
                continue;
            if ((Detail::EqualNoCase(s.mod, a.mod) && Detail::EqualNoCase(s.otherMod, b.mod)) ||
                (Detail::EqualNoCase(s.mod, b.mod) && Detail::EqualNoCase(s.otherMod, a.mod)))
                return true;
        }
        return false;
    }

    // The loader's own keys and keys of a callback in no loaded plugin are never
    // held back, so a mod's mode cannot take them: that is a clash.
    inline bool NeverHeldBack(const KeyRow& r)
    {
        return r.loaderOwned || r.mod == kUnknownModName;
    }

    // In this order:
    //  1. No pair of modes can be on together: none.
    //  2. Shared by either side: Shared.
    //  3. One row is the loader's or Unknown (another mod): a clash.
    //  4. Different mods, per pair of modes: both full is a clash; one full wins;
    //     else Relate as for any two modes. A win over a row whose mod never declared
    //     the key (KeyRow::declared) counts only for a full takeover: an ordinary mode
    //     holds nothing from it, so that pair is no win and no clash; if no other
    //     pair decides, the rows relate as Also (both get the key).
    //  5. Any clashing pair is a clash. Wins on both sides, no clash: Both.
    // With holdsBack false the loader holds nothing back: 3 and the full marks
    // are skipped, a win on one side reads as "Also used by" and wins on both
    // sides are a clash, as before hold-back existed.
    inline RowRelation RelateRows(const KeyRow& a, const KeyRow& b,
                                  const std::vector<SharedKey>& shared = std::vector<SharedKey>(),
                                  bool holdsBack = true)
    {
        using Hooks::Input::KeyModes::Overlap;
        RowRelation out;
        if (!Detail::SameSlot(a, b))
            return out;
        const std::vector<RowMode> always{ RowMode() };
        const std::vector<RowMode>& ma = a.modes.empty() ? always : a.modes;
        const std::vector<RowMode>& mb = b.modes.empty() ? always : b.modes;

        bool together = false;
        for (const RowMode& x : ma)
            for (const RowMode& y : mb)
                if (Hooks::Input::KeyModes::Relate(x.id, x.owner, y.id, y.owner) != Overlap::Never)
                    together = true;
        if (!together)
            return out;

        // The game's own keys: two of them never clash here (the game handles its own),
        // and any other row on the same key does, whatever its modes: the situation the
        // game uses the key in is not known to the loader.
        if (a.source == Source::Game || b.source == Source::Game)
        {
            out.rel = a.source == Source::Game && b.source == Source::Game ? Rel::None : Rel::Clash;
            return out;
        }

        if (IsSharedPair(a, b, shared))
        {
            out.rel = Rel::Shared;
            return out;
        }

        const bool differentMods = !Detail::EqualNoCase(a.mod, b.mod);
        if (holdsBack && differentMods && (NeverHeldBack(a) || NeverHeldBack(b)))
        {
            out.rel = Rel::Clash;
            return out;
        }

        bool clash = false, aWins = false, bWins = false, alsoUsed = false;
        for (const RowMode& x : ma)
            for (const RowMode& y : mb)
            {
                Overlap ov = Hooks::Input::KeyModes::Relate(x.id, x.owner, y.id, y.owner);
                if (ov == Overlap::Never)
                    continue;
                if (holdsBack && differentMods && (x.full || y.full))
                    ov = x.full && y.full ? Overlap::Clash : (x.full ? Overlap::AWins : Overlap::BWins);
                // An ordinary mode holds nothing from a mod that never declared the key: it
                // gets the key as well. Only a full takeover holds it. No win, and no clash.
                if (holdsBack && differentMods
                    && ((ov == Overlap::AWins && !x.full && !b.declared) || (ov == Overlap::BWins && !y.full && !a.declared)))
                {
                    alsoUsed = true;
                    continue;
                }
                switch (ov)
                {
                case Overlap::Never: break;
                case Overlap::Clash: clash = true; break;
                case Overlap::AWins: aWins = true; AddOnce(out.aLabels, x.label); break;
                case Overlap::BWins: bWins = true; AddOnce(out.bLabels, y.label); break;
                }
            }
        if (clash)               out.rel = Rel::Clash;
        else if (aWins && bWins) out.rel = holdsBack ? Rel::Both : Rel::Clash;
        else if (aWins)          out.rel = Rel::AWins;
        else if (bWins)          out.rel = Rel::BWins;
        else if (alsoUsed)       out.rel = Rel::Also;
        return out;
    }

    // What the dim note says. partners: every other mod whose key wins or loses
    // against this one without a clash. beaten: mods whose rows this one takes
    // the key from; beatenBy: mods whose rows hold this one back, while
    // beatenByWhile. shared: mods that share this key on purpose. also: mods that
    // get this key at the same time, held back from nobody.
    struct NoteParts
    {
        std::vector<std::string> partners;
        std::vector<std::string> beaten;
        std::vector<std::string> beatenBy;
        std::vector<std::string> beatenByWhile;
        std::vector<std::string> shared;
        std::vector<std::string> also;
    };

    inline std::string JoinWith(const std::vector<std::string>& v, const char* sep)
    {
        std::string out;
        for (const std::string& s : v)
            out += (out.empty() ? "" : sep) + s;
        return out;
    }

    // The note lines. With holdsBack false nothing is held back, so every partner
    // reads the same: "Also used by A, B". Shared keys read the same either way.
    // With holdsBack true "Also used by" names the mods that get the key as well
    // (see Rel::Also), unless a line above already names them.
    inline std::vector<std::string> NoteLines(const NoteParts& p, bool holdsBack = true)
    {
        std::vector<std::string> lines;
        if (!holdsBack)
        {
            if (!p.partners.empty())
                lines.push_back("Also used by " + JoinWith(p.partners, ", "));
        }
        else
        {
            if (!p.beaten.empty())
                lines.push_back("Takes this key from " + JoinWith(p.beaten, ", "));
            if (!p.beatenBy.empty())
                lines.push_back("Held back while " + JoinWith(p.beatenByWhile, " / ") + " (" + JoinWith(p.beatenBy, ", ") + ")");
            std::vector<std::string> also;
            for (const std::string& m : p.also)
                if (std::find(p.beaten.begin(), p.beaten.end(), m) == p.beaten.end()
                    && std::find(p.beatenBy.begin(), p.beatenBy.end(), m) == p.beatenBy.end())
                    also.push_back(m);
            if (!also.empty())
                lines.push_back("Also used by " + JoinWith(also, ", "));
        }
        if (!p.shared.empty())
            lines.push_back("Shared with " + JoinWith(p.shared, ", "));
        return lines;
    }

    struct RowNote
    {
        bool        clash = false;
        std::string text;
    };

    struct Analysis
    {
        std::vector<int>                  groups;     // per row: clash group from 1, 0 for none
        std::vector<std::vector<RowNote>> notes;      // per row: clash lines, then note lines
        int                               clashRows = 0;
    };

    // Clashes and notes for every row, from RowRelation. Rows with the same
    // non-zero regId are one key. Quadratic, fine for the few hundred rows a page holds.
    inline Analysis Analyze(const std::vector<KeyRow>& rows, bool holdsBack = true,
                            const std::vector<SharedKey>& shared = std::vector<SharedKey>())
    {
        const size_t n = rows.size();
        Analysis out;
        out.groups.assign(n, 0);
        out.notes.resize(n);
        std::vector<size_t> parent(n);
        for (size_t i = 0; i < n; ++i) parent[i] = i;
        auto find = [&](size_t x) { while (parent[x] != x) x = parent[x] = parent[parent[x]]; return x; };
        std::vector<char> inClash(n, 0);

        for (size_t i = 0; i < n; ++i)
        {
            NoteParts parts;
            for (size_t j = 0; j < n; ++j)
            {
                if (i == j || (rows[i].regId != 0 && rows[i].regId == rows[j].regId))
                    continue;
                const RowRelation r = RelateRows(rows[i], rows[j], shared, holdsBack);
                if (r.rel == Rel::None)
                    continue;
                if (r.rel == Rel::Clash)
                {
                    inClash[i] = 1;
                    parent[find(i)] = find(j);
                    const std::string desc = rows[j].description.empty() ? std::string("no description") : rows[j].description;
                    const std::string text = "Clash with " + rows[j].mod + ": " + desc + " (" + WhenText(rows[j]) + ")";
                    if (std::none_of(out.notes[i].begin(), out.notes[i].end(), [&](const RowNote& x) { return x.text == text; }))
                        out.notes[i].push_back({ true, text });
                    continue;
                }
                if (Detail::EqualNoCase(rows[j].mod, rows[i].mod))
                    continue;
                if (r.rel == Rel::Shared)
                {
                    AddOnce(parts.shared, rows[j].mod);
                    continue;
                }
                AddOnce(parts.partners, rows[j].mod);
                if (r.rel == Rel::Also)
                    AddOnce(parts.also, rows[j].mod);
                if (r.rel == Rel::AWins || r.rel == Rel::Both)
                    AddOnce(parts.beaten, rows[j].mod);
                if (r.rel == Rel::BWins || r.rel == Rel::Both)
                {
                    AddOnce(parts.beatenBy, rows[j].mod);
                    for (const std::string& l : r.bLabels) AddOnce(parts.beatenByWhile, l);
                }
            }
            for (const std::string& line : NoteLines(parts, holdsBack))
                out.notes[i].push_back({ false, line });
        }

        int next = 0;
        std::vector<int> number(n, 0);
        for (size_t i = 0; i < n; ++i)
        {
            if (!inClash[i]) continue;
            int& g = number[find(i)];
            if (g == 0) g = ++next;
            out.groups[i] = g;
            ++out.clashRows;
        }
        return out;
    }

    // For each row, a clash group number from 1 or 0 for none: two rows on one
    // combination whose modes can be on together with neither taking the key.
    inline std::vector<int> MarkClashes(const std::vector<KeyRow>& rows, bool holdsBack = true,
                                        const std::vector<SharedKey>& shared = std::vector<SharedKey>())
    {
        return Analyze(rows, holdsBack, shared).groups;
    }

    // The When cell's tooltip line for a row the loader holds back right now.
    // The loader judges a mod's whole use of a combination, so every row of the
    // same mod and combination counts (a release row too): all of their modes
    // must be known off. "" when the key is not held back (an always row among
    // them, a mode that is on or whose state the loader has not been told, the
    // loader's own keys, or hold-back switched off). `rows` is the whole page.
    inline std::string HeldBackNowText(const KeyRow& row, const std::vector<KeyRow>& rows, bool holdsBack)
    {
        if (!holdsBack || row.modes.empty() || NeverHeldBack(row))
            return std::string();
        for (const KeyRow& other : rows)
        {
            if (row.normalized.empty() || other.normalized != row.normalized || !Detail::EqualNoCase(other.mod, row.mod))
                continue;
            if (other.modes.empty())
                return std::string();
            for (const RowMode& m : other.modes)
                if (!m.known || m.on)
                    return std::string();
        }
        std::vector<std::string> labels;
        for (const RowMode& m : row.modes)
        {
            if (!m.known || m.on)
                return std::string();
            labels.push_back(m.label);
        }
        return "Held back now: " + JoinWith(labels, " and ") + (labels.size() == 1 ? " is off." : " are off.");
    }

    // One footer line per mod that declared a full takeover, naming its modes:
    // "While Camera editor or Camera playback is on, only CameraControls keys work."
    // A mode under a full mode is covered by its parent and not listed again.
    // Empty when nothing is held back or no mode is a full takeover.
    inline std::vector<std::string> FullTakeoverFooters(const ModeTable& modes, bool holdsBack)
    {
        std::vector<std::string> out;
        if (!holdsBack)
            return out;
        std::vector<std::string> owners;
        for (const ModeInfo& m : modes)
            if (m.full && !m.owner.empty())
                AddOnce(owners, m.owner);
        for (const std::string& owner : owners)
        {
            std::vector<std::string> labels;
            for (const ModeInfo& m : modes)
            {
                if (!m.full || m.owner != owner)
                    continue;
                const std::string parentId = Hooks::Input::KeyModes::ParentOf(m.id);
                const bool covered = std::any_of(modes.begin(), modes.end(),
                    [&](const ModeInfo& p) { return p.full && !parentId.empty() && p.id == parentId; });
                if (!covered)
                    AddOnce(labels, m.label);
            }
            if (labels.empty())
                continue;
            std::string list;
            for (size_t i = 0; i < labels.size(); ++i)
                list += (i == 0 ? "" : (i + 1 == labels.size() ? " or " : ", ")) + labels[i];
            out.push_back("While " + list + " is on, only " + owner + " keys work.");
        }
        return out;
    }

    // The mod names that have a handler on the mouse wheel and declared no use
    // of it (a combination ending in Wheel), in the order given, each once. The
    // loader's own handlers ("") and ones no plugin owns ("unknown") are left out.
    inline std::vector<std::string> WheelSilentMods(const std::vector<std::string>& wheelOwners,
                                                    const std::vector<Declared>&    declared)
    {
        std::vector<std::string> out;
        for (const std::string& owner : wheelOwners)
        {
            if (owner.empty() || owner == "unknown")
                continue;
            bool says = false;
            for (const Declared& d : declared)
            {
                unsigned mods = 0;
                std::string_view base;
                const std::string norm = NormalizeCombo(d.combo);
                Detail::SplitNormalized(norm, mods, base);
                if (base == "wheel" && Detail::EqualNoCase(d.mod, owner)) { says = true; break; }
            }
            if (!says)
                AddOnce(out, owner);
        }
        return out;
    }

    // The footer line, "" when every wheel mod says how it uses the wheel.
    inline std::string WheelFooter(const std::vector<std::string>& silentMods)
    {
        if (silentMods.empty())
            return std::string();
        return "Some mods don't say how they use the mouse wheel: " + JoinWith(silentMods, ", ") + ".";
    }

    // Stable. By key: F-keys by number (F1, F2, ... F10), then single letters,
    // then every other key by name, with the plain key before the same key with
    // modifiers (Ctrl, then Shift, then Alt) and the mod name as the last
    // tie-break. By mod: mod name (case-insensitive), then key order.
    // Descending is the exact reverse comparison; equal rows keep their order.
    inline void SortRows(std::vector<KeyRow>& rows, SortBy by, bool ascending)
    {
        std::vector<Detail::SortInfo> infos;
        infos.reserve(rows.size());
        for (size_t i = 0; i < rows.size(); ++i)
            infos.push_back(Detail::MakeSortInfo(rows[i], i));

        std::stable_sort(infos.begin(), infos.end(),
            [by, ascending](const Detail::SortInfo& a, const Detail::SortInfo& b)
            {
                return ascending ? Detail::CompareRows(a, b, by) < 0
                                 : Detail::CompareRows(b, a, by) < 0;
            });

        // The views in `infos` point into `rows`; read the order out before moving them.
        std::vector<KeyRow> sorted;
        sorted.reserve(rows.size());
        for (const Detail::SortInfo& info : infos)
            sorted.push_back(std::move(rows[info.index]));
        rows = std::move(sorted);
    }

    // A search that names a key: a key or combination followed by a space ("n ",
    // "ctrl+n "). It shows only the rows of that key (any modifiers) or, when the
    // text has modifiers, of exactly that combination.
    struct KeyQuery
    {
        bool        active = false;
        bool        exact  = false;   // the text has modifiers: the combination must match
        std::string normalized;       // NormalizeCombo of the text
        std::string display;          // as the page shows it: "N", "Ctrl+N", "F7"
    };

    // For the models that have no key table of their own.
    struct NoKeyNames
    {
        bool operator()(const std::string&) const { return false; }
    };

    // `isKeyName` is the registry's own lookup, as for UsesKnownWords. Text with no
    // trailing space, or with words that are not keys, is not a key query.
    template <class IsKeyName>
    inline KeyQuery ParseKeyQuery(std::string_view query, IsKeyName isKeyName)
    {
        KeyQuery out;
        while (!query.empty() && query.front() == ' ')
            query.remove_prefix(1);
        if (query.empty() || query.back() != ' ')
            return out;
        const std::string_view text = Detail::TrimSpaces(query);
        if (text.empty() || !UsesKnownWords(text, isKeyName))
            return out;

        out.normalized = NormalizeCombo(text);
        unsigned         mods = 0;
        std::string_view base;
        Detail::SplitNormalized(out.normalized, mods, base);
        out.exact  = mods != 0;
        out.active = !base.empty();
        bool upper = true;
        for (char c : out.normalized)
        {
            out.display += upper ? ((c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c) : c;
            upper = c == '+';
        }
        return out;
    }

    inline bool RowUsesKey(const KeyRow& row, const KeyQuery& key)
    {
        if (key.exact)
            return row.normalized == key.normalized;
        unsigned         mods = 0;
        std::string_view base;
        Detail::SplitNormalized(row.normalized, mods, base);
        return base == key.normalized;
    }

    // The positions of the rows whose combo, mod, description or mode label contain the
    // query, ignoring case. An empty query (or only spaces) matches every row. With
    // `isKeyName`, a key or combination followed by a space matches the rows of that
    // key only (see KeyQuery).
    template <class IsKeyName>
    inline std::vector<size_t> FilterRows(const std::vector<KeyRow>& rows, std::string_view query, IsKeyName isKeyName)
    {
        const KeyQuery key = ParseKeyQuery(query, isKeyName);
        query = Detail::TrimSpaces(query);
        std::vector<size_t> hits;
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const KeyRow& r = rows[i];
            if (key.active)
            {
                if (RowUsesKey(r, key))
                    hits.push_back(i);
                continue;
            }
            if (Detail::ContainsNoCase(r.combo, query) ||
                Detail::ContainsNoCase(r.mod, query) ||
                Detail::ContainsNoCase(r.description, query) ||
                Detail::ContainsNoCase(r.situation, query) ||
                std::any_of(r.modes.begin(), r.modes.end(), [&](const RowMode& m) { return Detail::ContainsNoCase(m.label, query); }))
                hits.push_back(i);
        }
        return hits;
    }

    inline std::vector<size_t> FilterRows(const std::vector<KeyRow>& rows, std::string_view query)
    {
        return FilterRows(rows, query, NoKeyNames());
    }

    // --- The page: one group per key (or per mod), with a line per action ---

    // Key: one group per key combination. Mod: one group per mod. Clash: the
    // Key groups, the ones with a clash first.
    enum class GroupBy { Key, Mod, Clash };

    struct KeyGroup
    {
        std::string         title;           // the key as shown, or the mod's name
        std::vector<size_t> rows;            // positions in the row list, in list order
        bool                clash = false;   // a row of the group is in a clash
    };

    // The groups the page draws. `rows` is in the order SortRows gave it (by key
    // for Key and Clash, by mod for Mod) and `analysis` is Analyze of the same
    // rows. `clashesOnly` and `query` narrow the page as the toggle and the
    // search box do:
    //  - Key and Clash: a group stays, with all its lines, when one of its lines
    //    matches the query (all of them when the query is empty) and, with
    //    `clashesOnly`, when the group has a clash.
    //  - Mod: only the lines that match and, with `clashesOnly`, are in a clash.
    //  - `isKeyName` makes a key followed by a space show only that key (KeyQuery).
    template <class IsKeyName>
    inline std::vector<KeyGroup> GroupRows(const std::vector<KeyRow>& rows, const Analysis& analysis,
                                           GroupBy by, bool clashesOnly, std::string_view query, IsKeyName isKeyName)
    {
        std::vector<char> matches(rows.size(), 0);
        for (size_t i : FilterRows(rows, query, isKeyName))
            matches[i] = 1;

        std::vector<KeyGroup>    groups;
        std::vector<std::string> ids;
        for (size_t i = 0; i < rows.size(); ++i)
        {
            std::string id = by == GroupBy::Mod ? rows[i].mod : rows[i].normalized;
            for (char& c : id)
                c = Detail::Lower(c);
            size_t g = 0;
            while (g < ids.size() && ids[g] != id)
                ++g;
            if (g == ids.size())
            {
                ids.push_back(std::move(id));
                KeyGroup fresh;
                fresh.title = by == GroupBy::Mod ? rows[i].mod : rows[i].combo;
                groups.push_back(std::move(fresh));
            }
            groups[g].rows.push_back(i);
            if (analysis.groups[i] != 0)
                groups[g].clash = true;
        }

        std::vector<KeyGroup> out;
        for (KeyGroup& group : groups)
        {
            if (by == GroupBy::Mod)
            {
                std::vector<size_t> kept;
                for (size_t i : group.rows)
                    if (matches[i] && (!clashesOnly || analysis.groups[i] != 0))
                        kept.push_back(i);
                if (kept.empty())
                    continue;
                group.rows = std::move(kept);
            }
            else
            {
                const bool any = std::any_of(group.rows.begin(), group.rows.end(), [&](size_t i) { return matches[i] != 0; });
                if (!any || (clashesOnly && !group.clash))
                    continue;
            }
            out.push_back(std::move(group));
        }
        if (by == GroupBy::Clash)
            std::stable_partition(out.begin(), out.end(), [](const KeyGroup& g) { return g.clash; });
        return out;
    }

    inline std::vector<KeyGroup> GroupRows(const std::vector<KeyRow>& rows, const Analysis& analysis,
                                           GroupBy by, bool clashesOnly, std::string_view query)
    {
        return GroupRows(rows, analysis, by, clashesOnly, query, NoKeyNames());
    }

    // The line shown when no group is left. "Nothing uses N" when the search names
    // a key no row uses (whatever the Clashes only switch says), else "No clashes."
    // with the switch on, else "Nothing found.".
    template <class IsKeyName>
    inline std::string EmptyText(const std::vector<KeyRow>& rows, bool clashesOnly, std::string_view query, IsKeyName isKeyName)
    {
        const KeyQuery key = ParseKeyQuery(query, isKeyName);
        if (key.active && !std::any_of(rows.begin(), rows.end(), [&](const KeyRow& r) { return RowUsesKey(r, key); }))
            return "Nothing uses " + key.display;
        return clashesOnly ? "No clashes." : "Nothing found.";
    }

    // The numbers at the top of the page and on the "Clashes only" switch.
    struct PageSummary
    {
        int keys      = 0;   // different key combinations
        int actions   = 0;   // rows
        int clashKeys = 0;   // key combinations with a clash
    };

    inline PageSummary Summarize(const std::vector<KeyRow>& rows, const Analysis& analysis)
    {
        PageSummary out;
        out.actions = static_cast<int>(rows.size());
        std::vector<std::string> keys, clashKeys;
        for (size_t i = 0; i < rows.size(); ++i)
        {
            AddOnce(keys, rows[i].normalized);
            if (analysis.groups[i] != 0)
                AddOnce(clashKeys, rows[i].normalized);
        }
        out.keys      = static_cast<int>(keys.size());
        out.clashKeys = static_cast<int>(clashKeys.size());
        return out;
    }

    // Why a row cannot be rebound, "" when it can. A row can be rebound when it
    // is a registered key joined to its owner's Keybind setting (the loader's own
    // two keys have theirs in its settings): that setting is what gets rebound.
    // Every other row is fixed for now.
    inline std::string FixedReason(const KeyRow& row)
    {
        if (row.source == Source::Game)
            return "This is one of the game's own keys, so it can't be changed here.";
        if (row.noClash)
            return "The mod reacts to the mouse wheel and does not say which keys, so there is nothing to change here.";
        if (row.source == Source::Declared)
            return "The mod reads this key itself (the mouse wheel, a click or its own code), so it can't be changed here.";
        if (!row.fromSetting)
            return "The mod sets this key in its code; there is no setting to change.";
        return std::string();
    }

    // The When dot: filled when the action can run now, hollow when it cannot.
    // It cannot run while one of its modes is known and off (every mode of the
    // row is), or, with hold-back on, while another mod's full takeover mode is
    // on and the loader holds this key back.
    inline bool CanRunNow(const KeyRow& row, const ModeTable& modes, bool holdsBack)
    {
        if (row.source == Source::Game)
            return true;   // the loader holds nothing back from the game's own keys
        if (holdsBack && !NeverHeldBack(row))
            for (const ModeInfo& m : modes)
                if (m.full && m.on && !Detail::EqualNoCase(m.owner, row.mod))
                    return false;
        if (row.modes.empty())
            return true;
        for (const RowMode& m : row.modes)
            if (m.on || !m.known)
                return true;
        return false;
    }

    // What `moved` would clash with if its key were `newCombo`, one line per
    // clashing row: "Mod: what it does (when)". Judged as the page judges
    // clashes (RelateRows), so a key held back or shared on purpose is not
    // listed. `skip` is the index of the row `moved` comes from (rows.size()
    // for none). Empty when nothing clashes or the combination is empty.
    inline std::vector<std::string> WouldClashWithRow(const std::vector<KeyRow>& rows, KeyRow moved, size_t skip,
                                                      std::string_view newCombo, bool holdsBack = true,
                                                      const std::vector<SharedKey>& shared = std::vector<SharedKey>())
    {
        std::vector<std::string> out;
        moved.combo      = std::string(Detail::TrimSpaces(newCombo));
        moved.normalized = NormalizeCombo(newCombo);
        if (moved.normalized.empty())
            return out;
        for (size_t j = 0; j < rows.size(); ++j)
        {
            if (j == skip || (moved.regId != 0 && rows[j].regId == moved.regId))
                continue;
            if (RelateRows(moved, rows[j], shared, holdsBack).rel != Rel::Clash)
                continue;
            const std::string& desc = rows[j].description;
            AddOnce(out, rows[j].mod + ": " + (desc.empty() ? std::string("no description") : desc) + " (" + WhenText(rows[j]) + ")");
        }
        return out;
    }

    // The same for the row at `index`.
    inline std::vector<std::string> WouldClashWith(const std::vector<KeyRow>& rows, size_t index, std::string_view newCombo,
                                                   bool holdsBack = true,
                                                   const std::vector<SharedKey>& shared = std::vector<SharedKey>())
    {
        if (index >= rows.size())
            return std::vector<std::string>();
        return WouldClashWithRow(rows, rows[index], index, newCombo, holdsBack, shared);
    }

    // A Keybind setting whose key is not registered now (no key set, or the
    // plugin has not bound it) has no row on the page. This row stands in for it
    // when a new key for it is checked: always on, no registration of its own.
    inline KeyRow RowForSetting(const SettingRow& setting)
    {
        KeyRow row;
        row.mod            = setting.mod;
        row.loaderOwned    = setting.mod == kLoaderModName;
        row.description    = setting.description;
        row.fromSetting    = true;
        row.settingSection = setting.section;
        row.settingKey     = setting.key;
        return row;
    }

    // True when `row` is a key setting that is still among `settings`. A held-back
    // key for a setting that is gone (its plugin was unloaded) must not be saved.
    inline bool SettingStillExists(const std::vector<SettingRow>& settings, const KeyRow& row)
    {
        for (const SettingRow& s : settings)
            if (Detail::EqualNoCase(s.mod, row.mod) && s.section == row.settingSection && s.key == row.settingKey)
                return true;
        return false;
    }
}
