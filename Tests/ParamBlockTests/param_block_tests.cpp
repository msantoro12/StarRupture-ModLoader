// The parameter block bookkeeping against a stand-in engine. The fake
// constructor gives each parameter memory of its own, as the engine's does for a
// string, container or text, and the fake destructor releases what it finds in
// the block. Every allocation is counted, so a block that is not destroyed
// properly shows up. The engine's real constructors are not covered here.

#include "Basic.hpp"

#include "logging/logger.h"
#include "params/param_blocks.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <set>
#include <string>
#include <vector>

static int s_failed = 0;

static void Check(bool ok, const char* what)
{
	if (!ok)
	{
		++s_failed;
		std::printf("FAIL %s\n", what);
	}
}

// ---------------------------------------------------------------------------
// Log capture
// ---------------------------------------------------------------------------
static std::vector<std::wstring> s_warnings;

namespace ModLoaderLogger
{
	void LogWarn(const wchar_t* format, ...)
	{
		wchar_t line[512];
		va_list args;
		va_start(args, format);
		vswprintf_s(line, format, args);
		va_end(args);
		s_warnings.push_back(line);
	}
}

static bool LastWarningHas(const wchar_t* text)
{
	return !s_warnings.empty() && s_warnings.back().find(text) != std::wstring::npos;
}

// ---------------------------------------------------------------------------
// Fake engine
// ---------------------------------------------------------------------------
struct FakeParam
{
	const char*           name;
	uint32_t              offset;
	uint32_t              size;
	std::vector<uint32_t> owns;   // offsets in the parameter of the pointers it owns
};

struct FakeFunction
{
	uint32_t               size      = 0;
	uint32_t               alignment = 8;
	std::vector<FakeParam> params;
};

struct Engine
{
	std::set<void*>                live;
	std::set<const FakeFunction*>  functions;
	bool     gameThread        = true;
	bool     available         = true;
	bool     alive             = true;
	bool     failAlloc         = false;
	bool     describeBreaksIt  = false;
	bool     zeroedAtInit      = true;
	int      describes         = 0;
	int      allocs            = 0;
	int      frees             = 0;
	int      badFrees          = 0;
	int      inits             = 0;
	int      destroys          = 0;
	size_t   lastSize          = 0;
	uint32_t lastAlignment     = 0;
	const void* lastStruct     = nullptr;
	void*       lastDest       = nullptr;
	int32_t     lastDim        = 0;
};
static Engine g_engine;

static void* EngineAlloc(size_t size, uint32_t alignment)
{
	++g_engine.allocs;
	g_engine.lastSize      = size;
	g_engine.lastAlignment = alignment;
	if (g_engine.failAlloc)
		return nullptr;
	void* ptr = _aligned_malloc(size, alignment);
	std::memset(ptr, 0xCD, size);
	g_engine.live.insert(ptr);
	return ptr;
}

static void EngineFree(void* ptr)
{
	++g_engine.frees;
	if (g_engine.live.erase(ptr) != 1)
	{
		++g_engine.badFrees;
		return;
	}
	_aligned_free(ptr);
}

static bool OnGameThread() { return g_engine.gameThread; }
static bool Available()    { return g_engine.available; }

static bool Describe(void* function, ParamBlocks::FunctionShape& out)
{
	++g_engine.describes;
	if (g_engine.describeBreaksIt)
	{
		g_engine.available = false;
		return false;
	}
	const auto* fake = static_cast<const FakeFunction*>(function);
	if (!g_engine.functions.count(fake))
		return false;

	out.function  = function;
	out.size      = fake->size;
	out.alignment = fake->alignment;
	out.index     = 7;
	out.serial    = 3;
	for (const FakeParam& param : fake->params)
		out.params.push_back({ param.name, param.offset, param.size });
	return true;
}

static bool StillAlive(const ParamBlocks::FunctionShape& shape)
{
	return g_engine.alive && shape.index == 7 && shape.serial == 3;
}

static void Initialize(const void* ustruct, void* dest, int32_t arrayDim)
{
	++g_engine.inits;
	g_engine.lastStruct = ustruct;
	g_engine.lastDest   = dest;
	g_engine.lastDim    = arrayDim;

	const auto* fake  = static_cast<const FakeFunction*>(ustruct);
	auto*       bytes = static_cast<uint8_t*>(dest);
	for (uint32_t i = 0; i < fake->size && i < 4096; ++i)
		if (bytes[i] != 0)
			g_engine.zeroedAtInit = false;

	// Takes the registry's lock, so this hangs or throws if Create holds it here.
	Check(!ParamBlocks::GetParam(dest, "none", nullptr), "a block is not registered while it is built");

	for (const FakeParam& param : fake->params)
		for (uint32_t at : param.owns)
		{
			void* owned = EngineAlloc(32, 16);
			std::memcpy(bytes + param.offset + at, &owned, sizeof(owned));
		}
}

static void DestroyContents(const void* ustruct, void* dest, int32_t arrayDim)
{
	++g_engine.destroys;
	g_engine.lastStruct = ustruct;
	g_engine.lastDest   = dest;
	g_engine.lastDim    = arrayDim;

	Check(!ParamBlocks::GetParam(dest, "none", nullptr), "a block leaves the registry before it is destroyed");

	for (const FakeParam& param : static_cast<const FakeFunction*>(ustruct)->params)
		for (uint32_t at : param.owns)
		{
			void* owned = nullptr;
			std::memcpy(&owned, static_cast<uint8_t*>(dest) + param.offset + at, sizeof(owned));
			EngineFree(owned);
		}
}

static const ParamBlocks::ParamOps kFakeOps = {
	EngineAlloc, EngineFree, OnGameThread, Available, Describe, StillAlive, Initialize, DestroyContents
};

// The functions fit the table a plugin calls through.
static const IPluginParamBlocks g_api = {
	ParamBlocks::IsAvailable, ParamBlocks::Create, ParamBlocks::GetParam, ParamBlocks::Destroy
};

static const IPluginSelf g_self = { "TestPlugin", "1.0", nullptr, nullptr, nullptr };

static void Reset()
{
	for (void* ptr : g_engine.live)
		_aligned_free(ptr);
	g_engine = Engine{};
	s_warnings.clear();
}

// ---------------------------------------------------------------------------
// One block per owning type
// ---------------------------------------------------------------------------
static void OwningParam(const char* what, uint32_t size, std::vector<uint32_t> owns)
{
	Reset();
	const int failedBefore = s_failed;
	const size_t owned = owns.size();
	FakeFunction function{ 16 + size, 8, { { "Count", 0, 4, {} }, { "Value", 16, size, owns } } };
	g_engine.functions.insert(&function);

	void* block = g_api.Create(&g_self, &function);
	Check(block != nullptr, "created");
	if (block)
	{
		Check(g_engine.inits == 1 && g_engine.lastStruct == &function && g_engine.lastDest == block && g_engine.lastDim == 1,
			"initialised once, as one instance of the function");
		Check(g_engine.zeroedAtInit, "zeroed before it is initialised");
		Check(g_engine.live.size() == 1 + owned, "the block and what it owns are allocated");

		uint32_t got = 0;
		auto* value = static_cast<uint8_t*>(g_api.GetParam(block, "Value", &got));
		Check(value == static_cast<uint8_t*>(block) + 16 && got == size, "the parameter is where the function put it");
		if (value)
		{
			void* first = nullptr;
			std::memcpy(&first, value + owns[0], sizeof(first));
			Check(g_engine.live.count(first) == 1, "the parameter holds what was built for it");
		}

		Check(g_api.Destroy(&g_self, block), "destroyed");
		Check(g_engine.destroys == 1 && g_engine.lastStruct == &function && g_engine.lastDest == block && g_engine.lastDim == 1,
			"contents destroyed once, as one instance of the function");
		Check(g_engine.live.empty() && g_engine.badFrees == 0, "no allocation is left");
		Check(s_warnings.empty(), "nothing logged");
	}
	std::printf("%s %s\n", s_failed == failedBefore ? "ok  " : "FAIL", what);
}

static void TestString() { OwningParam("FString", sizeof(SDK::FString), { 0 }); }
static void TestArray()  { OwningParam("TArray", sizeof(SDK::TArray<int32_t>), { 0 }); }
static void TestSet()    { OwningParam("TSet", sizeof(SDK::TSet<int32_t>), { 0, 0x40 }); }
static void TestMap()    { OwningParam("TMap", sizeof(SDK::TMap<int32_t, int32_t>), { 0, 0x40 }); }
static void TestText()   { OwningParam("FText", sizeof(SDK::FText), { 0 }); }

// ---------------------------------------------------------------------------
// Refusals and release
// ---------------------------------------------------------------------------
static FakeFunction TextFunction()
{
	return { 16, 8, { { "InText", 0, 16, { 0 } } } };
}

static void TestNoOps()
{
	Check(!g_api.IsAvailable(), "unavailable before the engine is wired");
	Check(!g_api.Create(&g_self, reinterpret_cast<void*>(1)), "no block before the engine is wired");
	Check(!g_api.Destroy(&g_self, reinterpret_cast<void*>(1)), "nothing to destroy before the engine is wired");
}

static void TestGameThread()
{
	Reset();
	FakeFunction function = TextFunction();
	g_engine.functions.insert(&function);

	g_engine.gameThread = false;
	Check(!g_api.Create(&g_self, &function), "off the game thread: no block");
	Check(g_engine.describes == 0 && g_engine.allocs == 0 && g_engine.inits == 0, "off the game thread: no engine call");
	Check(s_warnings.size() == 1 && LastWarningHas(L"TestPlugin") && LastWarningHas(L"game thread"),
		"off the game thread: one line names the plugin and why");

	g_engine.gameThread = true;
	void* block = g_api.Create(&g_self, &function);
	Check(block != nullptr, "created on the game thread");

	g_engine.gameThread = false;
	s_warnings.clear();
	const int frees = g_engine.frees;
	Check(!g_api.Destroy(&g_self, block), "off the game thread: Destroy is false");
	Check(g_engine.destroys == 0 && g_engine.frees == frees, "off the game thread: Destroy makes no engine call");
	Check(s_warnings.size() == 1 && LastWarningHas(L"TestPlugin") && LastWarningHas(L"game thread"),
		"off the game thread: Destroy logs");
	Check(g_api.GetParam(block, "InText", nullptr) != nullptr, "the block stays registered");

	g_engine.gameThread = true;
	Check(g_api.Destroy(&g_self, block) && g_engine.live.empty(), "and can be destroyed on the game thread");
}

static void TestUnavailable()
{
	Reset();
	FakeFunction function = TextFunction();
	g_engine.functions.insert(&function);

	g_engine.available = false;
	Check(!g_api.IsAvailable(), "IsAvailable follows the engine");
	Check(!g_api.Create(&g_self, &function), "unavailable: no block");
	Check(g_engine.describes == 0 && g_engine.allocs == 0, "unavailable: no engine call");
	Check(LastWarningHas(L"not available"), "unavailable: logged");

	g_engine.available = true;
	g_engine.describeBreaksIt = true;
	Check(!g_api.Create(&g_self, &function) && LastWarningHas(L"not available"),
		"found unusable while describing: the line says so");
}

static void TestBadFunction()
{
	Reset();
	FakeFunction unknown = TextFunction();
	Check(!g_api.Create(&g_self, &unknown), "not a function: no block");
	Check(LastWarningHas(L"TestPlugin") && LastWarningHas(L"not a live UFunction"), "not a function: logged");
	Check(!g_api.Create(&g_self, nullptr), "null function: no block");
	Check(g_engine.allocs == 0 && g_engine.inits == 0, "nothing allocated for either");

	Check(!g_api.Create(nullptr, nullptr) && LastWarningHas(L"unknown plugin"), "a missing self is still named");
}

static void TestSizes()
{
	Reset();
	FakeFunction function;
	g_engine.functions.insert(&function);

	for (uint32_t bad : { 0u, 24u })
	{
		function.alignment = bad;
		Check(!g_api.Create(&g_self, &function) && LastWarningHas(L"power of two"), "alignment not a power of two");
	}

	function.alignment = 8;
	for (uint32_t bad : { ParamBlocks::kMaxBlockSize + 1, 0xFFFFFFFFu })
	{
		function.size = bad;
		Check(!g_api.Create(&g_self, &function) && LastWarningHas(L"1 MiB"), "over 1 MiB");
	}
	Check(g_engine.allocs == 0, "nothing allocated for a refused shape");

	function.size = ParamBlocks::kMaxBlockSize;
	void* largest = g_api.Create(&g_self, &function);
	Check(largest != nullptr, "exactly 1 MiB is allowed");
	g_api.Destroy(&g_self, largest);

	function.size = 0;
	void* empty = g_api.Create(&g_self, &function);
	Check(empty && g_engine.lastSize == 16 && g_engine.lastAlignment == 16, "no parameters: 16 bytes at 16");
	g_api.Destroy(&g_self, empty);

	function.size = 20;
	void* rounded = g_api.Create(&g_self, &function);
	Check(rounded && g_engine.lastSize == 24 && g_engine.lastAlignment == 16, "size rounded up to the alignment");
	g_api.Destroy(&g_self, rounded);

	function.size = 40;
	function.alignment = 32;
	void* aligned = g_api.Create(&g_self, &function);
	Check(aligned && g_engine.lastSize == 64 && g_engine.lastAlignment == 32, "a larger alignment is kept");
	g_api.Destroy(&g_self, aligned);

	g_engine.failAlloc = true;
	const int inits = g_engine.inits;
	Check(!g_api.Create(&g_self, &function) && LastWarningHas(L"out of memory"), "allocation failure");
	Check(g_engine.inits == inits && g_engine.live.empty(), "nothing initialised or left over");
}

static void TestDoubleDestroy()
{
	Reset();
	FakeFunction function = TextFunction();
	g_engine.functions.insert(&function);
	void* block = g_api.Create(&g_self, &function);
	void* other = g_api.Create(&g_self, &function);

	Check(g_api.Destroy(&g_self, block), "destroyed");
	const int destroys = g_engine.destroys, frees = g_engine.frees;
	Check(!g_api.Destroy(&g_self, block), "a second Destroy is false");
	int local = 0;
	Check(!g_api.Destroy(&g_self, &local) && !g_api.Destroy(&g_self, nullptr), "an unknown pointer is false");
	Check(g_engine.destroys == destroys && g_engine.frees == frees, "neither touches anything");
	Check(g_api.Destroy(&g_self, other) && g_engine.live.empty() && g_engine.badFrees == 0, "the other block is unharmed");
}

static void TestDeadFunction()
{
	Reset();
	FakeFunction function = TextFunction();
	g_engine.functions.insert(&function);
	void* block = g_api.Create(&g_self, &function);

	g_engine.alive = false;
	Check(g_api.Destroy(&g_self, block), "unloaded function: the block is released");
	Check(g_engine.destroys == 0, "unloaded function: contents not destroyed");
	Check(g_engine.live.size() == 1 && !g_engine.live.count(block), "only what the block held is left");
	Check(LastWarningHas(L"TestPlugin") && LastWarningHas(L"leaked"), "unloaded function: the leak is logged");
	Check(!g_api.Destroy(&g_self, block), "unloaded function: the block is gone");
}

static void TestGetParam()
{
	Reset();
	FakeFunction function{ 40, 8, { { "InText", 0, 16, { 0 } }, { "Count", 16, 4, {} }, { "ReturnValue", 24, 16, { 0 } } } };
	g_engine.functions.insert(&function);
	void* block = g_api.Create(&g_self, &function);
	auto* bytes = static_cast<uint8_t*>(block);
	const int describes = g_engine.describes;

	uint32_t size = 99;
	Check(g_api.GetParam(block, "Count", &size) == bytes + 16 && size == 4, "by name");
	Check(g_api.GetParam(block, "returnvalue", &size) == bytes + 24 && size == 16, "case is ignored");
	Check(g_api.GetParam(block, "InText", nullptr) == bytes, "outSize may be null");
	size = 99;
	Check(!g_api.GetParam(block, "Missing", &size) && size == 0, "unknown name");
	Check(!g_api.GetParam(block, "In", nullptr) && !g_api.GetParam(block, nullptr, nullptr), "no partial or null name");
	int local = 0;
	Check(!g_api.GetParam(&local, "Count", nullptr) && !g_api.GetParam(nullptr, "Count", nullptr), "unknown block");

	// The snapshot answers even when the function can no longer be read.
	function.params.clear();
	Check(g_api.GetParam(block, "Count", nullptr) == bytes + 16 && g_engine.describes == describes,
		"read from the snapshot, not the function");

	g_engine.alive = false;
	g_api.Destroy(&g_self, block);
	Check(!g_api.GetParam(block, "Count", nullptr), "gone after Destroy");
}

static void TestSlotsInOrder()
{
	const uintptr_t slots[] = { 1, 2, 3, 4 };
	const uintptr_t reversed[] = { 3, 2 };

	Check(ParamBlocks::SlotsInOrder(slots, 4, 2, 3), "slots: both, in order");
	Check(ParamBlocks::SlotsInOrder(slots, 4, 1, 4), "slots: in order with others between");
	Check(!ParamBlocks::SlotsInOrder(reversed, 2, 2, 3), "slots: reversed");
	Check(!ParamBlocks::SlotsInOrder(slots, 4, 9, 3), "slots: initialize missing");
	Check(!ParamBlocks::SlotsInOrder(slots, 4, 2, 9), "slots: destroy missing");
	Check(!ParamBlocks::SlotsInOrder(slots, 0, 1, 2), "slots: none");
}

int main()
{
	TestSlotsInOrder();
	TestNoOps();
	ParamBlocks::SetOps(kFakeOps);

	TestString();
	TestArray();
	TestSet();
	TestMap();
	TestText();
	TestGameThread();
	TestUnavailable();
	TestBadFunction();
	TestSizes();
	TestDoubleDestroy();
	TestDeadFunction();
	TestGetParam();
	Reset();

	std::printf("%d failed\n", s_failed);
	return s_failed ? 1 : 0;
}
