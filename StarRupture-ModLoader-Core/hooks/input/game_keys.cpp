#include "pch.h"
#include "game_keys.h"
#include "game_keys_rules.h"
#include "keybind_registry.h"

#include "hooks/game/gobject_walk/gobject_walk.h"
#include "hooks/game/object_properties/object_properties.h"
#include "hooks/memory/engine_allocator.h"
#include "logging/log.h"
#include "utils/engine_call_utils.h"
#include "Engine_classes.hpp"
#include "Engine_parameters.hpp"

#include <atomic>
#include <cstring>
#include <set>
#include <string>

// Everything is found by name in the game's reflection data: no offset of any
// build is written down here. Where the game's own types are laid out by the
// engine and not by reflection (a set's storage), GameKeysRules reads them, and
// rejects what does not look right. A pointer into the game lives inside one
// read on the game thread; the settings object is kept only as an index and a
// serial number, checked each time.
namespace Hooks::Input::GameKeys
{
	namespace
	{
		namespace OP = Hooks::ObjectProperties;
		namespace GW = Hooks::GObjectWalk;
		namespace GR = Hooks::Input::GameKeysRules;
		using UI::KeysPageModel::GameKey;

		GR::Store    s_store;
		GR::Schedule s_schedule;

		// Game thread only from here on.
		std::set<std::string> s_reasons;     // what has been logged already
		int                   s_lastCount = -1;
		bool                  s_disabled  = false;   // a read faulted: not tried again
		int32_t               s_settingsIndex  = -1; // weak reference to the settings object
		int32_t               s_settingsSerial = 0;
		uint64_t              s_nextWalkMs     = 0;  // a walk that found nothing is not repeated at once

		constexpr uint32_t kFuncNative = 0x400;

		void LogOnce(const std::string& reason)
		{
			if (s_reasons.insert(reason).second)
				LogToFile::Info("[GameKeys] Not reading the game's key bindings: %s.", reason.c_str());
		}

		bool HasFlag(SDK::FProperty* property, SDK::EClassCastFlags flag)
		{
			return property && property->ClassPrivate
				&& (property->ClassPrivate->CastFlags & static_cast<uint64_t>(flag)) != 0;
		}

		// ---- The settings object

		SDK::UObject* CachedSettings()
		{
			if (s_settingsIndex < 0 || s_settingsIndex >= SDK::UObject::GObjects->Num())
				return nullptr;
			SDK::UObject* object = SDK::UObject::GObjects->GetByIndex(s_settingsIndex);
			SDK::FUObjectItem* item = object ? GW::GetUObjectItem(s_settingsIndex) : nullptr;
			if (!item || GW::AllocateOrReadSerialNumber(item) != s_settingsSerial || GW::IsDeadObject(object))
				return nullptr;
			return object;
		}

		SDK::UObject* FindSettings(uint64_t now, std::string* why)
		{
			if (SDK::UObject* cached = CachedSettings())
				return cached;
			s_settingsIndex = -1;
			*why = "the game's input settings object (CrInputUserSettings) is not in memory, or this build has none";
			if (now < s_nextWalkMs)
				return nullptr;

			GW::ObjectInfo found[4];
			const int count = GW::FindObjectsByClassNameInto("CrInputUserSettings", GW::LookupMode::InstanceOnly, found, 4);
			if (count <= 0)
			{
				s_nextWalkMs = now + 10000;
				return nullptr;
			}
			SDK::FUObjectItem* item = GW::GetUObjectItem(found[0].objectIndex);
			if (!item)
				return nullptr;
			s_settingsIndex  = found[0].objectIndex;
			s_settingsSerial = GW::AllocateOrReadSerialNumber(item);
			return found[0].object;
		}

		// The active key profile: GetActiveKeyProfile takes nothing and returns one pointer.
		// Called only when the function's parameter block is exactly that one pointer,
		// so the call cannot write past the buffer.
		bool GetActiveProfile(SDK::UObject* settings, SDK::UObject** out)
		{
			SDK::UFunction* func = GW::ResolveUFunction("EnhancedInputUserSettings", "GetActiveKeyProfile");
			if (!func || static_cast<size_t>(func->Size) != sizeof(SDK::UObject*))
				return false;
			alignas(8) uint8_t params[sizeof(SDK::UObject*)] = {};
			if (!GW::InvokeResolvedUFunction(settings, func, params))
				return false;
			std::memcpy(out, params, sizeof(*out));
			return true;
		}

		// ---- Text (FText to a plain string). The engine's own Conv_TextToString, used only
		// where its parameter block is the one the SDK knows; never written to.

		bool TextConversionUsable(std::string* why)
		{
			using P = SDK::Params::KismetTextLibrary_Conv_TextToString;
			SDK::UClass* cls = SDK::UKismetTextLibrary::StaticClass();
			SDK::UFunction* func = cls ? cls->GetFunction("KismetTextLibrary", "Conv_TextToString") : nullptr;
			if (!func)
				*why = "Conv_TextToString is not in the game's reflection data";
			else if (!(static_cast<uint32_t>(func->FunctionFlags) & kFuncNative))
				*why = "Conv_TextToString is not a native function here";
			else if (static_cast<size_t>(func->Size) != sizeof(P))
				*why = "Conv_TextToString takes a parameter block of another size than the SDK's";
			else
			{
				SDK::FProperty* in  = OP::FindPropertyByName(func, "InText");
				SDK::FProperty* ret = OP::FindPropertyByName(func, "ReturnValue");
				if (!in || !ret || static_cast<size_t>(in->Offset) != offsetof(P, InText) || static_cast<size_t>(ret->Offset) != offsetof(P, ReturnValue))
					*why = "Conv_TextToString's parameters are not where the SDK has them";
				else
					return true;
			}
			return false;
		}

		bool CallConv(SDK::UObject* object, SDK::UFunction* func, void* params)
		{
			__try
			{
				object->ProcessEvent(func, params);
				return true;
			}
			__except (EngineCall::SehFilter(GetExceptionCode()))
			{
				return false;
			}
		}

		// "" when the text is empty or cannot be converted.
		std::string TextOf(const void* ftext)
		{
			using P = SDK::Params::KismetTextLibrary_Conv_TextToString;
			static int s_usable = -1;   // -1 not checked, 0 no, 1 yes
			if (s_usable < 0)
			{
				std::string why;
				s_usable = TextConversionUsable(&why) ? 1 : 0;
				if (!s_usable)
					LogToFile::Info("[GameKeys] Action names use the bind's internal name: %s.", why.c_str());
			}
			if (s_usable != 1 || !ftext)
				return std::string();

			SDK::UFunction* func = SDK::UKismetTextLibrary::StaticClass()->GetFunction("KismetTextLibrary", "Conv_TextToString");
			SDK::UObject* object = SDK::UKismetTextLibrary::GetDefaultObj();
			if (!func || !object)
				return std::string();

			P params{};
			std::memcpy(&params.InText, ftext, sizeof(params.InText));   // a copy of the handle, never released here
			if (!CallConv(object, func, &params))
				return std::string();
			std::string text = params.ReturnValue.ToString();
			// The string's buffer was allocated by the engine and is not ours to keep.
			if (params.ReturnValue.GetDataPtr() && EngineAllocator::IsAvailable())
				EngineAllocator::Free(const_cast<wchar_t*>(params.ReturnValue.GetDataPtr()));
			return text;
		}

		// ---- The walk

		std::string SpellKey(const std::string& name)
		{
			const EModKey key = NameToModKey(name.c_str());
			if (key == EModKey::Unknown)
				return std::string();
			char buffer[64];
			return FormatComboString(key, EModKeyMod_None, buffer, sizeof(buffer));
		}

		bool ReadRows(uint64_t now, std::vector<GameKey>* rows, std::string* why)
		{
			SDK::UObject* settings = FindSettings(now, why);
			if (!settings)
				return false;

			SDK::UObject* profile = nullptr;
			if (!GetActiveProfile(settings, &profile))
			{
				*why = "the input settings have no GetActiveKeyProfile function here, or it takes more than one pointer";
				return false;
			}
			if (!profile || GW::IsDeadObject(profile))
			{
				*why = "the game has no active key profile yet";
				return false;
			}

			SDK::FProperty* mapProp = OP::FindPropertyByName(profile->Class, "PlayerMappedKeys");
			if (!HasFlag(mapProp, SDK::EClassCastFlags::MapProperty))
			{
				*why = "the key profile has no PlayerMappedKeys map";
				return false;
			}
			SDK::FProperty* valueProp = static_cast<SDK::FMapProperty*>(mapProp)->ValueProperty;
			SDK::UStruct*   rowType   = OP::GetPropertyStructType(valueProp);
			SDK::FProperty* setProp   = rowType ? OP::FindPropertyByName(rowType, "Mappings") : nullptr;
			if (!HasFlag(setProp, SDK::EClassCastFlags::SetProperty))
			{
				*why = "the key rows have no Mappings set";
				return false;
			}
			SDK::FProperty* elementProp = static_cast<SDK::FSetProperty*>(setProp)->ElementProperty;
			SDK::UStruct*   mappingType = OP::GetPropertyStructType(elementProp);
			if (!mappingType)
			{
				*why = "the Mappings set does not hold structs";
				return false;
			}

			SDK::FProperty* nameProp     = OP::FindPropertyByName(mappingType, "MappingName");
			SDK::FProperty* displayProp  = OP::FindPropertyByName(mappingType, "DisplayName");
			SDK::FProperty* categoryProp = OP::FindPropertyByName(mappingType, "DisplayCategory");
			SDK::FProperty* keyProp      = OP::FindPropertyByName(mappingType, "CurrentKey");
			SDK::UStruct*   keyType      = OP::GetPropertyStructType(keyProp);
			SDK::FProperty* keyNameProp  = keyType ? OP::FindPropertyByName(keyType, "KeyName") : nullptr;
			if (OP::GetPropertyKind(nameProp) != OP::PropertyKind::Name || OP::GetPropertyKind(keyNameProp) != OP::PropertyKind::Name)
			{
				*why = "a key mapping has no MappingName or CurrentKey.KeyName of the expected kind";
				return false;
			}

			const bool displayIsText  = HasFlag(displayProp, SDK::EClassCastFlags::TextProperty) && displayProp->ElementSize == 16;
			const bool categoryIsText = HasFlag(categoryProp, SDK::EClassCastFlags::TextProperty) && categoryProp->ElementSize == 16;

			// The stride rounds to 8: the game's key structs hold names, texts, ints
			// and pointers, none with a stricter alignment, and reflection gives no
			// alignment to check it against.
			const int32_t pairStride = GR::ElementStride(valueProp->Offset + valueProp->ElementSize);
			const int32_t setStride  = GR::ElementStride(elementProp->ElementSize);
			const uint8_t* map = static_cast<const uint8_t*>(OP::GetPropertyRawPtr(profile, mapProp));

			const int32_t pairs = GR::ForEachElement(map, pairStride, [&](const uint8_t* pair)
			{
				const uint8_t* mappings = pair + valueProp->Offset + setProp->Offset;
				GR::ForEachElement(mappings, setStride, [&](const uint8_t* mapping)
				{
					if (static_cast<int32_t>(rows->size()) >= GR::kMaxRows)
						return;
					char name[128] = {}, keyName[128] = {};
					void* m = const_cast<uint8_t*>(mapping);
					OP::GetNameProperty(m, nameProp, name, sizeof(name));
					OP::GetNameProperty(const_cast<uint8_t*>(mapping + keyProp->Offset), keyNameProp, keyName, sizeof(keyName));

					GameKey row;
					row.combo = GR::ComboFor(keyName, SpellKey);
					if (row.combo.empty())
						return;   // unbound
					// Only a text property goes to the text conversion: an FString is 16 bytes too.
					if (displayIsText)
						row.action = TextOf(mapping + displayProp->Offset);
					if (row.action.empty())
						row.action = name;
					if (categoryIsText)
						row.situation = TextOf(mapping + categoryProp->Offset);
					rows->push_back(std::move(row));
				});
			});
			if (pairs < 0)
			{
				*why = "PlayerMappedKeys does not look like a map here";
				return false;
			}
			return true;
		}

		bool ReadGuarded(uint64_t now, std::vector<GameKey>* rows, std::string* why)
		{
			__try
			{
				return ReadRows(now, rows, why);
			}
			__except (EngineCall::SehFilter(GetExceptionCode()))
			{
				s_disabled = true;
				*why = "reading the game's memory faulted, so it is not tried again this session";
				return false;
			}
		}
	}

	void Want()
	{
		s_schedule.Want(GetTickCount64());
	}

	void Tick()
	{
		if (s_disabled)
			return;
		const uint64_t now = GetTickCount64();
		if (!s_schedule.Due(now) || !OP::IsReady())
			return;

		std::vector<GameKey> rows;
		std::string why;
		if (!ReadGuarded(now, &rows, &why))
		{
			rows.clear();
			LogOnce(why);
		}
		rows = GR::Keep(std::move(rows));
		s_store.Publish(rows);

		const int count = static_cast<int>(rows.size());
		if (count > 0 && s_lastCount <= 0)
		{
			LogToFile::Info("[GameKeys] Read %d of the game's key bindings for the Keys page. The mod key the game adds to a bind is not read, so a bind that needs one shows its plain key.", count);
			s_lastCount = count;
		}
		else if (count == 0 && s_lastCount > 0)
		{
			LogToFile::Info("[GameKeys] The game's key bindings are gone (%d before); the Keys page lists none.", s_lastCount);
			s_lastCount = 0;
		}
		else if (s_lastCount < 0)
			s_lastCount = count;
	}

	std::vector<GameKey> Snapshot() { return s_store.Snapshot(); }
	uint32_t Revision()            { return s_store.Revision(); }
}
