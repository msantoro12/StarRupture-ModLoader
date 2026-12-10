#pragma once

// The bookkeeping behind IPluginParamBlocks (interface v84): which blocks exist,
// what is in each, and when the engine may be called. The engine itself is
// reached only through ParamOps, so this builds and runs without the game.

#include "plugins/plugin_interface.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ParamBlocks
{
	// One parameter of the function, as it was when the block was made.
	struct ParamSlot
	{
		std::string name;
		uint32_t    offset = 0;
		uint32_t    size   = 0;   // element size times array dimension
	};

	// What is read from a UFunction to make and later destroy its block.
	struct FunctionShape
	{
		void*                  function  = nullptr;
		uint32_t               size      = 0;   // UStruct::Size
		uint32_t               alignment = 0;   // UStruct::MinAlignment
		int32_t                index     = 0;   // GObjects index
		int32_t                serial    = 0;   // serial number of that slot
		std::vector<ParamSlot> params;
	};

	struct ParamOps
	{
		void* (*alloc)(size_t size, uint32_t alignment);
		void  (*free)(void* ptr);
		bool  (*onGameThread)();
		bool  (*available)();
		// False unless `function` is a live UFunction. Fills `out` on success.
		bool  (*describe)(void* function, FunctionShape& out);
		// True while shape.function is still the object that was described.
		bool  (*stillAlive)(const FunctionShape& shape);
		void  (*initialize)(const void* ustruct, void* dest, int32_t arrayDim);
		void  (*destroy)(const void* ustruct, void* dest, int32_t arrayDim);
	};

	// A block larger than this is refused.
	constexpr uint32_t kMaxBlockSize = 1u << 20;

	// Set once, before any plugin can call in. Until then the feature is unavailable.
	void SetOps(const ParamOps& ops);

	// Sets the running game's ops (param_blocks_game.cpp). Init thread, after
	// the pattern preflight and before any plugin loads.
	void InstallGameOps();

	// True when both addresses are among the vtable slots, `initialize` at the
	// lower one.
	bool SlotsInOrder(const uintptr_t* slots, int32_t count, uintptr_t initialize, uintptr_t destroy);

	// The four members of IPluginParamBlocks, with the rules given there.
	bool  IsAvailable();
	void* Create(const IPluginSelf* self, void* function);
	void* GetParam(void* block, const char* name, uint32_t* outSize);
	bool  Destroy(const IPluginSelf* self, void* block);
}
