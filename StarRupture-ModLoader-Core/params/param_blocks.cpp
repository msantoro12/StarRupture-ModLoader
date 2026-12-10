#include "param_blocks.h"
#include "logging/logger.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace ParamBlocks
{
	namespace
	{
		// Engine initialisation and destruction run outside the lock: a
		// constructor may log, and logging reaches plugin code.
		std::mutex                               g_mutex;
		std::unordered_map<void*, FunctionShape> g_blocks;
		ParamOps                                 g_ops{};

		const char* NameOf(const IPluginSelf* self)
		{
			return self && self->name ? self->name : "(unknown plugin)";
		}

		void* Refuse(const IPluginSelf* self, const wchar_t* reason)
		{
			ModLoaderLogger::LogWarn(L"[ParamBlocks] %hs: no parameter block: %ls", NameOf(self), reason);
			return nullptr;
		}
	}

	void SetOps(const ParamOps& ops)
	{
		g_ops = ops;
	}

	bool SlotsInOrder(const uintptr_t* slots, int32_t count, uintptr_t initialize, uintptr_t destroy)
	{
		const uintptr_t* end   = slots + count;
		const uintptr_t* first = std::find(slots, end, initialize);
		return first != end && std::find(first + 1, end, destroy) != end;
	}

	bool IsAvailable()
	{
		return g_ops.available && g_ops.available();
	}

	void* Create(const IPluginSelf* self, void* function)
	{
		if (g_ops.onGameThread && !g_ops.onGameThread())
			return Refuse(self, L"Create was called off the game thread");
		if (!IsAvailable())
			return Refuse(self, L"not available on this game build");

		FunctionShape shape;
		if (!function || !g_ops.describe(function, shape))
		{
			// The first describe is also what can find the engine functions unusable.
			return Refuse(self, IsAvailable() ? L"not a live UFunction" : L"not available on this game build");
		}

		const uint32_t align = shape.alignment;
		if (align == 0 || (align & (align - 1)) != 0)
			return Refuse(self, L"the function's alignment is not a power of two");

		// Initialisation covers the whole struct, so the size is rounded up to its alignment.
		const uint64_t size = (static_cast<uint64_t>(shape.size) + align - 1) & ~static_cast<uint64_t>(align - 1);
		if (size > kMaxBlockSize)
			return Refuse(self, L"the function's parameters are over 1 MiB");

		const size_t bytes = std::max<size_t>(static_cast<size_t>(size), 16);
		void* block = g_ops.alloc(bytes, std::max<uint32_t>(align, 16));
		if (!block)
			return Refuse(self, L"out of memory");

		std::memset(block, 0, bytes);
		g_ops.initialize(shape.function, block, 1);

		std::lock_guard<std::mutex> lock(g_mutex);
		g_blocks.insert_or_assign(block, std::move(shape));
		return block;
	}

	void* GetParam(void* block, const char* name, uint32_t* outSize)
	{
		if (outSize)
			*outSize = 0;
		if (!block || !name)
			return nullptr;

		std::lock_guard<std::mutex> lock(g_mutex);
		const auto it = g_blocks.find(block);
		if (it == g_blocks.end())
			return nullptr;

		for (const ParamSlot& param : it->second.params)
		{
			if (_stricmp(param.name.c_str(), name) != 0)
				continue;
			if (outSize)
				*outSize = param.size;
			return static_cast<uint8_t*>(block) + param.offset;
		}
		return nullptr;
	}

	bool Destroy(const IPluginSelf* self, void* block)
	{
		if (g_ops.onGameThread && !g_ops.onGameThread())
		{
			ModLoaderLogger::LogWarn(L"[ParamBlocks] %hs: Destroy was called off the game thread; the block stays allocated",
				NameOf(self));
			return false;
		}

		FunctionShape shape;
		{
			std::lock_guard<std::mutex> lock(g_mutex);
			const auto it = g_blocks.find(block);
			if (it == g_blocks.end())
				return false;
			shape = std::move(it->second);
			g_blocks.erase(it);
		}

		// An unloaded function can no longer say what the block holds.
		if (g_ops.stillAlive(shape))
			g_ops.destroy(shape.function, block, 1);
		else
			ModLoaderLogger::LogWarn(L"[ParamBlocks] %hs: the function was unloaded; what its block held is leaked",
				NameOf(self));

		g_ops.free(block);
		return true;
	}
}
