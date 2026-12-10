// The ParamOps the running game provides: the engine allocator, the live
// GObjects array, and UStruct's two virtual functions found by pattern.

#include "param_blocks.h"
#include "core/layout_check.h"
#include "hooks/game/gobject_walk/gobject_walk.h"
#include "hooks/game/scan_patterns.h"
#include "hooks/memory/engine_allocator.h"
#include "logging/logger.h"
#include "memory_scanner/pattern_preflight.h"
#include "utils/game_thread_dispatch.h"

#include <array>
#include <atomic>
#include <cstring>

namespace ParamBlocks
{
	namespace
	{
		using LifecycleFn = void(*)(const void* ustruct, void* dest, int32_t arrayDim);

		// Slots read from a UFunction's vtable to find the two functions.
		constexpr int32_t kVtableSlots = 192;

		// Set once on the init thread, before any plugin loads.
		LifecycleFn g_initialize = nullptr;
		LifecycleFn g_destroy = nullptr;

		// The vtable check runs on the first function described (game thread).
		bool              g_vtableChecked = false;
		std::atomic<bool> g_rejected{ false };

		bool Available()
		{
			return g_initialize && g_destroy && !g_rejected && EngineAllocator::IsAvailable();
		}

		// True when `function` is the object its own GObjects slot holds, is a
		// UFunction and is not garbage. Anything may be passed in, hence SEH.
		bool ReadLiveFunction(void* function, int32_t& index, int32_t& serial)
		{
			__try
			{
				auto* object = static_cast<SDK::UObject*>(function);
				index = object->Index;
				SDK::FUObjectItem* item = Hooks::GObjectWalk::GetUObjectItem(index);
				if (!item || item->Object != object || !object->Class
					|| !object->IsA(SDK::EClassCastFlags::Function) || Hooks::GObjectWalk::IsDeadObject(object))
					return false;
				serial = Hooks::GObjectWalk::AllocateOrReadSerialNumber(item);
				return true;
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return false;
			}
		}

		// The patterns say what each function's bytes are; the vtable says that
		// they are the two virtuals of this object, so a stale pattern turns the
		// feature off instead of calling something else.
		bool VtableHoldsBoth(const void* function)
		{
			if (g_vtableChecked)
				return !g_rejected;
			g_vtableChecked = true;

			const uintptr_t* vtable = *static_cast<const uintptr_t* const*>(function);
			std::array<uintptr_t, kVtableSlots> slots{};
			int32_t  count = 0;
			uint32_t exceptionCode = 0;
			while (count < kVtableSlots && LayoutCheck::ReadVtableSlot(vtable, count, slots[count], exceptionCode))
				++count;

			if (SlotsInOrder(slots.data(), count, reinterpret_cast<uintptr_t>(g_initialize),
					reinterpret_cast<uintptr_t>(g_destroy)))
				return true;

			g_rejected = true;
			ModLoaderLogger::LogWarn(L"[ParamBlocks] A UFunction's vtable does not hold InitializeStruct and DestroyStruct as expected: parameter blocks are not available on this game build");
			return false;
		}

		bool Describe(void* function, FunctionShape& out)
		{
			int32_t index = 0, serial = 0;
			if (!ReadLiveFunction(function, index, serial) || !VtableHoldsBoth(function))
				return false;

			const auto* type = static_cast<const SDK::UStruct*>(function);
			out.function  = function;
			out.size      = static_cast<uint32_t>(type->Size);
			out.alignment = static_cast<uint32_t>(type->MinAlignment);
			out.index     = index;
			out.serial    = serial;
			for (const SDK::FField* field = type->ChildProperties; field; field = field->Next)
			{
				const auto* property = static_cast<const SDK::FProperty*>(field);
				if (!(property->PropertyFlags & static_cast<uint64_t>(SDK::EPropertyFlags::Parm)))
					continue;
				out.params.push_back(ParamSlot{ property->Name.GetRawString(),
					static_cast<uint32_t>(property->Offset),
					static_cast<uint32_t>(property->ElementSize * property->ArrayDim) });
			}
			return true;
		}

		bool StillAlive(const FunctionShape& shape)
		{
			// Through the slot, so freed memory is never read.
			SDK::FUObjectItem* item = Hooks::GObjectWalk::GetUObjectItem(shape.index);
			return item && item->Object == shape.function
				&& Hooks::GObjectWalk::AllocateOrReadSerialNumber(item) == shape.serial
				&& !Hooks::GObjectWalk::IsDeadObject(static_cast<SDK::UObject*>(shape.function));
		}

		// 0 on a miss; preflight has already logged why.
		LifecycleFn Find(const char* name)
		{
			for (const ScanPatterns::PreflightEntry& entry : ScanPatterns::PreflightRegistry)
			{
				if (std::strcmp(entry.name, name) != 0)
					continue;
				const ScanValidation::Result result = PatternPreflight::Resolve(entry);
				return result.Succeeded() ? reinterpret_cast<LifecycleFn>(result.address) : nullptr;
			}
			return nullptr;
		}
	}

	void InstallGameOps()
	{
		g_initialize = Find("UStruct::InitializeStruct");
		g_destroy = Find("UStruct::DestroyStruct");
		SetOps(ParamOps{ &EngineAllocator::Alloc, &EngineAllocator::Free, &GameThreadDispatch::IsGameThread,
			&Available, &Describe, &StillAlive, g_initialize, g_destroy });
	}
}
