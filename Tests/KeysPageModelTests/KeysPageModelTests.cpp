// KeysPageModelTests: how the Keys page normalizes, joins, groups, sorts and
// filters its rows, with no game and no ImGui. See Tests/README.md.

#include "keys_page_model.h"
#include "hooks/input/game_keys_rules.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

using namespace UI::KeysPageModel;

namespace
{
    int g_failures = 0;

    void Check(bool ok, const char* what)
    {
        std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            ++g_failures;
    }

    Registration Reg(const char* combo, const char* owner, uint64_t id)
    {
        Registration r;
        r.combo = combo;
        r.owner = owner;
        r.id    = id;
        return r;
    }

    SettingRow Setting(const char* mod, const char* section, const char* key, const char* value, const char* description)
    {
        return { mod, section, key, value, description };
    }

    KeyRow Row(const char* combo, const char* mod, uint64_t id = 0)
    {
        KeyRow r;
        r.combo      = combo;
        r.normalized = NormalizeCombo(combo);
        r.mod        = mod;
        r.regId      = id;
        return r;
    }

    bool Order(const std::vector<KeyRow>& rows, std::initializer_list<const char*> combos)
    {
        if (rows.size() != combos.size())
            return false;
        size_t i = 0;
        for (const char* c : combos)
            if (rows[i++].combo != c)
                return false;
        return true;
    }
}

int main()
{
    std::printf("normalize\n");
    Check(NormalizeCombo("F7") == "f7", "a plain key is lower case");
    Check(NormalizeCombo("ctrl+shift+f5") == NormalizeCombo("Shift+Ctrl+F5"), "ctrl+shift+f5 and Shift+Ctrl+F5 are the same");
    Check(NormalizeCombo("Alt+Shift+Ctrl+F5") == "ctrl+shift+alt+f5", "modifiers come out Ctrl, Shift, Alt");
    Check(NormalizeCombo("  Ctrl +  F5 ") == "ctrl+f5", "spaces around tokens are dropped");
    Check(NormalizeCombo("Control+F5") == "ctrl+f5", "control is ctrl");
    Check(NormalizeCombo("Ctrl++F5") == "ctrl+f5", "an empty token is skipped");
    Check(NormalizeCombo("Ctrl+Shift") == "ctrl+shift", "modifiers alone stay");
    Check(NormalizeCombo("") == "" && NormalizeCombo(" + ") == "", "nothing gives nothing");
    Check(NormalizeCombo("F7") != NormalizeCombo("Ctrl+F7"), "a plain key is not the same key with a modifier");
    Check(NormalizeCombo("alt+wheel") == NormalizeCombo("Alt+Wheel"), "wheel is case-insensitive");
    Check(NormalizeCombo("Alt+MouseWheel") == "alt+wheel", "mousewheel is wheel");
    Check(NormalizeCombo("Ctrl+Alt+Wheel") != NormalizeCombo("Ctrl+Wheel"), "Ctrl+Alt+Wheel is not Ctrl+Wheel");
    Check(NormalizeCombo("Ctrl+Click") == NormalizeCombo("Ctrl+LeftMouseButton"), "click is the left mouse button");
    Check(NormalizeCombo("LeftClick") == NormalizeCombo("Click"), "leftclick is click");
    Check(NormalizeCombo("Ctrl+RightClick") == NormalizeCombo("ctrl+RightMouseButton"), "rightclick is the right mouse button");
    Check(NormalizeCombo("MiddleClick") == NormalizeCombo("MiddleMouseButton"), "middleclick is the middle mouse button");

    std::printf("build rows\n");
    {
        const std::vector<Registration> regs = {
            Reg("F7", "PluginA", 1), Reg("Ctrl+F9", "PluginB", 2), Reg("F2", "", 3), Reg("F5", "unknown", 4), Reg("F6", "PluginB", 5) };
        const std::vector<SettingRow> settings = {
            Setting("PluginA", "Keybinds", "ToggleEditor", "f7", "Opens the editor"),
            Setting("PluginB", "Keybinds", "Other", "F9", "Not the same key") };
        const std::vector<KeyRow> rows = BuildRows(regs, settings, {});
        Check(rows.size() == 5, "one row per registration");
        Check(rows[0].fromSetting && rows[0].description == "Opens the editor", "joins a setting of the same mod and combination (case-insensitive value)");
        Check(rows[0].settingSection == "Keybinds" && rows[0].settingKey == "ToggleEditor", "the row names its setting");
        Check(rows[0].source == Source::Registered && rows[0].mod == "PluginA" && rows[0].normalized == "f7", "mod and normalized text");
        Check(!rows[1].fromSetting && rows[1].description.empty(), "Ctrl+F9 does not join a setting on plain F9");
        Check(rows[2].loaderOwned && rows[2].mod == kLoaderModName && !rows[2].fromSetting, "an empty owner is the loader");
        Check(!rows[3].loaderOwned && rows[3].mod == kUnknownModName, "unknown owner is shown as Unknown");
        Check(!rows[4].fromSetting && rows[4].description.empty(), "a registration with no setting has no description");
    }
    {
        // The loader's own keys: an owner of "" joined to a setting under the loader's name is rebindable like a mod's.
        const std::vector<Registration> regs = { Reg("F2", "", 1), Reg("Tilde", "", 2), Reg("F9", "", 3) };
        const std::vector<SettingRow> settings = {
            Setting(kLoaderModName, "UI", "OpenKey", "F2", "Opens and closes this window."),
            Setting(kLoaderModName, "Console", "OpenKey", "Tilde", "Opens and closes the console.") };
        const std::vector<KeyRow> rows = BuildRows(regs, settings, {});
        Check(rows[0].loaderOwned && rows[0].fromSetting && rows[0].settingSection == "UI" && rows[0].settingKey == "OpenKey", "the loader's F2 row joins its setting");
        Check(rows[1].fromSetting && rows[1].settingSection == "Console", "the loader's Tilde row joins its setting");
        Check(FixedReason(rows[0]).empty() && FixedReason(rows[1]).empty(), "both loader rows are rebindable");
        Check(!rows[2].fromSetting && !FixedReason(rows[2]).empty(), "a loader key with no setting (config without the settings) stays fixed, with a reason");
        const std::vector<KeyRow> bare = BuildRows(regs, {}, {});
        Check(!bare[0].fromSetting && !FixedReason(bare[0]).empty(), "without the loader settings the rows are fixed as before");
        // Moving F2 onto a key PluginA uses is a clash, and the page says who.
        const std::vector<Registration> both = { Reg("F2", "", 1), Reg("F6", "PluginA", 2) };
        const std::vector<KeyRow> two = BuildRows(both, { settings[0] }, {});
        Check(!WouldClashWith(two, 0, "F6").empty() && WouldClashWith(two, 0, "F7").empty(), "rebinding the loader's F2 to F6 clashes with PluginA, F7 does not");
        Check(!WouldClashWith(two, 0, "F2").empty() == false, "the loader's own key is not a clash with itself");
    }
    {
        // A mouse button is a key name too: a registration joined to a Keybind setting of the same value is rebindable.
        const std::vector<Registration> regs = { Reg("MiddleMouseButton", "PluginA", 1), Reg("RightMouseButton", "PluginA", 2) };
        const std::vector<SettingRow> settings = {
            Setting("PluginA", "Keys", "Pick", "MiddleMouseButton", "Picks the item."),
            Setting("PluginA", "Keys", "Menu", "RightMouseButton", "Opens the menu.") };
        const std::vector<KeyRow> rows = BuildRows(regs, settings, {});
        Check(rows[0].fromSetting && FixedReason(rows[0]).empty(), "a MiddleMouseButton key joined to its setting is rebindable");
        Check(rows[1].fromSetting && FixedReason(rows[1]).empty(), "a RightMouseButton key joined to its setting is rebindable");
    }
    {
        Registration other = Reg("F7", "PluginB", 9);
        const std::vector<SettingRow> settings = { Setting("PluginA", "S", "K", "F7", "A's key") };
        const std::vector<KeyRow> rows = BuildRows({ other }, settings, {});
        Check(rows.size() == 1 && !rows[0].fromSetting, "a setting of another mod is not joined");
    }
    {
        Registration press = Reg("F7", "PluginA", 7);
        Registration release = Reg("F7", "PluginA", 7);
        release.onRelease = true;
        release.blocking  = true;
        const std::vector<KeyRow> rows = BuildRows({ press, release }, {}, {});
        Check(rows.size() == 1 && rows[0].blocksGame, "the same callback on the same key is one row");
    }
    {
        const std::vector<SettingRow> settings = {
            Setting("PluginA", "S", "First", "F7", "first"), Setting("PluginA", "S", "Second", "F7", "second") };
        const std::vector<KeyRow> rows = BuildRows({ Reg("F7", "PluginA", 1), Reg("F7", "PluginA", 2) }, settings, {});
        Check(rows.size() == 2 && rows[0].description == "first" && rows[1].description == "second", "two keys of one mod on one combination take a setting each");
    }

    std::printf("declared rows\n");
    {
        const std::vector<Registration> regs = { Reg("Alt+LeftMouseButton", "PluginA", 1) };
        const std::vector<Declared> decl = { { "PluginA", "alt+click", "Marks the spot" } };
        const std::vector<KeyRow> rows = BuildRows(regs, {}, decl);
        Check(rows.size() == 1 && rows[0].description == "Marks the spot" && rows[0].source == Source::Registered, "declared and registered of one mod merge into one row");
    }
    {
        const std::vector<SettingRow> settings = { Setting("PluginA", "S", "K", "F7", "from the setting") };
        const std::vector<Declared> decl = { { "PluginA", "F7", "declared text" } };
        const std::vector<KeyRow> rows = BuildRows({ Reg("F7", "PluginA", 1) }, settings, decl);
        Check(rows.size() == 1 && rows[0].description == "from the setting", "a setting's description is kept");
    }
    {
        const std::vector<Declared> decl = { { "PluginA", "Alt+Wheel", "Zoom" }, { "PluginA", "alt + wheel", "Zoom" } };
        const std::vector<KeyRow> rows = BuildRows({}, {}, decl);
        Check(rows.size() == 1 && rows[0].source == Source::Declared && !rows[0].fromSetting && rows[0].description == "Zoom", "a declared key with no registration is its own declared row, once");
        Check(rows[0].combo == "Alt+Wheel" && rows[0].mod == "PluginA" && !rows[0].loaderOwned, "its text and mod are as declared");
    }
    {
        const std::vector<Declared> decl = { { "PluginB", "Alt+Wheel", "x" } };
        const std::vector<KeyRow> rows = BuildRows({ Reg("F7", "PluginA", 1) }, {}, decl);
        Check(rows.size() == 2 && rows[1].source == Source::Declared, "a declared key of another mod does not merge");
    }

    std::printf("known words\n");
    {
        const auto isKey = [](const std::string& n) { return n == "F7" || n == "R" || n == "Escape" || n == "SpaceBar"; };
        Check(UsesKnownWords("F7", isKey) && UsesKnownWords("ctrl + F7", isKey) && UsesKnownWords("Shift+Alt+R", isKey), "key names and modifiers are known");
        Check(UsesKnownWords("Alt+Wheel", isKey) && UsesKnownWords("Ctrl+MouseWheel", isKey) && UsesKnownWords("Ctrl+Click", isKey) && UsesKnownWords("RightClick", isKey), "wheel and click words are known");
        Check(!UsesKnownWords("Esc", isKey) && !UsesKnownWords("Space", isKey) && !UsesKnownWords("1", isKey), "names the registry does not know are not");
        Check(!UsesKnownWords("Ctrl+Alt+Whel", isKey) && !UsesKnownWords("Foo+F7", isKey), "one unknown word spoils the combination");
        Check(!UsesKnownWords("", isKey) && !UsesKnownWords(" + ", isKey) && !UsesKnownWords("Ctrl", isKey) && !UsesKnownWords("Shift+Alt", isKey), "no key at all is not a combination");
    }

    std::printf("clashes\n");
    {
        const std::vector<KeyRow> rows = { Row("F7", "PluginA", 1), Row("F7", "PluginB", 2) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] != 0 && g[0] == g[1], "two mods on F7 clash");
    }
    {
        const std::vector<KeyRow> rows = { Row("F7", "PluginA", 1), Row("Ctrl+F7", "PluginB", 2) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] == 0 && g[1] == 0, "plain F7 and Ctrl+F7 do not clash");
    }
    {
        const std::vector<KeyRow> rows = { Row("F8", "PluginA", 5), Row("F8", "PluginA", 5) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] == 0 && g[1] == 0, "the same registration listed twice does not clash");
    }
    {
        const std::vector<KeyRow> rows = { Row("F9", "PluginA", 1), Row("F8", "PluginB", 2), Row("shift+f9", "PluginC", 3), Row("f9", "PluginD", 4), Row("F10", "PluginE", 5) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] != 0 && g[0] == g[3] && g[1] == 0 && g[2] == 0 && g[4] == 0, "one clash among five rows, the rest clear");
    }
    {
        const std::vector<KeyRow> rows = { Row("F7", "PluginA", 1), Row("F7", "PluginA", 2) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] != 0 && g[0] == g[1], "two keys of the same mod on one combination clash");
    }
    {
        const std::vector<KeyRow> rows = { Row("F7", "PluginA", 1), Row("F7", "PluginB", 2), Row("F9", "PluginA", 3), Row("F9", "PluginB", 4) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] != 0 && g[2] != 0 && g[0] != g[2] && g[0] == g[1] && g[2] == g[3], "two clashes get two group numbers");
    }
    {
        KeyRow press = Row("F7", "PluginA", 1);
        KeyRow release = Row("F7", "PluginA", 2);
        release.onRelease = true;
        const std::vector<int> g = MarkClashes({ press, release });
        Check(g[0] == 0 && g[1] == 0, "a press and a release on one key do not clash");
    }
    {
        const std::vector<Declared> decl = { { "PluginA", "Alt+Wheel", "a" }, { "PluginB", "alt+wheel", "b" } };
        const std::vector<int> g = MarkClashes(BuildRows({}, {}, decl));
        Check(g[0] != 0 && g[0] == g[1], "declared against declared of different mods clash");
    }
    {
        const std::vector<Declared> decl = { { "PluginA", "Ctrl+Wheel", "a" }, { "PluginB", "Ctrl+Alt+Wheel", "b" }, { "PluginC", "Alt+Wheel", "c" }, { "PluginD", "Wheel", "d" } };
        const std::vector<int> g = MarkClashes(BuildRows({}, {}, decl));
        Check(g[0] == 0 && g[1] == 0 && g[2] == 0 && g[3] == 0, "wheel combinations with different modifier sets do not clash");
    }
    {
        const std::vector<Declared> decl = { { "PluginB", "Wheel", "b" } };
        const std::vector<int> g = MarkClashes(BuildRows({ Reg("F7", "PluginA", 1) }, {}, decl));
        Check(g[0] == 0 && g[1] == 0, "a wheel row and a plain key do not clash");
    }
    {
        Registration release = Reg("F7", "PluginA", 1);
        release.onRelease = true;
        const std::vector<Declared> decl = { { "PluginB", "F7", "b" } };
        const std::vector<int> g = MarkClashes(BuildRows({ release }, {}, decl));
        Check(g.size() == 2 && g[0] == 0 && g[1] == 0, "a registered release and another mod's declared key on one combination do not clash");
    }
    {
        const std::vector<Declared> decl = { { "PluginA", "Alt+Wheel", "b" } };
        const std::vector<int> g = MarkClashes(BuildRows({ Reg("Alt+Wheel", "PluginA", 1) }, {}, decl));
        Check(g.size() == 1 && g[0] == 0, "a registered row and a declared row of the same mod are one row, no clash");
    }
    {
        const std::vector<Declared> decl = { { "PluginB", "Alt+Wheel", "b" } };
        std::vector<Registration> regs = { Reg("Alt+LeftMouseButton", "PluginA", 1) };
        std::vector<KeyRow> rows = BuildRows(regs, {}, decl);
        rows.push_back(Row("Alt+Wheel", "PluginA", 2));
        const std::vector<int> g = MarkClashes(rows);
        Check(g.size() == 3 && g[1] != 0 && g[1] == g[2], "a declared row clashes with a registered row of another mod");
    }

    {
        Registration wa = Reg("Wheel handler", "PluginA", 0);
        Registration wb = Reg("Wheel handler", "PluginB", 0);
        wa.noClash = wb.noClash = true;
        wa.description = "Reacts to the mouse wheel";
        const std::vector<KeyRow> rows = BuildRows({ wa, wb }, {}, {});
        const std::vector<int> g = MarkClashes(rows);
        Check(rows.size() == 2 && g[0] == 0 && g[1] == 0, "handler lines of two mods are not a clash");
        Check(rows[0].description == "Reacts to the mouse wheel" && rows[1].description.empty(), "a registration's own description is kept");
    }

    std::printf("sort\n");
    {
        std::vector<KeyRow> rows = { Row("F10", "B"), Row("Delete", "A"), Row("F2", "C"), Row("Ctrl+F2", "A"), Row("X", "B"), Row("A", "C") };
        SortRows(rows, SortBy::Key, true);
        Check(Order(rows, { "F2", "Ctrl+F2", "F10", "A", "X", "Delete" }), "by key: F-keys by number, then letters, then others, plain before modified");
        SortRows(rows, SortBy::Key, false);
        Check(Order(rows, { "Delete", "X", "A", "F10", "Ctrl+F2", "F2" }), "by key descending is the reverse");
    }
    {
        std::vector<KeyRow> rows = { Row("F3", "beta"), Row("F2", "Alpha"), Row("F1", "beta"), Row("F9", "Alpha") };
        SortRows(rows, SortBy::Mod, true);
        Check(Order(rows, { "F2", "F9", "F1", "F3" }), "by mod: name ignoring case, then key");
        SortRows(rows, SortBy::Mod, false);
        Check(Order(rows, { "F3", "F1", "F9", "F2" }), "by mod descending is the reverse");
    }
    {
        std::vector<KeyRow> rows = { Row("F5", "A", 1), Row("F5", "A", 2), Row("F5", "A", 3) };
        SortRows(rows, SortBy::Key, true);
        Check(rows[0].regId == 1 && rows[1].regId == 2 && rows[2].regId == 3, "equal rows keep their order");
        SortRows(rows, SortBy::Key, false);
        Check(rows[0].regId == 1 && rows[1].regId == 2 && rows[2].regId == 3, "equal rows keep their order when descending too");
    }

    std::printf("filter\n");
    {
        std::vector<KeyRow> rows = { Row("F7", "PluginA"), Row("Ctrl+F9", "PluginB"), Row("N", "PluginC") };
        rows[1].description = "Shows the Overlay";
        Check(FilterRows(rows, "").size() == 3, "an empty query matches every row");
        Check(FilterRows(rows, "   ").size() == 3, "a query of spaces matches every row");
        const std::vector<size_t> byKey = FilterRows(rows, "f7");
        Check(byKey.size() == 1 && byKey[0] == 0, "matches the key, ignoring case");
        const std::vector<size_t> byMod = FilterRows(rows, "PLUGINB");
        Check(byMod.size() == 1 && byMod[0] == 1, "matches the mod, ignoring case");
        const std::vector<size_t> byText = FilterRows(rows, "overlay");
        Check(byText.size() == 1 && byText[0] == 1, "matches the description, ignoring case");
        Check(FilterRows(rows, "zzz").empty(), "no match gives nothing");
        Check(FilterRows(rows, "ctrl+f").size() == 1, "matches across the key text");
    }
    {
        std::vector<KeyRow> rows = { Row("F7", "PluginA") };
        Check(FilterRows(rows, "desc").empty() && FilterRows(rows, "").size() == 1, "a row with no description is matched by key and mod only");
    }

    std::printf("filter by key name and a space\n");
    {
        const auto isKey = [](const std::string& name)
        {
            for (const char* known : { "n", "f7", "f9", "tab", "insert", "end", "x" })
                if (Detail::EqualNoCase(name, known))
                    return true;
            return false;
        };
        std::vector<KeyRow> rows = {
            Row("N", "ModA"), Row("Shift+N", "ModB"), Row("Ctrl+N", "ModC"), Row("Ctrl+Shift+N", "ModD"),
            Row("Insert", "ModE"), Row("End", "ModF"), Row("F7", "ModG"), Row("Tab", "ModH") };
        rows[4].description = "Spawns an item";

        const auto same = [](const std::vector<size_t>& got, const std::vector<size_t>& want)
        {
            return got == want;
        };
        Check(same(FilterRows(rows, "n ", isKey), { 0, 1, 2, 3 }), "a key and a space shows that key with or without modifiers, not Insert or End");
        Check(same(FilterRows(rows, "n"), { 0, 1, 2, 3, 4, 5 }) && same(FilterRows(rows, "n", isKey), { 0, 1, 2, 3, 4, 5 }),
              "a key with no space is still the substring search");
        Check(same(FilterRows(rows, "f7 ", isKey), { 6 }), "a named key and a space shows only that key");
        Check(same(FilterRows(rows, "tab ", isKey), { 7 }), "tab and a space shows only Tab");
        Check(same(FilterRows(rows, "ctrl+n ", isKey), { 2 }), "a combination and a space shows exactly that combination");
        Check(same(FilterRows(rows, "shift+ctrl+n ", isKey), { 3 }), "the modifiers may come in any order");
        Check(same(FilterRows(rows, "N ", isKey), FilterRows(rows, "n ", isKey)) && same(FilterRows(rows, "CTRL+N ", isKey), { 2 }),
              "the key and modifier spelling ignore case");
        Check(same(FilterRows(rows, "control+n ", isKey), { 2 }), "control is accepted for ctrl");
        Check(same(FilterRows(rows, "  n   ", isKey), { 0, 1, 2, 3 }), "leading spaces and several trailing spaces are fine");
        Check(same(FilterRows(rows, "  ctrl+n    ", isKey), { 2 }), "the same for a combination");
        Check(same(FilterRows(rows, "spawns ", isKey), { 4 }), "text that is not a key searches as before, trailing space or not");
        Check(same(FilterRows(rows, "mode ", isKey), { 4 }), "a mod name and a space searches as before");
        Check(same(FilterRows(rows, "n", NoKeyNames()), FilterRows(rows, "n ", NoKeyNames())), "without a key table a trailing space changes nothing");
        Check(same(FilterRows(rows, "ctrl ", isKey), { 2, 3 }), "modifiers alone are not a key: the plain search runs");
        Check(same(FilterRows(rows, "nothing ", isKey), {}), "unknown text with a space and no match gives nothing");

        Analysis analysis = Analyze(rows);
        const std::vector<KeyGroup> groups = GroupRows(rows, analysis, GroupBy::Key, false, "n ", isKey);
        Check(groups.size() == 4 && groups[0].title == "N", "the page shows only the groups of that key");
        Check(GroupRows(rows, analysis, GroupBy::Mod, false, "ctrl+n ", isKey).size() == 1, "by mod only the matching mod line stays");

        Check(EmptyText(rows, false, "x ", isKey) == "Nothing uses X", "a key nobody uses gives Nothing uses X");
        Check(EmptyText(rows, false, "ctrl+x ", isKey) == "Nothing uses Ctrl+X", "a combination nobody uses names the combination");
        Check(EmptyText(rows, false, "Ctrl+F9 ", isKey) == "Nothing uses Ctrl+F9", "the key is named as the page shows it");
        Check(EmptyText(rows, false, "zzz ", isKey) == "Nothing found.", "other text keeps Nothing found.");
        Check(EmptyText(rows, true, "zzz", isKey) == "No clashes.", "the clashes only wording is kept");
        Check(EmptyText(rows, false, "x", isKey) == "Nothing found.", "a key with no space keeps Nothing found.");
        Check(EmptyText(rows, false, "n ", isKey) == "Nothing found.", "a key that is used never says Nothing uses");
    }

    std::printf("modes\n");
    {
        // PluginA owns the camera modes, PluginB the building ones; "drone" is reported by a third.
        const ModeTable modes = {
            { "world", "In a world", "In a world", "", false },
            { "editor", "Camera editor", "Camera editor", "PluginA", true },
            { "playback", "Camera playback", "Camera playback", "PluginA", false },
            { "building", "Building", "Building", "PluginB", false },
            { "building.hold", "Holding a piece", "Building > Holding a piece", "PluginB", false },
            { "building.replace", "Replacing a piece", "Building > Replacing a piece", "PluginB", false },
            { "building.drag", "Dragging", "Building > Dragging", "PluginB", false },
            { "drone", "Drone out", "Drone out", "PluginC", false },
        };
        const auto declare = [](const char* mod, const char* combo, const char* text, const char* mode = "")
        {
            return Declared{ mod, combo, text, mode };
        };
        const auto build = [&](std::vector<Declared> decl)
        {
            return BuildRows({}, {}, decl, modes);
        };
        const auto find = [](const std::vector<KeyRow>& rows, const char* mod, const char* combo) -> const KeyRow*
        {
            for (const KeyRow& r : rows)
                if (r.mod == mod && r.normalized == NormalizeCombo(combo))
                    return &r;
            return nullptr;
        };
        const auto clashes = [](const std::vector<KeyRow>& rows) { return Analyze(rows).clashRows; };
        const auto hasText = [](const Analysis& a, size_t row, bool clash, const char* text)
        {
            for (const RowNote& n : a.notes[row])
                if (n.clash == clash && n.text == text)
                    return true;
            return false;
        };

        // F7: a key that needs the world against one that always works: a clash.
        {
            const auto rows = build({ declare("PluginA", "F7", "Open the editor", "world"), declare("PluginB", "F7", "Show the timer") });
            Check(clashes(rows) == 2, "F7 in a world against always is a clash");
            const Analysis a = Analyze(rows);
            Check(hasText(a, 0, true, "Clash with PluginB: Show the timer (Always)"), "the clash line names the mod, the action and when");
            Check(a.notes[0].size() == 1, "a clash row has no note as well");
        }
        // F8: a takeover mode against always is a note, not a clash.
        {
            auto rows = build({ declare("PluginA", "F8", "Play", "editor"), declare("PluginA", "F8", "Play", "playback"), declare("PluginB", "F8", "Open the window") });
            Check(rows.size() == 2, "one mod and combo in two modes with one description is one row");
            const KeyRow* a = find(rows, "PluginA", "F8");
            Check(a && WhenText(*a) == "Camera editor / Camera playback", "the merged row lists both modes");
            const Analysis an = Analyze(rows, false);
            Check(an.clashRows == 0, "a takeover against always is no clash");
            Check(hasText(an, 0, false, "Also used by PluginB") && hasText(an, 1, false, "Also used by PluginA"), "both rows get the neutral note");
            Check(!an.notes[0][0].clash, "the note is not a clash");
        }
        // F9: editor against two world keys: notes for the editor, a clash for the two.
        {
            const auto rows = build({ declare("PluginA", "F9", "Hide", "editor"), declare("PluginB", "F9", "No clip", "world"), declare("PluginC", "F9", "Fly", "world") });
            const Analysis an = Analyze(rows, false);
            Check(an.clashRows == 2 && an.groups[0] == 0 && an.groups[1] != 0 && an.groups[1] == an.groups[2], "the two world keys clash, the editor does not");
            Check(hasText(an, 0, false, "Also used by PluginB, PluginC"), "the editor row names both partners on one line");
            Check(hasText(an, 1, false, "Also used by PluginA"), "a world row notes the editor");
        }
        // building against drone: two unrelated takeovers clash.
        {
            const auto rows = build({ declare("PluginB", "G", "Grab", "building"), declare("PluginC", "G", "Mine", "drone") });
            Check(clashes(rows) == 2, "two unrelated takeover modes clash");
        }
        // building against building.drag: the child is the more specific one: a note.
        {
            const auto rows = build({ declare("PluginB", "Ctrl+Wheel", "Next tool", "building"), declare("PluginD", "Ctrl+Wheel", "Drag", "building.drag") });
            const Analysis an = Analyze(rows);
            Check(an.clashRows == 0 && !an.notes[0].empty() && !an.notes[1].empty(), "parent and child mode: a note, no clash");
        }
        // siblings of one owner never meet.
        {
            const auto rows = build({ declare("PluginB", "Alt+Wheel", "Spin", "building.hold"), declare("PluginB", "Alt+Wheel", "Slide", "building.replace") });
            Check(rows.size() == 2 && Analyze(rows).notes[0].empty() && clashes(rows) == 0, "siblings of one owner do not clash and carry no note");
        }
        // a mode nobody declared counts as always.
        {
            const auto rows = build({ declare("PluginA", "F4", "A", "nothing.here"), declare("PluginB", "F4", "B") });
            Check(rows[0].modes.empty() && WhenText(rows[0]) == "Always" && clashes(rows) == 2, "an unknown mode is always");
        }
        // the different description is a different row; the label is searched.
        {
            const auto rows = build({ declare("PluginB", "Ctrl+Wheel", "Next tool", "building.hold"), declare("PluginB", "Ctrl+Wheel", "Size", "building.replace") });
            Check(rows.size() == 2, "two descriptions in two modes are two rows");
            Check(FilterRows(rows, "replacing").size() == 1 && FilterRows(rows, "REPLACING")[0] == 1, "search matches the mode label");
            Check(rows[0].modes[0].path == "Building > Holding a piece", "the row keeps the parent path for the tooltip");
        }
        // a registration takes the modes of its declared uses and keeps its setting.
        {
            const auto rows = BuildRows({ Reg("F8", "PluginA", 1) }, { Setting("PluginA", "Keys", "Play", "F8", "Starts playback") },
                                        { declare("PluginA", "F8", "Play the path", "editor"), declare("PluginA", "F8", "Play the path", "playback") }, modes);
            Check(rows.size() == 1 && rows[0].fromSetting && rows[0].description == "Starts playback" && rows[0].modes.size() == 2,
                  "a registered key with a setting gets the modes and keeps its Rebind");
        }
        // One mod and combo, the same text, a mode and no mode: one Always row in either order.
        {
            const auto first = build({ declare("PluginA", "Ctrl+Wheel", "Zoom", "editor"), declare("PluginA", "Ctrl+Wheel", "Zoom") });
            const auto second = build({ declare("PluginA", "Ctrl+Wheel", "Zoom"), declare("PluginA", "Ctrl+Wheel", "Zoom", "editor") });
            Check(first.size() == 1 && second.size() == 1, "a mode and no mode with one text are one row, in either order");
            Check(first[0].modes.empty() && WhenText(first[0]) == "Always", "mode first, then always: the row reads Always");
            Check(second[0].modes.empty() && WhenText(second[0]) == "Always", "always first, then a mode: the row reads Always");
            const auto three = build({ declare("PluginA", "Ctrl+Wheel", "Zoom", "editor"), declare("PluginA", "Ctrl+Wheel", "Zoom", "playback"), declare("PluginA", "Ctrl+Wheel", "Zoom") });
            Check(three.size() == 1 && three[0].modes.empty(), "two modes then always: one Always row");
            const auto split1 = build({ declare("PluginA", "Ctrl+Wheel", "Zoom", "editor"), declare("PluginA", "Ctrl+Wheel", "Reset") });
            const auto split2 = build({ declare("PluginA", "Ctrl+Wheel", "Reset"), declare("PluginA", "Ctrl+Wheel", "Zoom", "editor") });
            Check(split1.size() == 2 && split2.size() == 2, "different texts stay two rows, in either order");
            Check(clashes(split1) == clashes(split2), "and the clash count does not depend on the order");
            // The merged Always row still clashes with another mod's Always key (the case that was hidden).
            const auto vs = build({ declare("PluginA", "F6", "Zoom", "editor"), declare("PluginA", "F6", "Zoom"), declare("PluginB", "F6", "Timer") });
            Check(clashes(vs) == 2, "the merged Always row clashes with another mod's Always key");
        }
        // the dot: a mode that is on is on in the row.
        {
            const auto rows = build({ declare("PluginA", "F9", "Hide", "editor") });
            Check(rows[0].modes[0].on, "the row knows its mode is on");
        }

        // The wording: neutral in step 1, takes and held back in step 2; both are tested.
        {
            NoteParts p;
            p.partners = { "PluginB", "PluginC" };
            p.beaten = { "PluginB" };
            p.beatenBy = { "PluginC" };
            p.beatenByWhile = { "Camera editor", "Camera playback" };
            const auto neutral = NoteLines(p, false);
            Check(neutral.size() == 1 && neutral[0] == "Also used by PluginB, PluginC", "no hold back: Also used by");
            const auto held = NoteLines(p, true);
            Check(held.size() == 2 && held[0] == "Takes this key from PluginB" && held[1] == "Held back while Camera editor / Camera playback (PluginC)",
                  "hold back: Takes this key and Held back");
            Check(NoteLines(p) == held, "hold-back wording is the default");
        }

        // Step 2: the loader holds keys back. PluginA's camera modes are full takeovers.
        {
            const ModeTable kmodes = {
                { "world",            "In a world",        "In a world",         "",        false, true,  false },
                { "editor",           "Camera editor",     "Camera editor",      "PluginA", true,  true,  true  },
                { "playback",         "Camera playback",   "Camera playback",    "PluginA", false, true,  true  },
                { "editor.tool",      "Camera tool",       "Camera editor > Camera tool", "PluginA", true, true, true },
                { "building",         "Building",          "Building",           "PluginB", false, true,  false },
                { "drone",            "Drone out",         "Drone out",          "PluginC", false, true,  false },
                { "panel",            "Drone menu",        "Drone menu",         "PluginC", false, false, false },
            };
            const auto kbuild = [&](std::vector<Declared> decl, std::vector<Registration> regs = {})
            {
                return BuildRows(regs, {}, decl, kmodes);
            };
            const auto count = [](const Analysis& a, size_t row) { return a.notes[row].size(); };

            // E and G: the camera editor (full) against the drone (ordinary): the camera wins, no clash.
            {
                const auto rows = kbuild({ declare("PluginA", "E", "Fly up", "editor"), declare("PluginC", "E", "Interact", "drone") });
                const Analysis an = Analyze(rows);
                Check(an.clashRows == 0, "a full takeover against another mod's takeover is no clash");
                Check(hasText(an, 0, false, "Takes this key from PluginC") && count(an, 0) == 1, "the full takeover side says it takes the key");
                Check(hasText(an, 1, false, "Held back while Camera editor (PluginA)") && count(an, 1) == 1, "the other side says it is held back while the editor is on");
            }
            // F8: the editor and playback against an always key: the exact wording on both sides.
            {
                const auto rows = kbuild({ declare("PluginA", "F8", "Play", "editor"), declare("PluginA", "F8", "Play", "playback"), declare("PluginB", "F8", "Open the window") });
                const Analysis an = Analyze(rows);
                Check(an.clashRows == 0, "a full takeover against an always key is no clash");
                Check(hasText(an, 0, false, "Takes this key from PluginB"), "takeover row: Takes this key from <mod>");
                Check(hasText(an, 1, false, "Held back while Camera editor / Camera playback (PluginA)"), "other row: Held back while <modes> (<mod>)");
            }
            // F9: the editor against two world keys: the two clash, the editor does not.
            {
                const auto rows = kbuild({ declare("PluginA", "F9", "Hide", "editor"), declare("PluginB", "F9", "No clip", "world"), declare("PluginC", "F9", "Fly", "world") });
                const Analysis an = Analyze(rows);
                Check(an.clashRows == 2 && an.groups[0] == 0 && an.groups[1] != 0 && an.groups[1] == an.groups[2], "the camera key takes F9 from two world keys that still clash with each other");
                Check(hasText(an, 0, false, "Takes this key from PluginB, PluginC"), "the takeover row names both mods");
                Check(hasText(an, 1, true, "Clash with PluginC: Fly (In a world)") && hasText(an, 1, false, "Held back while Camera editor (PluginA)"),
                      "a world row has its clash and its hold-back note");
            }
            // A mode under a full mode is full too (the loader marks it): the child wins likewise.
            {
                const auto rows = kbuild({ declare("PluginA", "H", "Tool key", "editor.tool"), declare("PluginC", "H", "Do", "drone") });
                Check(Analyze(rows).clashRows == 0, "a full descendant mode takes the key as well");
            }
            // F7: both always or world: still a clash, whatever the camera does.
            {
                const auto rows = kbuild({ declare("PluginA", "F7", "Open the editor", "world"), declare("PluginB", "F7", "Show the timer") });
                const Analysis an = Analyze(rows);
                Check(an.clashRows == 2 && hasText(an, 0, true, "Clash with PluginB: Show the timer (Always)"), "F7 in a world against always is an orange clash");
            }
            // Two takeover modes, neither full: still a clash.
            {
                const auto rows = kbuild({ declare("PluginB", "G", "Grab", "building"), declare("PluginC", "G", "Mine", "drone") });
                Check(Analyze(rows).clashRows == 2, "two takeover modes that are not full still clash");
            }
            // Two full takeovers of two mods clash (neither wins).
            {
                ModeTable two = kmodes;
                two.push_back({ "sweep", "Sweep", "Sweep", "PluginC", false, true, true });
                const auto rows = BuildRows({}, {}, { declare("PluginA", "J", "Do", "editor"), declare("PluginC", "J", "Do", "sweep") }, two);
                Check(Analyze(rows).clashRows == 2, "two full takeovers of different mods clash");
            }
            // One row takes from one mod and is held back by another: both notes, no clash.
            {
                const auto rows = kbuild({ declare("PluginA", "K", "Do", "editor"), declare("PluginA", "K", "Do", "world"), declare("PluginC", "K", "Mine", "drone") });
                const Analysis an = Analyze(rows);
                Check(rows.size() == 2 && an.clashRows == 0, "wins on both sides without a clash pair is no clash");
                Check(hasText(an, 0, false, "Takes this key from PluginC") && hasText(an, 0, false, "Held back while Drone out (PluginC)") && count(an, 0) == 2,
                      "and the row gets both notes");
            }
            // The loader's own key and an Unknown owner are never held back: a clash.
            {
                const auto rows = kbuild({ declare("PluginA", "F2", "Fly", "editor") }, { Reg("F2", "", 1), Reg("F2", "unknown", 2) });
                const Analysis an = Analyze(rows);
                Check(rows.size() == 3 && an.clashRows == 3, "the loader's key and an unknown owner's key clash with a mode key");
                Check(Analyze(rows, false).clashRows == 2, "with hold-back off the mode key is only noted: just the loader and unknown keys clash");
            }
            // Shared keys, both orders.
            {
                const std::vector<SharedKey> byC = { { "PluginC", "F10", "PluginB" } };
                const std::vector<SharedKey> byB = { { "PluginB", "F10", "PluginC" } };
                const auto rows = kbuild({ declare("PluginB", "F10", "Open the menu"), declare("PluginC", "F10", "Toggle the window") });
                const Analysis none = Analyze(rows, true, {});
                Check(none.clashRows == 2, "without a shared declaration the two F10 keys clash");
                for (const auto* s : { &byC, &byB })
                {
                    const Analysis an = Analyze(rows, true, *s);
                    Check(an.clashRows == 0 && !an.notes[0][0].clash, s == &byC ? "shared by one side: no clash" : "shared by the other side: no clash");
                    Check(hasText(an, 0, false, "Shared with PluginC") && hasText(an, 1, false, "Shared with PluginB") && count(an, 0) == 1 && count(an, 1) == 1,
                          "both rows say Shared with the other mod");
                }
                const auto spelled = Analyze(rows, true, { { "pluginc", "f10", "PLUGINB" } });
                Check(spelled.clashRows == 0 && hasText(spelled, 0, false, "Shared with PluginC"), "mod names and the combination are compared without case");
                Check(Analyze(rows, false, byC).clashRows == 0 && hasText(Analyze(rows, false, byC), 1, false, "Shared with PluginB"),
                      "shared keys read the same with hold-back off");
                // Another mod on F10 still clashes with both.
                const auto three = kbuild({ declare("PluginB", "F10", "Open the menu"), declare("PluginC", "F10", "Toggle the window"), declare("PluginD", "F10", "Other") });
                const Analysis a3 = Analyze(three, true, byC);
                Check(a3.clashRows == 3 && hasText(a3, 0, true, "Clash with PluginD: Other (Always)") && hasText(a3, 1, true, "Clash with PluginD: Other (Always)"),
                      "a third mod on the shared key clashes with both");
                Check(!hasText(a3, 0, true, "Clash with PluginC: Toggle the window (Always)"), "and the shared pair does not clash with each other");
                // The player rebinds one side: the note and the sharing go.
                const auto moved = kbuild({ declare("PluginB", "F10", "Open the menu"), declare("PluginC", "F11", "Toggle the window") });
                const Analysis am = Analyze(moved, true, byC);
                Check(am.clashRows == 0 && count(am, 0) == 0 && count(am, 1) == 0, "after a rebind of one side there is no shared note and no clash");
                // Both rebind to the same new key: it is a clash until the mod declares again.
                const auto both = kbuild({ declare("PluginB", "F11", "Open the menu"), declare("PluginC", "F11", "Toggle the window") });
                Check(Analyze(both, true, byC).clashRows == 2, "both moved to one new key: a clash again");
            }
            // The setting off: dev.2 wording, nothing is held back.
            {
                const auto rows = kbuild({ declare("PluginA", "F8", "Play", "editor"), declare("PluginA", "F8", "Play", "playback"), declare("PluginB", "F8", "Open the window") });
                const Analysis off = Analyze(rows, false);
                Check(off.clashRows == 0 && hasText(off, 0, false, "Also used by PluginB") && hasText(off, 1, false, "Also used by PluginA"), "hold-back off: Also used by on both rows");
                const auto e = kbuild({ declare("PluginA", "E", "Fly up", "editor"), declare("PluginC", "E", "Interact", "drone") });
                Check(Analyze(e, false).clashRows == 2, "hold-back off: a full mark means nothing, two takeover modes clash");
                Check(RelateRows(rows[0], rows[1], {}, false).rel == Rel::AWins && RelateRows(rows[0], rows[1]).rel == Rel::AWins, "the relation of a takeover row to an always row is a win either way");
                // Wins on both sides: a clash as in dev.2 with the setting off, a plain "both win" with it on.
                ModeTable bt = kmodes;
                bt.push_back({ "building.drag", "Drag", "Building > Drag", "PluginD", false, true, false });
                const auto bw = BuildRows({}, {}, { declare("PluginD", "H", "Drag", "building.drag"), declare("PluginD", "H", "Drag", "world"), declare("PluginB", "H", "Grab", "building") }, bt);
                Check(bw.size() == 2 && RelateRows(bw[0], bw[1], {}, true).rel == Rel::Both, "with hold-back on, wins on both sides are Both");
                Check(RelateRows(bw[0], bw[1], {}, false).rel == Rel::Clash && Analyze(bw, false).clashRows == 2, "with hold-back off, wins on both sides are a clash as in dev.2");
            }
            // A mod that never declared a key: an ordinary mode holds nothing from it, a full takeover does.
            {
                const auto undeclaredB = [](const char* combo) { return std::vector<Registration>{ Reg(combo, "PluginB", 1) }; };
                // Ordinary mode (the drone) against a registered key of PluginB that PluginB never declared.
                const auto ord = BuildRows(undeclaredB("F4"), {}, { declare("PluginC", "F4", "Interact", "drone") }, kmodes);
                const Analysis ao = Analyze(ord);
                Check(ord.size() == 2 && !ord[0].declared && ord[1].declared, "undeclared: the registered key is not declared, the declared one is");
                Check(ao.clashRows == 0 && !hasText(ao, 0, false, "Held back while Drone out (PluginC)") && !hasText(ao, 1, false, "Takes this key from PluginB"), "undeclared + ordinary mode: not held back, no Takes this key from, no clash");
                Check(RelateRows(ord[0], ord[1]).rel == Rel::Also && RelateRows(ord[1], ord[0]).rel == Rel::Also, "undeclared + ordinary mode: both get the key, related as Also");
                // Both mods react to the key press, so the page says so on both rows, as a note and not as a clash or a hold-back.
                Check(hasText(ao, 0, false, "Also used by PluginC") && hasText(ao, 1, false, "Also used by PluginB"), "undeclared + ordinary mode, hold-back on: Also used by on both rows");
                Check(count(ao, 0) == 1 && count(ao, 1) == 1 && !hasText(ao, 0, false, "Held back while Drone out (PluginC)") && !hasText(ao, 1, false, "Takes this key from PluginB"),
                      "undeclared + ordinary mode, hold-back on: only the Also used by line, no held-back or takes-from text");
                Check(Analyze(ord, true).clashRows == 0 && Analyze(ord, true).groups[0] == 0, "undeclared + ordinary mode, hold-back on: not a clash");
                Check(WouldClashWith(ord, 1, "F4", true).empty(), "undeclared + ordinary mode: Also is not a clash for a rebind");
                Check(HeldBackNowText(ord[0], ord, true).empty(), "undeclared + ordinary mode: no held-back-now line");
                // Hold-back off: nothing is held back, so the keys are still two users of one key as before.
                Check(hasText(Analyze(ord, false), 0, false, "Also used by PluginC"), "undeclared + ordinary mode with hold-back off: Also used by, as before");
                // Full takeover (the camera editor): it holds the key from a mod that never declared it.
                const auto full = BuildRows(undeclaredB("F4"), {}, { declare("PluginA", "F4", "Fly up", "editor") }, kmodes);
                const Analysis af = Analyze(full);
                Check(af.clashRows == 0 && hasText(af, 0, false, "Held back while Camera editor (PluginA)") && count(af, 0) == 1,
                      "undeclared + full takeover: held back, with the usual wording");
                Check(hasText(af, 1, false, "Takes this key from PluginB") && count(af, 1) == 1, "undeclared + full takeover: the takeover row takes the key");
                // Declared (an always declaration): as before, the ordinary mode takes the key.
                const auto dec = BuildRows(undeclaredB("F4"), {}, { declare("PluginB", "F4", "Open"), declare("PluginC", "F4", "Interact", "drone") }, kmodes);
                const Analysis ad = Analyze(dec);
                Check(dec.size() == 2 && dec[0].declared && hasText(ad, 0, false, "Held back while Drone out (PluginC)") && hasText(ad, 1, false, "Takes this key from PluginB"),
                      "declared + ordinary mode: held back as before");
                // The clash rule does not change: an undeclared key against an always key is a clash.
                const auto cl = BuildRows({ Reg("F5", "PluginB", 1), Reg("F5", "PluginD", 2) }, {}, {}, kmodes);
                Check(Analyze(cl).clashRows == 2, "two undeclared always keys on one combination still clash");
                const auto cl2 = BuildRows(undeclaredB("F5"), {}, { declare("PluginD", "F5", "Do") }, kmodes);
                Check(Analyze(cl2).clashRows == 2, "undeclared against a declared always key still clashes");
            }
            // The declared flag follows the mod and the combination, whatever the text or the mode.
            {
                const auto rows = BuildRows({ Reg("F6", "PluginA", 1), Reg("F7", "PluginA", 2), Reg("Ctrl+F8", "PluginA", 3) }, {},
                                            { declare("pluginA", "f6", "Text", "editor"), declare("PluginB", "F7", "Other mod"), declare("PluginA", "Ctrl+F8", "Zoom", "nothing.here") }, kmodes);
                Check(rows.size() == 4 && rows[0].declared && !rows[1].declared && rows[2].declared, "declared: same mod and combination in any case; another mod's declaration does not count");
                Check(rows[3].declared && rows[3].source == Source::Declared, "a declaration-only row is declared");
                Check(KeyRow().declared, "a hand-built row counts as declared");
            }
            // The tooltip line for a key the loader holds back now.
            {
                ModeTable t = kmodes;
                const auto rows = BuildRows({}, {}, { declare("PluginC", "M", "Open the map", "drone"), declare("PluginC", "N", "Next", "drone"), declare("PluginA", "Q", "Fly", "editor"),
                                                      declare("PluginA", "Q", "Fly", "playback"), declare("PluginB", "Y", "Always key") }, t);
                const auto text = [&](const char* mod, const char* combo, bool on)
                {
                    for (const KeyRow& r : rows)
                        if (r.mod == mod && r.normalized == NormalizeCombo(combo))
                            return HeldBackNowText(r, rows, on);
                    return std::string("?");
                };
                Check(text("PluginC", "M", true) == "Held back now: Drone out is off.", "a known off mode: Held back now: <mode> is off.");
                Check(text("PluginC", "M", false).empty(), "hold-back off: no line");
                Check(text("PluginA", "Q", true).empty(), "a row with one mode on says nothing");
                Check(text("PluginB", "Y", true).empty(), "an always key says nothing");
                t[1].on = false;
                const auto rows2 = BuildRows({}, {}, { declare("PluginA", "Q", "Fly", "editor"), declare("PluginA", "Q", "Fly", "playback") }, t);
                Check(HeldBackNowText(rows2[0], rows2, true) == "Held back now: Camera editor and Camera playback are off.", "two known off modes are named together");
                t[6].known = false;
                const auto rows3 = BuildRows({}, {}, { declare("PluginC", "Z", "Do", "panel") }, t);
                Check(HeldBackNowText(rows3[0], rows3, true).empty(), "a mode the loader has not been told about is not held back");
                // One mod and combination in several rows (their descriptions differ): the loader looks at all of them.
                ModeTable u = kmodes;
                u[1].on = true;    // Camera editor on
                u[2].on = false;
                const auto split = BuildRows({}, {}, { declare("PluginA", "Esc", "Close editor", "editor"), declare("PluginA", "Esc", "Stop playback", "playback") }, u);
                Check(split.size() == 2 && !split[0].modes.empty() && !split[1].modes.empty(), "the test setup: two rows of one combination");
                Check(HeldBackNowText(split[0], split, true).empty() && HeldBackNowText(split[1], split, true).empty(), "one row's mode on: the sibling row is delivered too");
                u[1].on = false;
                const auto splitOff = BuildRows({}, {}, { declare("PluginA", "Esc", "Close editor", "editor"), declare("PluginA", "Esc", "Stop playback", "playback") }, u);
                Check(HeldBackNowText(splitOff[1], splitOff, true) == "Held back now: Camera playback is off.", "both rows off: each row names its own mode");
                const auto withAlways = BuildRows({}, {}, { declare("PluginA", "Esc", "Close editor", "editor"), declare("PluginA", "Esc", "Leave the menu") }, u);
                Check(withAlways.size() == 2 && HeldBackNowText(withAlways[0], withAlways, true).empty() && HeldBackNowText(withAlways[1], withAlways, true).empty(), "an always row of the same combination: delivered");
                const auto otherMod = BuildRows({}, {}, { declare("PluginA", "Esc", "Close editor", "editor"), declare("PluginB", "Esc", "Leave the menu") }, u);
                Check(HeldBackNowText(otherMod[0], otherMod, true) == "Held back now: Camera editor is off.", "another mod's always row does not count");
            }
            // The footer for full takeovers.
            {
                const auto f = FullTakeoverFooters(kmodes, true);
                Check(f.size() == 1 && f[0] == "While Camera editor or Camera playback is on, only PluginA keys work.", "footer: both modes of the mod, a child mode is not listed again");
                ModeTable one = kmodes;
                one[2].full = false;
                one[3].full = false;
                const auto f1 = FullTakeoverFooters(one, true);
                Check(f1.size() == 1 && f1[0] == "While Camera editor is on, only PluginA keys work.", "footer: one mode");
                Check(FullTakeoverFooters(kmodes, false).empty(), "footer: hidden with hold-back off");
                Check(FullTakeoverFooters({ { "drone", "Drone out", "Drone out", "PluginC", false, true, false } }, true).empty(), "footer: none without a full takeover");
            }
        }

        // the footer
        {
            const std::vector<Declared> decl = { declare("PluginB", "Alt+Wheel", "Zoom") };
            const auto silent = WheelSilentMods({ "PluginA", "PluginB", "", "unknown", "PluginA" }, decl);
            Check(silent.size() == 1 && silent[0] == "PluginA", "a mod with a wheel handler and no declared wheel use is named once");
            Check(WheelFooter(silent) == "Some mods don't say how they use the mouse wheel: PluginA.", "the footer line names it");
            Check(WheelFooter({ "PluginA", "PluginE" }) == "Some mods don't say how they use the mouse wheel: PluginA, PluginE.", "several names are joined");
            Check(WheelFooter({}).empty() && WheelSilentMods({ "PluginB" }, decl).empty(), "nothing to say gives no footer");
        }

        // the grouped page
        {
            std::printf("grouped page\n");
            const auto decl = [](const char* mod, const char* combo, const char* text) { return Declared{ mod, combo, text, "" }; };
            // F10 clashes (PluginA and PluginB, both always); F2 is the loader's; F6 has one action; Wheel is declared.
            std::vector<Registration> regs = { Reg("F10", "PluginA", 1), Reg("F10", "PluginB", 2), Reg("F2", "", 3), Reg("F6", "PluginA", 4) };
            regs[0].description = "Open the menu";
            regs[1].description = "Open the window";
            std::vector<SettingRow> sets = { Setting("PluginA", "Keys", "Menu", "F10", "Open the menu") };
            const std::vector<Declared> dec = { decl("PluginB", "Ctrl+Wheel", "Next tool"), decl("PluginA", "Alt+Wheel", "Zoom") };
            std::vector<KeyRow> rows = BuildRows(regs, sets, dec);
            SortRows(rows, SortBy::Key, true);
            const Analysis an = Analyze(rows);

            const auto byKey = GroupRows(rows, an, GroupBy::Key, false, "");
            bool oneEach = true;
            for (size_t g = 0; g < byKey.size(); ++g)
                for (size_t h = g + 1; h < byKey.size(); ++h)
                    oneEach = oneEach && NormalizeCombo(byKey[g].title) != NormalizeCombo(byKey[h].title);
            size_t listed = 0;
            for (const KeyGroup& g : byKey)
                listed += g.rows.size();
            Check(byKey.size() == 5 && oneEach && listed == rows.size(), "by key: one group per key, every action listed once");
            const KeyGroup* f10 = nullptr;
            const KeyGroup* f6  = nullptr;
            for (const KeyGroup& g : byKey)
            {
                if (g.title == "F10") f10 = &g;
                if (g.title == "F6")  f6  = &g;
            }
            Check(f10 && f10->rows.size() == 2 && f10->clash, "by key: F10 holds both actions and is marked as a clash");
            Check(f6 && f6->rows.size() == 1 && !f6->clash, "by key: F6 is one action, no clash");

            const auto byMod = GroupRows(rows, an, GroupBy::Mod, false, "");
            size_t pluginA = 0;
            for (const KeyGroup& g : byMod)
                if (g.title == "PluginA") pluginA = g.rows.size();
            Check(byMod.size() == 3 && pluginA == 3, "by mod: one group per mod, PluginA has its three keys");

            const auto byClash = GroupRows(rows, an, GroupBy::Clash, false, "");
            Check(byClash.size() == 5 && byClash[0].clash && byClash[0].title == "F10" && !byClash[1].clash, "by clash: the clashing key comes first");

            const auto only = GroupRows(rows, an, GroupBy::Key, true, "");
            Check(only.size() == 1 && only[0].title == "F10" && only[0].rows.size() == 2, "clashes only, by key: the clashing key with all its actions");
            const auto onlyMod = GroupRows(rows, an, GroupBy::Mod, true, "");
            Check(onlyMod.size() == 2 && onlyMod[0].rows.size() == 1 && onlyMod[1].rows.size() == 1, "clashes only, by mod: only the clashing lines");

            const std::vector<KeyRow> cleanRows = BuildRows({ Reg("F6", "PluginA", 4), Reg("F7", "PluginB", 5) }, {}, {});
            const Analysis cleanAn = Analyze(cleanRows);
            Check(Summarize(cleanRows, cleanAn).clashKeys == 0 && GroupRows(cleanRows, cleanAn, GroupBy::Key, true, "").empty(), "clashes only with no clash: nothing listed, count 0");
            Check(GroupRows(cleanRows, cleanAn, GroupBy::Key, false, "").size() == 2, "no clash, switch off: both keys listed");

            const auto found = GroupRows(rows, an, GroupBy::Key, false, "zoom");
            Check(found.size() == 1 && found[0].title == "Alt+Wheel" && found[0].rows.size() == 1, "search by key: the key group of the matching action");
            const auto foundMod = GroupRows(rows, an, GroupBy::Mod, false, "zoom");
            Check(foundMod.size() == 1 && foundMod[0].rows.size() == 1, "search by mod: only the matching line");

            const PageSummary sum = Summarize(rows, an);
            Check(sum.keys == 5 && sum.actions == 6 && sum.clashKeys == 1, "summary: keys, actions and clashing keys");

            // Fixed and rebindable
            const auto reasonOf = [&](const char* mod, const char* combo)
            {
                for (const KeyRow& r : rows)
                    if (r.mod == mod && r.normalized == NormalizeCombo(combo))
                        return FixedReason(r);
                return std::string("?");
            };
            Check(reasonOf("PluginA", "F10").empty(), "a registered key with its Keybind setting can be rebound");
            Check(!reasonOf("PluginB", "F10").empty() && reasonOf("PluginB", "F10") != "?", "a registered key with no setting is fixed, with a reason");
            Check(!reasonOf("ModLoader", "F2").empty() && reasonOf("ModLoader", "F2") != "?", "the loader's own key is fixed, with a reason");
            Check(!reasonOf("PluginB", "Ctrl+Wheel").empty() && reasonOf("PluginB", "Ctrl+Wheel") != "?", "a declared key is fixed, with a reason");
            bool allReasoned = true;
            for (const KeyRow& r : rows)
                allReasoned = allReasoned && (FixedReason(r).empty() == (r.fromSetting && r.source == Source::Registered && !r.noClash));
            Check(allReasoned, "a row is rebindable exactly when it is a registered key joined to a setting");

            // would clash with
            const auto wc = [&](const char* mod, const char* combo, const char* newCombo)
            {
                for (size_t i = 0; i < rows.size(); ++i)
                    if (rows[i].mod == mod && rows[i].normalized == NormalizeCombo(combo))
                        return WouldClashWith(rows, i, newCombo);
                return std::vector<std::string>{ "?" };
            };
            const auto toF10 = wc("PluginA", "F6", "F10");
            Check(toF10.size() == 2 && toF10[0] == "PluginA: Open the menu (Always)" && toF10[1] == "PluginB: Open the window (Always)", "would clash with: F10 names both actions");
            Check(wc("PluginA", "F6", "f10 ").size() == 2, "would clash with: spelling and spaces do not matter");
            Check(wc("PluginA", "F6", "F9").empty() && wc("PluginA", "F6", "").empty(), "would clash with: a free key or nothing pressed lists nothing");
            Check(wc("PluginA", "F10", "F10").size() == 1, "would clash with: the key it keeps now still clashes with the other mod only");
            Check(wc("PluginA", "F6", "Ctrl+F10").empty(), "would clash with: F10 and Ctrl+F10 are different keys");
        }
    }

    std::printf("the game's own keys\n");
    {
        const auto isKey = [](const std::string& n) { return n == "n" || n == "f7" || n == "f8" || n == "j"; };
        const std::vector<Registration> regs = { Reg("F7", "PluginA", 1), Reg("F8", "PluginA", 2) };
        const std::vector<GameKey> game = { { "Jump", "F7", "On foot" }, { "Crouch", "Ctrl+N", "" }, { "Sprint", "N", "On foot" }, { "Crouch (hold)", "N", "Build" } };
        std::vector<KeyRow> rows = BuildRows(regs, {}, {}, ModeTable(), game);
        SortRows(rows, SortBy::Key, true);
        const Analysis an = Analyze(rows);
        const auto find = [&](const char* action) -> size_t
        {
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[i].description == action)
                    return i;
            return rows.size();
        };
        const size_t jump = find("Jump"), sprint = find("Sprint"), hold = find("Crouch (hold)"), crouch = find("Crouch");

        Check(rows.size() == 6 && rows[jump].source == Source::Game && rows[jump].mod == kGameModName, "game rows are listed as In game");
        Check(!rows[jump].fromSetting && rows[jump].regId == 0, "a game row has no setting and no registration");
        Check(an.groups[jump] != 0, "a plugin key and a game key on one combination clash");
        bool pluginClash = false;
        for (size_t i = 0; i < rows.size(); ++i)
            pluginClash = pluginClash || (rows[i].mod == "PluginA" && rows[i].normalized == "f7" && an.groups[i] != 0);
        Check(pluginClash, "the plugin row of that combination is in the clash too");
        Check(an.groups[sprint] == 0 && an.groups[hold] == 0, "two game rows on one key do not clash");
        bool named = false;
        for (const RowNote& note : an.notes[jump])
            named = named || note.text == "Clash with PluginA: no description (Always)";
        for (size_t i = 0; i < rows.size(); ++i)
            for (const RowNote& note : an.notes[i])
                named = named || note.text == "Clash with In game: Jump (On foot)";
        Check(named, "the clash note names the game action and its situation");

        const KeyQuery plain = ParseKeyQuery("n ", isKey);
        Check(plain.active && RowUsesKey(rows[sprint], plain) && RowUsesKey(rows[crouch], plain), "search 'n ' finds the game rows on N, with or without a modifier");
        const KeyQuery exact = ParseKeyQuery("ctrl+n ", isKey);
        Check(exact.active && RowUsesKey(rows[crouch], exact) && !RowUsesKey(rows[sprint], exact), "search 'ctrl+n ' finds only the Ctrl+N game row");
        Check(FilterRows(rows, "In game").size() == 4, "searching 'In game' finds every game row");
        Check(FilterRows(rows, "jump").size() == 1 && FilterRows(rows, "build").size() == 1, "the action name and the situation are searched");

        const std::vector<KeyGroup> only = GroupRows(rows, an, GroupBy::Key, true, "");
        bool hasJump = false;
        for (const KeyGroup& g : only)
            for (size_t i : g.rows)
                hasJump = hasJump || i == jump;
        Check(only.size() == 1 && hasJump, "Clashes only keeps the game row's group");
        const std::vector<KeyGroup> onlyByMod = GroupRows(rows, an, GroupBy::Mod, true, "");
        Check(onlyByMod.size() == 2, "Clashes only by mod keeps the game row and the plugin row");

        size_t f8 = rows.size();
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].mod == "PluginA" && rows[i].normalized == "f8")
                f8 = i;
        const std::vector<std::string> toF7 = WouldClashWith(rows, f8, "F7");
        Check(toF7.size() == 2 && std::find(toF7.begin(), toF7.end(), "In game: Jump (On foot)") != toF7.end(), "a rebind onto the game key names the game action");
        Check(WouldClashWith(rows, f8, "F9").empty(), "a rebind onto a free key lists nothing");
        Check(find("Crouch") < rows.size() && WhenText(rows[crouch]) == "situation not known", "a game row with no situation reads 'situation not known'");
        Check(!FixedReason(rows[jump]).empty(), "a game row is fixed, with a reason");

        const PageSummary sum = Summarize(rows, an);
        Check(sum.actions == 6 && sum.keys == 4 && sum.clashKeys == 1, "the counts include the game rows");

        std::vector<KeyRow> plain2 = BuildRows(regs, {}, {}, ModeTable(), {});
        std::vector<KeyRow> before = BuildRows(regs, {}, {}, ModeTable());
        bool same = plain2.size() == before.size();
        for (size_t i = 0; same && i < before.size(); ++i)
            same = plain2[i].combo == before[i].combo && plain2[i].mod == before[i].mod && plain2[i].source == before[i].source;
        Check(same && MarkClashes(plain2) == std::vector<int>(plain2.size(), 0), "no game rows: the page is as before");
        Check(BuildRows({}, {}, {}, ModeTable(), { { "Jump", "", "" } }).empty(), "a game key with no key set is left out");
    }

    std::printf("-- the warning before a key is saved (Config tab, Keys tab and Settings tab all ask this) --\n");
    {
        auto indexOf = [](const std::vector<KeyRow>& rows, const char* mod, const char* settingKey)
        {
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[i].mod == mod && rows[i].settingKey == settingKey)
                    return i;
            return rows.size();
        };
        auto has = [](const std::vector<std::string>& lines, const char* mod)
        {
            return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.rfind(mod, 0) == 0; });
        };

        // One mod, two always-on keys (a full window key and a search key).
        {
            std::vector<Registration> regs = { Reg("F", "Codex", 1), Reg("N", "Codex", 2) };
            std::vector<SettingRow> sets = { Setting("Codex", "Keys", "OpenFull", "F", "Opens the full window"),
                                             Setting("Codex", "Keys", "Search", "N", "Focuses the search box") };
            std::vector<KeyRow> rows = BuildRows(regs, sets, {});
            const size_t full = indexOf(rows, "Codex", "OpenFull");
            const std::vector<std::string> toN = WouldClashWith(rows, full, "N");
            Check(toN.size() == 1 && has(toN, "Codex: Focuses the search box"), "two actions of one mod on one key warn, naming the other action");
            Check(WouldClashWith(rows, full, "G").empty(), "the same mod on a free key does not warn");
            Check(WouldClashWith(rows, full, "F").empty(), "the row's own key does not warn against itself");
            Check(rows[full].combo == "F" && rows[full].normalized == "f", "asking does not change the row: cancel leaves the old key");
        }

        // Another mod, and the loader's own keys.
        {
            std::vector<Registration> regs = { Reg("F7", "PluginA", 1), Reg("F8", "PluginB", 2), Reg("F2", "", 3) };
            std::vector<SettingRow> sets = { Setting("PluginA", "Keys", "Open", "F7", "Opens A"),
                                             Setting("PluginB", "Keys", "Open", "F8", "Opens B"),
                                             Setting(kLoaderModName, "UI", "OpenKey", "F2", "Opens the window") };
            std::vector<KeyRow> rows = BuildRows(regs, sets, {});
            const size_t b = indexOf(rows, "PluginB", "Open");
            const size_t loader = indexOf(rows, kLoaderModName, "OpenKey");
            Check(has(WouldClashWith(rows, b, "F7"), "PluginA: Opens A"), "another mod's key warns");
            Check(has(WouldClashWith(rows, b, "F2"), kLoaderModName), "a plugin key onto a loader key warns");
            Check(has(WouldClashWith(rows, loader, "F8"), "PluginB: Opens B"), "a loader key onto a plugin key warns");
            Check(WouldClashWith(rows, b, "F9").empty() && WouldClashWith(rows, loader, "F9").empty(), "a free key does not warn");
        }

        // A setting whose key is not registered now has no row: it is checked all the same.
        {
            std::vector<Registration> regs = { Reg("F7", "PluginA", 1) };
            std::vector<SettingRow> sets = { Setting("PluginA", "Keys", "Open", "F7", "Opens A"),
                                             Setting("PluginA", "Keys", "Spare", "", "A spare action"),
                                             Setting(kLoaderModName, "UI", "Console", "", "Opens the console") };
            std::vector<KeyRow> rows = BuildRows(regs, sets, {});
            const KeyRow spare = RowForSetting(sets[1]);
            Check(spare.fromSetting && spare.settingKey == "Spare" && spare.regId == 0 && !spare.loaderOwned, "a setting with no row gets a stand-in row");
            Check(has(WouldClashWithRow(rows, spare, rows.size(), "F7"), "PluginA: Opens A"), "an unbound setting set to a key in use warns (same mod)");
            Check(WouldClashWithRow(rows, spare, rows.size(), "F9").empty(), "an unbound setting set to a free key does not warn");
            const KeyRow console = RowForSetting(sets[2]);
            Check(console.loaderOwned && has(WouldClashWithRow(rows, console, rows.size(), "F7"), "PluginA: Opens A"), "an unbound loader key warns too");
        }

        // The game's keys count like any other owner.
        {
            std::vector<Registration> regs = { Reg("F8", "PluginA", 1) };
            std::vector<SettingRow> sets = { Setting("PluginA", "Keys", "Open", "F8", "Opens A") };
            std::vector<KeyRow> rows = BuildRows(regs, sets, {}, ModeTable(), { { "Jump", "Space", "On foot" } });
            const std::vector<std::string> toSpace = WouldClashWith(rows, indexOf(rows, "PluginA", "Open"), "Space");
            Check(toSpace.size() == 1 && toSpace[0] == "In game: Jump (On foot)", "a plugin key onto a game key warns, naming the game action");
        }

        // Overlaps the page treats as harmless do not warn.
        {
            std::vector<KeyRow> rows;
            rows.push_back(Row("F7", "PluginA", 1));
            rows.back().modes.push_back({ "a.one", "One", "One", "PluginA", true, true, false });
            rows.push_back(Row("F8", "PluginA", 2));
            rows.back().fromSetting = true;
            rows.back().modes.push_back({ "a.two", "Two", "Two", "PluginA", true, true, false });
            Check(WouldClashWith(rows, 1, "F7").empty(), "two modes of one mod that cannot be on together do not warn");

            std::vector<KeyRow> two = { Row("F7", "PluginB", 2), Row("F9", "PluginA", 1) };
            two[1].fromSetting = true;
            const std::vector<SharedKey> shared = { { "PluginA", "F7", "PluginB" } };
            Check(WouldClashWith(two, 1, "F7", true, shared).empty(), "a key shared on purpose does not warn");
            Check(WouldClashWith(two, 1, "F7", true).size() == 1, "the same keys warn when they are not shared on purpose");

            const std::vector<KeyRow> games = BuildRows({}, {}, {}, ModeTable(), { { "Jump", "N", "On foot" }, { "Map", "N", "In a menu" } });
            Check(MarkClashes(games) == std::vector<int>(games.size(), 0), "two game rows on one key do not warn");
        }
    }

    // ---- the game's key reader: the parts that need no game
    {
        namespace GK = Hooks::Input::GameKeysRules;
        std::printf("-- game key reader\n");

        // A synthetic TSet of 8-byte payloads: stride 16, 6 slots, slots 1 and 4 free.
        const int32_t stride = GK::ElementStride(8);
        Check(stride == 16, "stride is the payload rounded to 8 plus the 8-byte hash link");
        Check(GK::ElementStride(0xA8) == 0xB0 && GK::ElementStride(12) == 24, "stride rounds the payload up");

        std::vector<uint8_t> elems(6 * 16, 0);
        for (int i = 0; i < 6; ++i)
            elems[static_cast<size_t>(i) * 16] = static_cast<uint8_t>(10 + i);
        std::vector<uint8_t> set(GK::kSetSize, 0);
        auto put = [&](size_t off, const void* p, size_t n) { std::memcpy(set.data() + off, p, n); };
        const uint8_t* dataPtr = elems.data();
        int32_t numAllocated = 6, numBits = 6;
        uint32_t bitWord = 0x2D;   // slots 0, 2, 3, 5
        put(GK::kOffData, &dataPtr, sizeof(dataPtr));
        put(GK::kOffNumAllocated, &numAllocated, 4);
        put(GK::kOffNumBits, &numBits, 4);
        put(GK::kOffBitsInline, &bitWord, 4);

        std::vector<int> seen;
        int32_t n = GK::ForEachElement(set.data(), stride, [&](const uint8_t* e) { seen.push_back(e[0]); });
        Check(n == 4 && seen == std::vector<int>({ 10, 12, 13, 15 }), "only allocated slots are read, free ones skipped");

        // The allocation bits behind a pointer win over the inline ones.
        std::vector<uint32_t> outside(4, 0);
        outside[0] = 0x01;
        const uint8_t* outsidePtr = reinterpret_cast<const uint8_t*>(outside.data());
        put(GK::kOffBitsPointer, &outsidePtr, sizeof(outsidePtr));
        seen.clear();
        n = GK::ForEachElement(set.data(), stride, [&](const uint8_t* e) { seen.push_back(e[0]); });
        Check(n == 1 && seen == std::vector<int>({ 10 }), "bits behind a pointer are used when there is one");
        const uint8_t* none = nullptr;
        put(GK::kOffBitsPointer, &none, sizeof(none));

        // An empty set, a null set and bad sizes.
        std::vector<uint8_t> empty(GK::kSetSize, 0);
        Check(GK::ForEachElement(empty.data(), stride, [](const uint8_t*) {}) == 0, "an empty set reads as no elements");
        Check(GK::ForEachElement(nullptr, stride, [](const uint8_t*) {}) == -1, "a null set is refused");
        Check(GK::ForEachElement(set.data(), 8, [](const uint8_t*) {}) == -1, "a stride below 16 is refused");
        Check(GK::ForEachElement(set.data(), GK::kMaxStride + 8, [](const uint8_t*) {}) == -1, "a huge stride is refused");

        int32_t bad = -3;
        put(GK::kOffNumAllocated, &bad, 4);
        Check(GK::ForEachElement(set.data(), stride, [](const uint8_t*) {}) == -1, "a negative count is refused");
        bad = GK::kMaxElements + 1;
        put(GK::kOffNumAllocated, &bad, 4);
        put(GK::kOffNumBits, &bad, 4);
        Check(GK::ForEachElement(set.data(), stride, [](const uint8_t*) {}) == -1, "a count over the cap is refused");
        bad = 3;
        put(GK::kOffNumAllocated, &numAllocated, 4);
        put(GK::kOffNumBits, &bad, 4);
        Check(GK::ForEachElement(set.data(), stride, [](const uint8_t*) {}) == -1, "fewer bits than elements is refused");
        const uint8_t* nothing = nullptr;
        put(GK::kOffData, &nothing, sizeof(nothing));
        put(GK::kOffNumBits, &numBits, 4);
        Check(GK::ForEachElement(set.data(), stride, [](const uint8_t*) {}) == -1, "null data with a count is refused");

        // Key spelling: the registry's spelling when it knows the name, the game's own otherwise.
        const auto spell = [](const std::string& name) -> std::string
        {
            if (name == "n") return "N";
            if (name == "LeftShift") return "Shift";
            return std::string();
        };
        Check(GK::ComboFor("n", spell) == "N", "a known key name comes out in the registry's spelling");
        Check(GK::ComboFor("Gamepad_FaceButton_Bottom", spell) == "Gamepad_FaceButton_Bottom", "an unknown name is kept as the game wrote it");
        Check(GK::ComboFor("None", spell).empty() && GK::ComboFor("", spell).empty(), "an unbound key has no combo");

        // Unbound rows are left out; the rest stay in order.
        const std::vector<GameKey> kept = GK::Keep({ { "Jump", "Space", "On foot" }, { "Unused", "", "On foot" }, { "", "F1", "" }, { "Map", "M", "" } });
        Check(kept.size() == 2 && kept[0].action == "Jump" && kept[1].action == "Map", "unbound rows are left out");

        // The store: a change bumps the revision, the same rows again do not.
        GK::Store store;
        Check(store.Snapshot().empty() && store.Revision() == 0, "a new store holds no rows");
        Check(!store.Publish({}), "publishing nothing into an empty store changes nothing");
        Check(store.Publish(kept) && store.Revision() == 1, "new rows bump the revision");
        Check(!store.Publish(kept) && store.Revision() == 1, "the same rows do not bump the revision");
        std::vector<GameKey> moved = kept;
        moved[0].combo = "F";
        Check(store.Publish(moved) && store.Revision() == 2 && store.Snapshot()[0].combo == "F", "a changed key bumps the revision");
        Check(store.Publish({}) && store.Snapshot().empty() && store.Revision() == 3, "rows going away bump the revision once (class missing)");
        Check(!store.Publish({}) && store.Revision() == 3, "still empty: no bump");

        // The model takes the rows as they come: a search for "n " finds a game N.
        const std::vector<KeyRow> rows = BuildRows({}, {}, {}, ModeTable(), GK::Keep({ { "Map", "N", "On foot" } }));
        Check(rows.size() == 1 && rows[0].description == "Map" && rows[0].mod == kGameModName, "the page builds a row from a reader row");

        // The schedule: nothing unless asked, once on the first ask, then about once a second.
        GK::Schedule s;
        Check(!s.Due(1000), "no refresh before the tab asks");
        s.Want(1000);
        Check(s.Due(1000), "refresh on the first ask");
        Check(!s.Due(1500), "not again within a second");
        s.Want(1900);
        Check(s.Due(2000), "again after a second while asked");
        Check(!s.Due(5000), "nothing after the asks stop");
        s.Want(6000);
        Check(s.Due(6000), "a new ask refreshes at once");

        // A key pick asks on every frame until it ends (any tab): reads go on about once a
        // second for as long as it lasts, and the newest read is never older than that.
        GK::Schedule pick;
        int reads = 0;
        uint64_t firstRead = 0, lastRead = 0, oldest = 0;
        for (uint64_t t = 10000; t < 25000; t += 16)
        {
            pick.Want(t);
            if (pick.Due(t))
            {
                ++reads;
                if (!firstRead)
                    firstRead = t;
                lastRead = t;
            }
            if (lastRead && t - lastRead > oldest)
                oldest = t - lastRead;
        }
        Check(reads >= 14 && reads <= 16, "a 15 second pick reads about once a second");
        Check(oldest <= GK::Schedule::kIntervalMs + 16, "the snapshot a pick's check uses is at most an interval old");
        Check(firstRead == 10000, "the first read comes with the first ask");

        // A held-back key for a setting that is gone is dropped; a present one is kept.
        const std::vector<SettingRow> live = { Setting("PluginA", "Keys", "Open", "F7", "Opens A"), Setting("Mod loader", "Keys", "Overlay", "F9", "Opens the window") };
        KeyRow pendingRow = RowForSetting(live[0]);
        Check(SettingStillExists(live, pendingRow), "a setting that is still there keeps its held-back key");
        Check(SettingStillExists(live, RowForSetting(live[1])), "a loader key's setting counts too");
        pendingRow.mod = "plugina";
        Check(SettingStillExists(live, pendingRow), "the mod name is compared without case");
        Check(!SettingStillExists({ live[1] }, RowForSetting(live[0])), "a plugin that was unloaded takes its held-back key with it");
        pendingRow.settingKey = "Close";
        Check(!SettingStillExists(live, pendingRow), "another key of the mod is not the same setting");
    }

    std::printf("%s (%d failure%s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
