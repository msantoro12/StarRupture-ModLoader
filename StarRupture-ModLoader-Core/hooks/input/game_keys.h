#pragma once

#include "UI/keys_page_model.h"

#include <cstdint>
#include <vector>

// ---------------------------------------------------------------------------
// The game's own key bindings, for the Keys page
//
// Tick reads them on the game thread, by property name from the game's reflection
// data (nothing per build), and swaps a plain-string copy into a snapshot the
// render thread copies. It reads only while the Keys tab has asked for rows in the
// last moment (Want), and then about once a second. A class, function or member the
// running build does not have leaves the list empty and is logged once; the page
// works as it did.
// ---------------------------------------------------------------------------

namespace Hooks::Input::GameKeys
{
	// The Keys tab calls this each frame it is shown. Any thread.
	void Want();

	// Game thread, from the core tick. Cheap unless a read is due.
	void Tick();

	// A copy of the rows, taken under the lock. Any thread.
	std::vector<UI::KeysPageModel::GameKey> Snapshot();

	// Changes whenever the rows do, so the page can tell when to look again.
	uint32_t Revision();
}
