#include "pch.h"
#include "keys_tab.h"

#ifdef MODLOADER_CLIENT_BUILD

#include "imgui/imgui.h"
#include "theme.h"
#include "../hooks/input/keybind_registry.h"
#include "../hooks/input/game_keys.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace UI::KeysTab
{
    namespace
    {
        using KeysPageModel::GroupBy;
        using KeysPageModel::KeyGroup;
        using KeysPageModel::KeyRow;
        using KeysPageModel::SortBy;

        // The amber the Plugins tab uses for "needs attention".
        constexpr ImVec4 kClashColor(1.0f, 0.5f, 0.1f, 1.0f);

        // A rebind the player made that would clash; it waits for Use it anyway,
        // Choose another key or Cancel.
        struct Pending
        {
            bool                     active = false;
            KeyRow                   row;
            std::string              combo;
            std::vector<std::string> lines;   // what the new key would clash with
        };

        struct State
        {
            std::vector<KeyRow>     rows;       // sorted for the current grouping
            KeysPageModel::Analysis analysis;   // clash groups and the lines of the Clash column
            KeysPageModel::PageSummary summary;
            KeysPageModel::ModeTable   modes;
            std::vector<KeysPageModel::SharedKey> shared;
            std::vector<KeysPageModel::SettingRow> settings;   // to describe a key that has no row
            std::string             wheelFooter;       // "" when nothing to say
            std::vector<std::string> takeoverFooters;  // one line per mod with a full takeover mode
            bool                    holdsBack = true;
            std::vector<KeyGroup>   groups;     // what the page draws
            std::string             emptyText;  // the line shown when `groups` is empty

            uint64_t stamp     = 0;
            bool     built     = false;
            bool     dirty     = true;     // rows must be rebuilt
            bool     regroup   = true;     // `groups` must be rebuilt
            GroupBy  groupBy   = GroupBy::Key;
            bool     ascending = true;
            char     query[128] = {};
            bool     clashesOnly = false;
            Pending  pending;
        };

        State        s;
        const Input* s_preview = nullptr;

        // The preview's rebind request, applied once the rows exist.
        struct PreviewRebind
        {
            bool        wanted = false;
            std::string section, key, mod, combo;
        };
        PreviewRebind s_previewRebind;

        SortBy SortFor(GroupBy by)
        {
            return by == GroupBy::Mod ? SortBy::Mod : SortBy::Key;
        }

        void Rebuild(const Input& in)
        {
            s.rows = KeysPageModel::BuildRows(in.registrations, in.settings, in.declared, in.modes, in.gameKeys);
            KeysPageModel::SortRows(s.rows, SortFor(s.groupBy), s.ascending);
            s.holdsBack = in.holdsBack;
            s.modes     = in.modes;
            s.shared    = in.shared;
            s.settings  = in.settings;
            if (s.pending.active && !KeysPageModel::SettingStillExists(s.settings, s.pending.row))
                s.pending.active = false;   // its plugin was unloaded while the prompt waited
            s.analysis  = KeysPageModel::Analyze(s.rows, in.holdsBack, in.shared);
            s.summary   = KeysPageModel::Summarize(s.rows, s.analysis);
            s.takeoverFooters = KeysPageModel::FullTakeoverFooters(in.modes, in.holdsBack);
            s.wheelFooter = KeysPageModel::WheelFooter(KeysPageModel::WheelSilentMods(in.wheelOwners, in.declared));
            s.dirty     = false;
            s.regroup   = true;
        }

        // The registry's own key names, so "n " or "ctrl+n " is taken for a key.
        bool IsKeyName(const std::string& name)
        {
            return Hooks::Input::NameToModKey(name.c_str()) != EModKey::Unknown;
        }

        void Regroup()
        {
            s.groups    = KeysPageModel::GroupRows(s.rows, s.analysis, s.groupBy, s.clashesOnly, s.query, IsKeyName);
            s.emptyText = KeysPageModel::EmptyText(s.rows, s.clashesOnly, s.query, IsKeyName);
            s.regroup = false;
        }

        // The When dot: filled in the accent color when the action works now, an
        // outline when it does not.
        void DrawDot(bool filled)
        {
            const float  h = ImGui::GetTextLineHeight();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(h, h));
            const ImVec2 c(p.x + h * 0.5f, p.y + h * 0.5f);
            ImDrawList*  draw = ImGui::GetWindowDrawList();
            if (filled)
                draw->AddCircleFilled(c, h * 0.26f, ImGui::GetColorU32(UI::Theme::AccentColor()));
            else
                draw->AddCircle(c, h * 0.26f, ImGui::GetColorU32(ImGuiCol_TextDisabled));
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(filled ? "Works right now." : "Does not work right now.");
        }

        // A clickable column heading; the one the page is grouped by shows in the accent color.
        bool Heading(const char* label, bool active)
        {
            if (active)
                ImGui::PushStyleColor(ImGuiCol_Text, UI::Theme::AccentColorVec4());
            ImGui::TableHeader(label);
            if (active)
                ImGui::PopStyleColor();
            return ImGui::IsItemClicked();
        }

        // The lines under the table: which mods take whole keyboards, and the wheel handlers.
        void DrawFooters()
        {
            for (const std::string& line : s.takeoverFooters)
                ImGui::TextDisabled("%s", line.c_str());
            if (!s.wheelFooter.empty())
                ImGui::TextDisabled("%s", s.wheelFooter.c_str());
        }
    }

    // The panel above the table while a rebind waits for an answer.
    void DrawPending(RebindFn rebind, CommitFn commit)
    {
        if (!s.pending.active)
            return;
        if (ImGui::BeginChild("##keys_pending", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY))
        {
            ImGui::TextWrapped("%s for %s (%s) would clash with:", s.pending.combo.c_str(), s.pending.row.mod.c_str(),
                               s.pending.row.description.empty() ? "no description" : s.pending.row.description.c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, kClashColor);
            for (const std::string& line : s.pending.lines)
                ImGui::BulletText("%s", line.c_str());
            ImGui::PopStyleColor();
            if (ImGui::Button("Use it anyway"))
            {
                commit(s.pending.row, s.pending.combo.c_str());
                s.pending.active = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("Choose another key"))
            {
                s.pending.active = false;
                rebind(s.pending.row);
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
                s.pending.active = false;
        }
        ImGui::EndChild();
    }

    bool HasPending() { return s.pending.active; }

    void SetPreviewInput(const Input* input) { s_preview = input; s.dirty = true; }
    const Input* GetPreviewInput() { return s_preview; }

    void SetPreviewFilter(const char* query, bool clashesOnly)
    {
        strncpy_s(s.query, query ? query : "", _TRUNCATE);
        s.clashesOnly = clashesOnly;
        s.regroup     = true;
    }

    void SetPreviewGroup(KeysPageModel::GroupBy by, bool ascending)
    {
        s.groupBy   = by;
        s.ascending = ascending;
        s.dirty     = true;
    }

    void SetPreviewRebind(const char* section, const char* cfgKey, const char* mod, const char* combo)
    {
        s_previewRebind = { true, section, cfgKey, mod, combo };
    }

    bool OfferCombo(const char* section, const char* cfgKey, const char* mod, const char* combo)
    {
        s.pending.active = false;   // a newer rebind replaces any older offer, so Use it anyway never writes a stale key
        if (!s.built || !section || !cfgKey || !mod || !combo)
            return true;   // nothing to compare with: save as before
        // The setting's own row, or, when its key is not registered now, one made
        // from the setting, so a key set for the first time is checked too.
        size_t index = s.rows.size();
        KeyRow moved;
        for (size_t i = 0; i < s.rows.size(); ++i)
        {
            const KeyRow& row = s.rows[i];
            if (row.fromSetting && row.settingSection == section && row.settingKey == cfgKey && row.mod == mod)
            {
                index = i;
                moved = row;
                break;
            }
        }
        if (index == s.rows.size())
        {
            auto setting = std::find_if(s.settings.begin(), s.settings.end(), [&](const KeysPageModel::SettingRow& r)
                                        { return r.section == section && r.key == cfgKey && r.mod == mod; });
            if (setting == s.settings.end())
                return true;
            moved = KeysPageModel::RowForSetting(*setting);
        }
        std::vector<std::string> lines = KeysPageModel::WouldClashWithRow(s.rows, moved, index, combo, s.holdsBack, s.shared);
        if (lines.empty())
            return true;
        s.pending.active = true;
        s.pending.row    = std::move(moved);
        s.pending.combo  = combo;
        s.pending.lines  = std::move(lines);
        return false;
    }

    void Refresh(uint64_t stamp, GatherFn gather)
    {
        if (!s.built || s.stamp != stamp)
            s.dirty = true;
        if (s.dirty)
        {
            if (s_preview)
                Rebuild(*s_preview);
            else
            {
                Input in;
                gather(in);
                Rebuild(in);
            }
            s.built = true;
            s.stamp = stamp;
        }
    }

    void Render(uint64_t stamp, GatherFn gather, RebindFn rebind, CommitFn commit)
    {
        Hooks::Input::GameKeys::Want();   // the game is read only while this tab is shown
        Refresh(stamp, gather);
        if (s.regroup)
            Regroup();
        if (s_previewRebind.wanted)
        {
            s_previewRebind.wanted = false;
            OfferCombo(s_previewRebind.section.c_str(), s_previewRebind.key.c_str(), s_previewRebind.mod.c_str(), s_previewRebind.combo.c_str());
        }

        ImGui::Spacing();
        ImGui::Text("%d keys, %d actions, %d %s", s.summary.keys, s.summary.actions, s.summary.clashKeys,
                    s.summary.clashKeys == 1 ? "clash" : "clashes");
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("A clash is two or more keys on the same combination that can be on at the same time, such as F7 and F7.\n"
                              "F7 and Ctrl+F7 are different combinations and do not clash.\n"
                              "%s\n"
                              "Mods can also declare keys the loader cannot see, such as mouse wheel combinations.\n"
                              "Keys marked In game are the game's own; they count here but can only be changed in the game.",
                              s.holdsBack ? "A key that is held back while another mod's mode is on, or shared on purpose, is not a clash."
                                          : "A key that only works in one mode, such as the camera editor, is not a clash with a key that always works; it gets a note.");

        if (!s.holdsBack)
            ImGui::TextDisabled("Hold keys back is off (Settings tab): every mod gets its keys at all times.");

        // The search box takes the width the switch leaves.
        if (ImGui::BeginTable("##keys_bar", 2, ImGuiTableFlags_PadOuterX))
        {
            ImGui::TableSetupColumn("##search", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("##only", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputTextWithHint("##keys_search", "Search by key, mod, description or when", s.query, sizeof(s.query)))
                s.regroup = true;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Type a key and a space, such as \"n \" or \"ctrl+n \", to show only that key.");
            ImGui::TableNextColumn();
            char onlyLabel[48];
            snprintf(onlyLabel, sizeof(onlyLabel), "Clashes only (%d)###keys_only", s.summary.clashKeys);
            if (UI::Theme::ToggleSwitch(onlyLabel, &s.clashesOnly))
                s.regroup = true;
            ImGui::EndTable();
        }

        DrawPending(rebind, commit);

        // Leave one line under the table for the footers, when there are any.
        const int footerLines = static_cast<int>(s.takeoverFooters.size()) + (s.wheelFooter.empty() ? 0 : 1);
        const float footerHeight = footerLines * ImGui::GetTextLineHeightWithSpacing();

        if (s.groups.empty())
        {
            ImGui::TextDisabled("%s", s.emptyText.c_str());
        }
        else
        {
            const ImGuiTableFlags flags = ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY |
                                          ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_PadOuterX |
                                          ImGuiTableFlags_SizingStretchProp;
            if (!ImGui::BeginTable("##keys_table", 6, flags, ImVec2(0.0f, -footerHeight)))
            {
                DrawFooters();
                return;
            }

            const bool byMod = s.groupBy == GroupBy::Mod;
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("##group", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("##second", ImGuiTableColumnFlags_WidthStretch, 1.3f);
            ImGui::TableSetupColumn("What it does", ImGuiTableColumnFlags_WidthStretch, 2.2f);
            ImGui::TableSetupColumn("When", ImGuiTableColumnFlags_WidthStretch, 2.2f);
            ImGui::TableSetupColumn("Clash", ImGuiTableColumnFlags_WidthStretch, 2.2f);
            ImGui::TableSetupColumn("##action", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoHeaderLabel);

            // Clicking Key, Mod or Clash regroups the page; clicking the heading
            // of the current grouping again turns it around (Clash: back to Key).
            ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
            ImGui::TableSetColumnIndex(0);
            if (Heading(byMod ? "Mod##head0" : "Key##head0", s.groupBy != GroupBy::Clash))
            {
                if (s.groupBy == GroupBy::Clash)
                    s.groupBy = GroupBy::Key;
                else
                    s.ascending = !s.ascending;
                s.dirty = true;
            }
            ImGui::TableSetColumnIndex(1);
            if (Heading(byMod ? "Key##head1" : "Mod##head1", false))
            {
                s.groupBy   = byMod ? GroupBy::Key : GroupBy::Mod;
                s.ascending = true;
                s.dirty     = true;
            }
            ImGui::TableSetColumnIndex(2);
            ImGui::TableHeader("What it does");
            ImGui::TableSetColumnIndex(3);
            ImGui::TableHeader("When");
            ImGui::TableSetColumnIndex(4);
            if (Heading("Clash##head4", s.groupBy == GroupBy::Clash))
            {
                s.groupBy   = s.groupBy == GroupBy::Clash ? GroupBy::Key : GroupBy::Clash;
                s.ascending = true;
                s.dirty     = true;
            }
            ImGui::TableSetColumnIndex(5);
            ImGui::TableHeader("##head5");

            int groupNumber = 0;
            for (const KeyGroup& group : s.groups)
            {
                const bool showClash = !byMod && group.clash;
                for (size_t line = 0; line < group.rows.size(); ++line)
                {
                    const size_t  index = group.rows[line];
                    const KeyRow& row   = s.rows[index];
                    ImGui::TableNextRow();
                    if (groupNumber & 1)
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImGuiCol_TableRowBgAlt));
                    ImGui::PushID(static_cast<int>(index));

                    // The group: the key (or mod) on its first line; "N actions" or
                    // "Clash" under it.
                    ImGui::TableNextColumn();
                    if (line == 0)
                    {
                        if (showClash)
                            ImGui::TextColored(kClashColor, "%s", group.title.c_str());
                        else
                            ImGui::TextUnformatted(group.title.c_str());
                    }
                    else if (line == 1)
                    {
                        if (showClash)
                            ImGui::TextColored(kClashColor, "Clash");
                        else
                            ImGui::TextDisabled("%d %s", static_cast<int>(group.rows.size()), byMod ? "keys" : "actions");
                    }

                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(byMod ? row.combo.c_str() : row.mod.c_str());

                    ImGui::TableNextColumn();
                    if (row.description.empty())
                        ImGui::TextDisabled("No description declared");
                    else
                        ImGui::TextWrapped("%s", row.description.c_str());
                    if (row.blocksGame)
                    {
                        ImGui::TextDisabled("Blocks game");
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("The game does not see this key while it is pressed.");
                    }

                    // When: the dot says whether it works now; the text is the mode it needs.
                    ImGui::TableNextColumn();
                    const bool live = KeysPageModel::CanRunNow(row, s.modes, s.holdsBack);
                    DrawDot(live);
                    ImGui::SameLine();
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(live ? ImGuiCol_Text : ImGuiCol_TextDisabled));
                    if (row.source == KeysPageModel::Source::Game)
                        ImGui::TextUnformatted(row.situation.empty() ? "Not known" : row.situation.c_str());
                    else if (row.modes.empty())
                        ImGui::TextUnformatted("Always");
                    else
                    {
                        const std::string heldNow = KeysPageModel::HeldBackNowText(row, s.rows, s.holdsBack);
                        for (size_t m = 0; m < row.modes.size(); ++m)
                        {
                            if (m > 0)
                            {
                                ImGui::SameLine();
                                ImGui::TextUnformatted("/");
                                ImGui::SameLine();
                            }
                            ImGui::TextUnformatted(row.modes[m].label.c_str());
                            if (ImGui::IsItemHovered())
                            {
                                std::string tip = row.modes[m].path != row.modes[m].label ? row.modes[m].path : std::string();
                                if (!heldNow.empty())
                                    tip += (tip.empty() ? "" : "\n") + heldNow;
                                if (!tip.empty())
                                    ImGui::SetTooltip("%s", tip.c_str());
                            }
                        }
                    }
                    ImGui::PopStyleColor();

                    ImGui::TableNextColumn();
                    for (const KeysPageModel::RowNote& note : s.analysis.notes[index])
                    {
                        ImGui::PushStyleColor(ImGuiCol_Text, note.clash ? kClashColor : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                        ImGui::TextWrapped("%s", note.text.c_str());
                        ImGui::PopStyleColor();
                    }

                    // Rebind, or Fixed with the reason on hover: never an empty cell.
                    ImGui::TableNextColumn();
                    const std::string fixed = KeysPageModel::FixedReason(row);
                    if (fixed.empty())
                    {
                        if (ImGui::SmallButton("Rebind"))
                            rebind(row);
                    }
                    else
                    {
                        ImGui::TextDisabled(row.source == KeysPageModel::Source::Game ? "In game" : "Fixed");
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("%s", fixed.c_str());
                    }
                    ImGui::PopID();
                }
                ++groupNumber;
            }
            ImGui::EndTable();
        }
        DrawFooters();
    }
}

#endif // MODLOADER_CLIENT_BUILD
