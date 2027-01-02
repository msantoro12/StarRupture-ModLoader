#pragma once

#ifdef MODLOADER_CLIENT_BUILD

// ---------------------------------------------------------------------------
// Keys tab of the mod loader window: every key the loader knows about, one row
// per key or combination with a line for each action on it: the mod, what it does,
// when it works and whether another key uses the same combination.
//
// This file only draws the table. What goes into it is gathered by the window
// (modloader_window.cpp), and what a Rebind click does is the window's too, so
// the existing key picker is reused as it is. The data is passed in as plain
// vectors (Input), which also lets the UI preview show made-up keys.
// ---------------------------------------------------------------------------

#include "keys_page_model.h"

#include <cstdint>
#include <string>
#include <vector>

namespace UI::KeysTab
{
    struct Input
    {
        std::vector<KeysPageModel::Registration> registrations;
        std::vector<KeysPageModel::SettingRow>   settings;
        std::vector<KeysPageModel::Declared>     declared;
        KeysPageModel::ModeTable                 modes;        // a copy of the loader's key modes
        std::vector<std::string>                 wheelOwners;  // the mod that owns each wheel handler
        std::vector<KeysPageModel::SharedKey>    shared;       // keys two mods share on purpose
        std::vector<KeysPageModel::GameKey>      gameKeys;     // the game's own key bindings, read-only
        bool                                     holdsBack = true;   // the "Hold keys back" setting
    };

    // Fills `out` with what is registered now. Called only when `stamp` (below)
    // has changed since the last call.
    using GatherFn = void (*)(Input& out);

    // Called when the player clicks Rebind on a row that has a Keybind setting.
    using RebindFn = void (*)(const KeysPageModel::KeyRow& row);

    // Called when the player picks "Use it anyway" on a rebind that would clash:
    // saves `combo` as the key of the row's setting.
    using CommitFn = void (*)(const KeysPageModel::KeyRow& row, const char* combo);

    // Draws the tab at the cursor. `stamp` changes whenever the data may have
    // changed (a config value, the number of registrations); the rows are
    // rebuilt then, when the tab is first shown, and when the search or the
    // grouping changes, never every frame.
    void Render(uint64_t stamp, GatherFn gather, RebindFn rebind, CommitFn commit);

    // Brings the rows up to date, as Render does before it draws, so a rebind
    // started elsewhere (the Settings tab) is checked against current rows.
    void Refresh(uint64_t stamp, GatherFn gather);

    // The rebind picker has a key for this setting (a row of the Keys tab, or a
    // setting with no row yet). True when
    // it clashes with nothing and the caller may save it. False when it would
    // clash: the tab then shows what with and asks (Use it anyway / Choose another
    // key / Cancel), and the caller saves nothing.
    bool OfferCombo(const char* section, const char* cfgKey, const char* mod, const char* combo);

    // The panel that shows a held-back rebind and asks what to do. The Keys tab
    // draws it; so do the Config and Settings tabs, so the prompt appears where
    // the player set the key. Draws nothing when no rebind is waiting.
    void DrawPending(RebindFn rebind, CommitFn commit);

    // True while a held-back rebind waits for an answer.
    bool HasPending();

    // For the UI preview: show this data instead of calling the gather
    // function, and start with this search text and "Clashes only" state.
    void SetPreviewInput(const Input* input);
    const Input* GetPreviewInput();
    void SetPreviewFilter(const char* query, bool clashesOnly);
    void SetPreviewGroup(KeysPageModel::GroupBy by, bool ascending);
    void SetPreviewRebind(const char* section, const char* cfgKey, const char* mod, const char* combo);
}

#endif // MODLOADER_CLIENT_BUILD
