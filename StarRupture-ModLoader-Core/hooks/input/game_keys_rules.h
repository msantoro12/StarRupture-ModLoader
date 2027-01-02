#pragma once

#include "UI/keys_page_model.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Game key bindings: the parts that need no game
//
// Walking an engine TSet from raw memory, the snapshot the Keys page copies,
// and when a refresh is due. No SDK and no game object here, so a test can
// feed it a buffer it built itself. Nothing in this file writes to memory it
// is given.
// ---------------------------------------------------------------------------

namespace Hooks::Input::GameKeysRules
{
	// A set the game hands over is read only when it looks sane.
	constexpr int32_t kMaxElements = 512;   // most slots a set may have; a larger one is refused
	constexpr int32_t kMaxStride   = 4096;  // largest element (payload + 8) taken
	constexpr int32_t kMaxRows     = 1024;  // most rows the page is given

	// TSet<T> as the engine lays it out (UE 5.6): a sparse array (Data, allocated
	// count, capacity; allocation bits inline or behind a pointer; bit count), then
	// the hash. Only the sparse array is read.
	constexpr size_t kSetSize         = 0x50;
	constexpr size_t kOffData         = 0x00;
	constexpr size_t kOffNumAllocated = 0x08;
	constexpr size_t kOffBitsInline   = 0x10;
	constexpr size_t kOffBitsPointer  = 0x20;
	constexpr size_t kOffNumBits      = 0x28;

	// A set's element stride: the payload rounded up to 8, plus the hash link (8).
	inline int32_t ElementStride(int32_t payloadSize)
	{
		if (payloadSize <= 0)
			return 0;
		return ((payloadSize + 7) & ~7) + 8;
	}

	// The set's elements, handed to fn(const uint8_t* payload) one at a time, free
	// slots skipped. Returns how many were handed over, or -1 when the set does
	// not look like a set (null data, counts out of range, bits too short, stride
	// out of range, more than kMaxElements slots); fn is never called then.
	template<typename Fn>
	int32_t ForEachElement(const uint8_t* set, int32_t stride, Fn&& fn)
	{
		if (!set || stride < 16 || stride > kMaxStride)
			return -1;

		const uint8_t* data = nullptr;
		int32_t numAllocated = 0, numBits = 0;
		const uint8_t* bitsPtr = nullptr;
		std::memcpy(&data, set + kOffData, sizeof(data));
		std::memcpy(&numAllocated, set + kOffNumAllocated, sizeof(numAllocated));
		std::memcpy(&bitsPtr, set + kOffBitsPointer, sizeof(bitsPtr));
		std::memcpy(&numBits, set + kOffNumBits, sizeof(numBits));

		if (numAllocated == 0 && numBits == 0)
			return 0;
		if (!data || numAllocated < 0 || numAllocated > kMaxElements || numBits < numAllocated || numBits > 32 * 4096)
			return -1;

		const uint8_t* bits = bitsPtr ? bitsPtr : set + kOffBitsInline;
		if (!bitsPtr && numBits > 128)
			return -1;   // more bits than the inline storage holds, yet no pointer

		int32_t handed = 0;
		for (int32_t i = 0; i < numAllocated; ++i)
		{
			uint32_t word = 0;
			std::memcpy(&word, bits + (i / 32) * 4, sizeof(word));
			if (!(word & (1u << (i % 32))))
				continue;
			fn(data + static_cast<size_t>(i) * static_cast<size_t>(stride));
			++handed;
		}
		return handed;
	}

	// A key as the registry spells it. `spell` turns a game key name into the
	// registry's spelling and returns "" when the name is unknown; an unknown
	// name is kept as the game wrote it. "" and "None" are unbound: "" back.
	template<typename Speller>
	std::string ComboFor(const std::string& keyName, Speller&& spell)
	{
		if (keyName.empty() || keyName == "None")
			return std::string();
		std::string spelled = spell(keyName);
		return spelled.empty() ? keyName : spelled;
	}

	// The rows the page takes: unbound ones (no combo) left out, the count capped.
	inline std::vector<UI::KeysPageModel::GameKey> Keep(std::vector<UI::KeysPageModel::GameKey> rows)
	{
		std::vector<UI::KeysPageModel::GameKey> kept;
		for (auto& row : rows)
		{
			if (row.combo.empty() || row.action.empty())
				continue;
			if (static_cast<int32_t>(kept.size()) >= kMaxRows)
				break;
			kept.push_back(std::move(row));
		}
		return kept;
	}

	inline bool SameRows(const std::vector<UI::KeysPageModel::GameKey>& a, const std::vector<UI::KeysPageModel::GameKey>& b)
	{
		if (a.size() != b.size())
			return false;
		for (size_t i = 0; i < a.size(); ++i)
			if (a[i].action != b[i].action || a[i].combo != b[i].combo || a[i].situation != b[i].situation)
				return false;
		return true;
	}

	// The rows the Keys page copies. Written on the game thread, read on the render thread.
	class Store
	{
	public:
		// True, and the revision moved, only when the rows differ from the ones held.
		bool Publish(std::vector<UI::KeysPageModel::GameKey> rows)
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (SameRows(m_rows, rows))
				return false;
			m_rows = std::move(rows);
			++m_revision;
			return true;
		}
		std::vector<UI::KeysPageModel::GameKey> Snapshot() const
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return m_rows;
		}
		uint32_t Revision() const { return m_revision.load(); }

	private:
		mutable std::mutex                       m_mutex;
		std::vector<UI::KeysPageModel::GameKey>  m_rows;
		std::atomic<uint32_t>                    m_revision{ 0 };
	};

	// When a read is due: once on the first want, then every kIntervalMs while the
	// Keys tab keeps asking. Times in milliseconds from any steady clock.
	class Schedule
	{
	public:
		static constexpr uint64_t kIntervalMs = 1000;
		static constexpr uint64_t kWantForMs  = 1500;   // one frame's ask lasts this long

		void Want(uint64_t nowMs) { m_wantedUntil.store(nowMs + kWantForMs); }   // any thread

		bool Due(uint64_t nowMs)   // game thread
		{
			if (nowMs >= m_wantedUntil.load())
			{
				m_started = false;
				return false;
			}
			if (m_started && nowMs - m_last < kIntervalMs)
				return false;
			m_started = true;
			m_last    = nowMs;
			return true;
		}

	private:
		std::atomic<uint64_t> m_wantedUntil{ 0 };
		uint64_t              m_last    = 0;
		bool                  m_started = false;
	};
}
