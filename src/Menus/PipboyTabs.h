#pragma once

#include "Shared/SharedDeclarations.h"
#include "Systems/ProximityMarkers.h"
#include "Systems/Skills.h"
#include <Shared/InventoryHelpers.h>

// Massive thanks to Neanka - the OG interface god.
// https://github.com/Neanka/f4se/tree/master/f4se/PipboyTabs


namespace Cascadia
{
	namespace PipboyTabs
	{
		struct avifStruct
		{
			std::uint32_t type;
			std::uint32_t showListOnly;
			std::string id;
			std::string name;
			std::uint32_t page;
			BSTArray<TESForm*> list1;
			BSTArray<TESForm*> list2;
			std::vector<std::string> stringList;
			BSTArray<TESForm*> filters;
			std::vector<float> maxValues;
			std::uint32_t precision;
		};
		std::vector<avifStruct> avifPages;

		Scaleform::GFx::Value loader;


		class Scaleform_GetAreas : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params)
			{
				Scaleform::GFx::Value arrVal;
				a_params.movie->asMovieRoot->CreateArray(&arrVal);

				const auto* player = PlayerCharacter::GetSingleton();
				if (player) {
					std::vector<std::pair<const RE::BGSQuestObjective*, RE::TESFormID>> emitted;
					auto alreadyEmitted = [&](const RE::BGSQuestObjective* a_obj, RE::TESFormID a_refID) {
						for (const auto& [obj, refID] : emitted) {
							if (obj == a_obj && refID == a_refID) {
								return true;
							}
						}
						return false;
					};

					auto pushArea = [&](const RE::BGSQuestObjective* a_obj, RE::TESFormID a_refID, float a_x, float a_y, float a_radius) {
						if (a_radius <= 0.0f || alreadyEmitted(a_obj, a_refID)) {
							return;
						}

						Scaleform::GFx::Value entry;
						a_params.movie->asMovieRoot->CreateObject(&entry);

						entry.SetMember("x", a_x);
						entry.SetMember("y", a_y);
						entry.SetMember("radius", a_radius);
						Scaleform::GFx::Value texx = a_obj->displayText.c_str();
						entry.SetMember("obj_text", texx);
						arrVal.PushBack(entry);
						emitted.emplace_back(a_obj, a_refID);

						REX::DEBUG("Area from CPP: x: {}, y: {}, radius: {}", a_x, a_y, a_radius);
					};

					// 1. Papyrus-registered MapProximityAreas (supports offset X/Y and custom radius overrides).
					for (const auto& kv : Shared::PipboyMap::MapProximityAreas) {
						if (!kv.first || kv.second.empty()) {
							continue;
						}

						for (const auto& area : kv.second) {
							if (!area.second._quest || !area.second._objective ||
								!Shared::IsQuestActive(area.second._quest) ||
								!Shared::IsObjectiveDisplayed(area.second._objective) ||
								!area.second._objective->targets)
							{
								continue;
							}

							REX::DEBUG("Objective num targets: {}", area.second._objective->numTargets);

							for (std::uint32_t targetIndex = 0; targetIndex < area.second._objective->numTargets; targetIndex++) {
								const auto* questTargetFinal = area.second._objective->targets[targetIndex];
								if (!questTargetFinal) {
									continue;
								}

								for (const auto* targetReferenceFinal : questTargetFinal->target) {
									if (!targetReferenceFinal) {
										continue;
									}

									const auto refr = targetReferenceFinal->reference.get();
									if (!refr || !ProximityMarkers::IsInSameCellOrWorldspace(player, refr.get())) {
										continue;
									}

									const auto poss = refr->GetPosition();
									pushArea(
										area.second._objective,
										refr->GetFormID(),
										area.second._x + poss.x,
										area.second._y + poss.y,
										area.second._radius);
								}
							}
						}
					}

					// 2. Active static proximity marker objectives (e.g. CAS_ProximityObjectiveMarker with ExtraRadius).
					REX::INFO(
						"GetAreas: MapProximityAreas={}, player->objectives={}, CustomMarkerForm={:08X}",
						Shared::PipboyMap::MapProximityAreas.size(),
						player->objectives.size(),
						Shared::CustomProximityMapMarkerForm ? Shared::CustomProximityMapMarkerForm->GetFormID() : 0);

					for (const auto& instObj : player->objectives) {
						const auto* obj = instObj.objective;
						if (!obj || !obj->ownerQuest ||
							!Shared::IsQuestActive(obj->ownerQuest) ||
							!Shared::IsObjectiveDisplayed(obj) ||
							!obj->targets)
						{
							continue;
						}

						for (std::uint32_t targetIndex = 0; targetIndex < obj->numTargets; targetIndex++) {
							const auto* questTargetFinal = obj->targets[targetIndex];
							if (!questTargetFinal) {
								continue;
							}

							for (const auto* targetReferenceFinal : questTargetFinal->target) {
								if (!targetReferenceFinal) {
									continue;
								}

								const auto refr = targetReferenceFinal->reference.get();
								if (!refr) {
									continue;
								}

								const bool sameCell = ProximityMarkers::IsInSameCellOrWorldspace(player, refr.get());
								const bool isStatic = Shared::IsRadiusMarkerStatic(refr.get());
								const auto* extraRadius = refr->extraList ? refr->extraList->GetByType<RE::ExtraRadius>() : nullptr;
								const float radius = extraRadius ? extraRadius->radius : -1.0f;

								if (!sameCell || !isStatic || radius <= 0.0f) {
									const auto* pCell = player->GetParentCell() ? player->GetParentCell() : player->GetSaveParentCell();
									const auto* tCell = refr->GetParentCell() ? refr->GetParentCell() : refr->GetSaveParentCell();
									REX::INFO(
										"GetAreas: skip obj='{}' ref={:08X} base={:08X} sameCell={} isStatic={} radius={} | pCell={:08X}(int={},ws={:08X}) tCell={:08X}(int={},ws={:08X})",
										obj->displayText.c_str(),
										refr->GetFormID(),
										refr->GetObjectReference() ? refr->GetObjectReference()->GetFormID() : 0,
										sameCell,
										isStatic,
										radius,
										pCell ? pCell->GetFormID() : 0,
										pCell ? pCell->IsInterior() : false,
										(pCell && !pCell->IsInterior() && pCell->worldSpace) ? pCell->worldSpace->GetFormID() : 0,
										tCell ? tCell->GetFormID() : 0,
										tCell ? tCell->IsInterior() : false,
										(tCell && !tCell->IsInterior() && tCell->worldSpace) ? tCell->worldSpace->GetFormID() : 0);
									continue;
								}

								const auto poss = refr->GetPosition();
								pushArea(obj, refr->GetFormID(), poss.x, poss.y, radius);
							}
						}
					}
				}

				Scaleform::GFx::Value rett;
				a_params.movie->asMovieRoot->CreateObject(&rett);
				rett.SetMember("retArr", arrVal);
				*a_params.retVal = rett;
			}
		};

		bool IsInventoryItemKeyOrPassword(const BGSInventoryItem* ItemToCheck) {
			return ItemToCheck && ItemToCheck->object->GetFormType() == ENUM_FORM_ID::kKEYM;
		}

		bool IsInventoryItemNote(const BGSInventoryItem* ItemToCheck) {
			if (!ItemToCheck) return false;

			if (ItemToCheck->object->GetFormType() == ENUM_FORM_ID::kNOTE) {
				// Notes and Holotapes
				auto noteItem = static_cast<BGSNote*>(ItemToCheck->object);
				return true;
			}
			if (ItemToCheck->object->GetFormType() == ENUM_FORM_ID::kBOOK) {
				auto bookItem = static_cast<RE::TESObjectBOOK*>(ItemToCheck->object);
				// If perk magazine, it is NOT gonna be on the note list.
				return !bookItem->HasKeyword(Shared::PerkMagKeyword);
			}

			return false;
		}

		class Scaleform_GetNotesAndPasswords : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params)
			{
				Scaleform::GFx::Value returnVal, notesList, keyList;
				a_params.movie->asMovieRoot->CreateObject(&returnVal);
				a_params.movie->asMovieRoot->CreateArray(&notesList);
				//a_params.movie->asMovieRoot->CreateArray(&keyList);

				PlayerCharacter* a_actor = PlayerCharacter::GetSingleton();
				a_actor->inventoryList->rwLock.lock_read();
				for (const BGSInventoryItem& inventoryItem : a_actor->inventoryList->data) {
					/*
					if (IsInventoryItemKeyOrPassword(&inventoryItem)) {
						// Key tab
						Scaleform::GFx::Value keyObject;
						a_params.movie->asMovieRoot->CreateObject(&keyObject);
						const auto keyItem = static_cast<TESKey*>(inventoryItem.object);
						
						keyObject.SetMember("itemName", keyItem->GetFullName());

						keyList.PushBack(keyObject);
					}*/
					if (IsInventoryItemNote(&inventoryItem)) {
						// Notes tab
						Scaleform::GFx::Value noteObject;
						a_params.movie->asMovieRoot->CreateObject(&noteObject);

						if (inventoryItem.object->GetFormType() == ENUM_FORM_ID::kNOTE) {
							// Notes and Holotapes
							auto noteItem = static_cast<BGSNote*>(inventoryItem.object);
							noteObject.SetMember("itemName", noteItem->GetFullName());
							noteObject.SetMember("itemDescription", noteItem->GetFullName());
							noteObject.SetMember("itemIsBook", false);
						}
						else if (inventoryItem.object->GetFormType() == ENUM_FORM_ID::kBOOK) {
							auto bookItem = static_cast<RE::TESObjectBOOK*>(inventoryItem.object);
							noteObject.SetMember("itemName", bookItem->GetFullName());
							BSString desc;
							bookItem->GetDescription(desc);
							noteObject.SetMember("itemDescription", desc.c_str());
							noteObject.SetMember("itemIsBook", true);
						}
						else {
							continue;
						}
						

						notesList.PushBack(noteObject);
					}
				}
				a_actor->inventoryList->rwLock.unlock_read();


				returnVal.SetMember("noteList", notesList);
				//returnVal.SetMember("keyList", keyList);

				*a_params.retVal = returnVal;
			}
		};

		// For filtering
		class Scaleform_IsItemNoteOrKeyOrPassword : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params)
			{
				const auto pipboyInventoryItemIndex = a_params.args[0].GetUInt();
				const auto inventoryItemGrabbed = Cascadia::InventoryUtils::GetInventoryItemByIndex(pipboyInventoryItemIndex);
				if (inventoryItemGrabbed == nullptr || (!IsInventoryItemKeyOrPassword(inventoryItemGrabbed) && !IsInventoryItemKeyOrPassword(inventoryItemGrabbed))) {
					*a_params.retVal = false;
					return;
				}

				*a_params.retVal = true;

			}
		};

		class Scaleform_IsProximityMarker : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params)
			{

				const auto index = a_params.args[0].GetUInt();
				Shared::markerID = index;

				// @TODO: RESOLVE
				RE::ObjectRefHandle res;
				auto& mapData = RE::PipboyDataManager::GetSingleton()->mapData;
				auto ress = mapData.travelLocationRefrHandles.find(index);//.GetTravelLocationRefr(&res, index);
				if (ress != mapData.travelLocationRefrHandles.end()) {
					//REX::DEBUG("RES ID FOUND IN HASHMAP IS: {}", ress->first);
					res = ress->second;
				}

				if (res && res.get() && res.get().get()) {
					if (Shared::IsRadiusMarkerStatic(res.get().get()) || res->HasLocationRefType(Shared::CustomProximityMapMarkerRefType)) {
						*a_params.retVal = true;
						return;
					}
				}

				*a_params.retVal = false;
			}
		};

		void PopulateSkillEntry(Scaleform::GFx::Value* a_destination, Scaleform::Ptr<Scaleform::GFx::ASMovieRootBase> a_movieRoot, ActorValueInfo* a_skill, std::vector<std::string> a_stringValue)
		{
			Scaleform::GFx::Value skillEntry;
			a_movieRoot->CreateObject(&skillEntry);
			PlayerCharacter* playerCharacter = PlayerCharacter::GetSingleton();

			float value = Skills::GetPermanentSkillValue(playerCharacter, a_skill);
			float buffedValue = playerCharacter->GetActorValue(*a_skill);

			BSStringT<char> description;
			a_skill->GetDescription(description);

			skillEntry.SetMember("text", a_skill->fullName.c_str());
			skillEntry.SetMember("qname", a_skill->GetFormEditorID());
			skillEntry.SetMember("description", description.c_str());
			if (a_stringValue.size() > (int)value)
			{
				skillEntry.SetMember("stringValue", a_stringValue[(int)value].c_str());
			}
			else
			{
				skillEntry.SetMember("stringValue", "");
			}
			skillEntry.SetMember("readed", false);
			skillEntry.SetMember("formid", a_skill->formID);
			skillEntry.SetMember("value", buffedValue);
			skillEntry.SetMember("maxVal", 0.0);
			skillEntry.SetMember("basevalue", value);
			skillEntry.SetMember("modifier", buffedValue - value);
			skillEntry.SetMember("buffedvalue", buffedValue);

			std::uint32_t filter = 1;
			skillEntry.SetMember("filterFlag", filter);
			a_destination->PushBack(skillEntry);
		}

		void PopulateEntry(Scaleform::GFx::Value* a_destination, Scaleform::Ptr<Scaleform::GFx::ASMovieRootBase> a_movieRoot, TESForm* a_form1, TESForm* a_form2, std::uint32_t filter, std::vector<std::string> a_stringValue, float a_maxValue)
		{
			Scaleform::GFx::Value entry;
			a_movieRoot->CreateObject(&entry);
			float value = 0;
			float buffedValue = 0;

			std::string nameStr = "";
			std::string descriptionStr = "";

			if (a_form1->formType == ENUM_FORM_ID::kAVIF)
			{
				PlayerCharacter* playerCharacter = PlayerCharacter::GetSingleton();
				ActorValueInfo* actorValue = dynamic_cast<ActorValueInfo*>(a_form1);
				value = playerCharacter->GetBaseActorValue(*actorValue);
				buffedValue = playerCharacter->GetActorValue(*actorValue);
				nameStr = actorValue->fullName.c_str();
				
				BSStringT<char> description;
				actorValue->GetDescription(description);
				descriptionStr = description.c_str();

			}
			else if (a_form1->formType == ENUM_FORM_ID::kGLOB)
			{
				value = static_cast<TESGlobal*>(a_form1)->value;
				buffedValue = value;
			}

			if (a_form2)
			{
				if (a_form2->formType == ENUM_FORM_ID::kAVIF)
				{


					ActorValueInfo* actorValue = dynamic_cast<ActorValueInfo*>(a_form2);
					std::string tempNameStr = actorValue->fullName.c_str();
					if (tempNameStr.length() > 0) {
						nameStr = tempNameStr;
					}

					BSStringT<char> description;
					actorValue->GetDescription(description);
					std::string tempDescriptionStr = description.c_str();
					if (tempDescriptionStr.length() > 0)
					{
						descriptionStr = tempDescriptionStr;
					}

				}
			}

			entry.SetMember("readed", false);
			if (nameStr.length() > 0)
			{
				entry.SetMember("text", nameStr.c_str());
			}
			else
			{
				entry.SetMember("text", a_form1->GetFormEditorID());
			}
			entry.SetMember("qname", a_form1->GetFormEditorID());
			entry.SetMember("description", descriptionStr.c_str());
			if (a_stringValue.size() > (std::uint32_t)value)
			{
				entry.SetMember("stringValue", a_stringValue.at((std::uint32_t)value).c_str());
			}
			else
			{
				entry.SetMember("stringValue", "");
			}
			entry.SetMember("formid", a_form1->formID);

			entry.SetMember("value", buffedValue);
			entry.SetMember("maxVal", a_maxValue);
			entry.SetMember("baseValue", value);
			entry.SetMember("modifier", buffedValue - value);
			entry.SetMember("filterFlag", filter);

			a_destination->PushBack(entry);

		}

		void RefreshSkillsTabData(Scaleform::Ptr<Scaleform::GFx::ASMovieRootBase> a_movieRoot)
		{
			if (Skills::CascadiaSkillsLevelUp.size() == 0)
			{
				return;
			}

			Scaleform::GFx::Value argumentsArray[7];
			a_movieRoot->CreateString(&argumentsArray[0], "skills");
			a_movieRoot->CreateString(&argumentsArray[1], "$CAS_SKILLS");
			argumentsArray[2] = 0;
			argumentsArray[3] = 0;
			a_movieRoot->CreateObject(&argumentsArray[4]);
			Scaleform::GFx::Value skillArray;
			a_movieRoot->CreateArray(&skillArray);
			std::vector<std::string> stringArray;

			for (std::int32_t skillEntry = static_cast<std::int32_t>(Skills::CascadiaSkillsLevelUp.size()) - 1; skillEntry >= 0; skillEntry--)
			{
				ActorValueInfo* baseSkill = Skills::CascadiaSkillsLevelUp.at(skillEntry);
				PopulateSkillEntry(&skillArray, a_movieRoot, baseSkill, stringArray);
			}

			argumentsArray[4].SetMember("skillsList", skillArray);
			argumentsArray[5] = 0;
			argumentsArray[6] = 0;

			a_movieRoot->Invoke("root.Menu_mc.PipboyTabs_loader.content.registerTab", nullptr, argumentsArray, 7);
		}

		void RefreshSkillsTabIfOpen()
		{
			UI* ui = UI::GetSingleton();
			if (!ui || !ui->GetMenuOpen("PipboyMenu"))
			{
				return;
			}

			IMenu* menu = ui->GetMenu("PipboyMenu").get();
			if (!menu || !menu->uiMovie)
			{
				return;
			}

			RefreshSkillsTabData(menu->uiMovie->asMovieRoot);
		}

		class SkillsAVChangeSink : public BSTEventSink<ActorValueEvents::ActorValueChangedEvent>
		{
		public:
			static SkillsAVChangeSink& GetSingleton()
			{
				static SkillsAVChangeSink singleton;
				return singleton;
			}

			BSEventNotifyControl ProcessEvent(const ActorValueEvents::ActorValueChangedEvent& a_event, BSTEventSource<ActorValueEvents::ActorValueChangedEvent>*) override
			{
				PlayerCharacter* playerCharacter = PlayerCharacter::GetSingleton();
				if (!playerCharacter || a_event.owner != playerCharacter)
				{
					return BSEventNotifyControl::kContinue;
				}

				const ActorValueInfo* changed = &a_event.actorValue;
				bool relevant = changed == Skills::VanillaActorValues.Luck ||
				                Skills::specialToSkillsMap.find(changed) != Skills::specialToSkillsMap.end() ||
				                Skills::skillToSpecialMap.find(changed) != Skills::skillToSpecialMap.end();

				if (relevant)
				{
					RefreshSkillsTabIfOpen();
				}

				return BSEventNotifyControl::kContinue;
			}
		};

		inline void InstallSkillsTabRefresh()
		{
			PlayerCharacter* playerCharacter = PlayerCharacter::GetSingleton();
			if (!playerCharacter)
			{
				REX::CRITICAL("PlayerCharacter unavailable; skills tab will not live-update on value change.");
				return;
			}

			playerCharacter->BSTEventSource<ActorValueEvents::ActorValueChangedEvent>::RegisterSink(&SkillsAVChangeSink::GetSingleton());
		}

		void UpdateMenu_Internal(Scaleform::Ptr<Scaleform::GFx::ASMovieRootBase> a_movieRoot)
		{
			RefreshSkillsTabData(a_movieRoot);

			for (avifStruct avif : avifPages)
			{
				Scaleform::GFx::Value argumentsArray[7];
				a_movieRoot->CreateString(&argumentsArray[0], avif.id.c_str());
				a_movieRoot->CreateString(&argumentsArray[1], avif.name.c_str());
				argumentsArray[2] = avif.page;
				argumentsArray[3] = avif.type;
				a_movieRoot->CreateObject(&argumentsArray[4]);
				Scaleform::GFx::Value avifArray;
				a_movieRoot->CreateArray(&avifArray);

				for (std::int32_t avifEntry = 0; avifEntry < avif.list1.size(); avifEntry++)
				{
					TESForm* baseForm = avif.list1.at(avifEntry);

					std::uint32_t filterValue = 1;
					if (avif.filters.size() > avifEntry)
					{
						TESForm* filterForm = avif.filters[avifEntry];
						if (filterForm->formType == ENUM_FORM_ID::kGLOB)
						{
							TESGlobal* global = dynamic_cast<TESGlobal*>(filterForm);
							filterValue = (std::uint32_t)global->value;
						}
						else if (filterForm->formType == ENUM_FORM_ID::kAVIF)
						{
							PlayerCharacter* playerCharacter = PlayerCharacter::GetSingleton();

							ActorValueInfo* actorValue = dynamic_cast<ActorValueInfo*>(filterForm);
							filterValue = (std::uint32_t)playerCharacter->GetBaseActorValue(*actorValue);
						}
					}

					float maxValue;
					if (avif.maxValues.size() > avifEntry)
					{
						maxValue = avif.maxValues.at(avifEntry);
					}
					else
					{
						maxValue = avif.maxValues.at(0);
					}

					if (avif.list2.size() > avifEntry)
					{
						PopulateEntry(&avifArray, a_movieRoot, baseForm, avif.list2.at(avifEntry), filterValue, avif.stringList, maxValue);
					}
					else
					{
						PopulateEntry(&avifArray, a_movieRoot, baseForm, nullptr, filterValue, avif.stringList, maxValue);
					}
				}

				Scaleform::GFx::Value charArray;
				a_movieRoot->CreateArray(&charArray);
				for (std::uint32_t stringEntry = 0; stringEntry < avif.stringList.size(); stringEntry++)
				{
					Scaleform::GFx::Value stringValue;
					a_movieRoot->CreateString(&stringValue, avif.stringList.at(stringEntry).c_str());
					charArray.PushBack(&stringValue);
				}

				argumentsArray[4].SetMember("StringArray", charArray);
				argumentsArray[5] = avif.showListOnly;
				argumentsArray[6] = avif.precision;

				a_movieRoot->Invoke("root.Menu_mc.PipboyTabs_loader.content.registerTab", nullptr, argumentsArray, 7);
			}
		}

		class Ready : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params)
			{
				UpdateMenu_Internal(a_params.movie->asMovieRoot);
			}
		};

		class CancelTravel : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params)
			{
				Shared::CurrentMultiLoc_Target = RE::ObjectRefHandle();
				Shared::bIsMultiTravelling = false;
			}
		};

		class MarkerMultipleLocations : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params)
			{
				const auto index = a_params.args[0].GetUInt();
				Shared::markerID = index;

				Scaleform::GFx::Value arrValues;
				a_params.movie->asMovieRoot->CreateArray(&arrValues);

				// @TODO: RESOLVE
				RE::ObjectRefHandle res;
				auto& mapData = RE::PipboyDataManager::GetSingleton()->mapData;
				auto ress = mapData.travelLocationRefrHandles.find(index);
				if (ress != mapData.travelLocationRefrHandles.end())
				{
					res = ress->second;
				}



				if (res && res.get() && res.get().get())
				{
					if (res->IsMarker())
					{
						auto a = res->extraList->GetByType<RE::ExtraLinkedRefChildren>();
						if (!a || a->linkedChildren.empty() || a->linkedChildren.size() <= 1)
						{
							*a_params.retVal = arrValues;
							return;
						}

						const auto locName = res->GetMapMarkerData()->GetFullName();

						bool extAlready = false;

						for (std::uint32_t i = 0; i < a->linkedChildren.size(); i++)
						{
							const auto& linkedREF = a->linkedChildren.at(i);
							if (!linkedREF.REFR->IsMarker())
							{
								REX::CRITICAL("LinkRef index {} is not a MapMarkerData for {}", i, locName);
							}

							const bool ext = !linkedREF.REFR->GetParentCell() || linkedREF.REFR->GetParentCell()->IsExterior();

							const Scaleform::GFx::Value pushVal = ext && !extAlready ? "Exterior" : locName;
							if (ext && !extAlready) 
							{
								extAlready = ext;
							}
								
							arrValues.PushBack(pushVal);
						}

						Shared::CurrentMultiLoc_Target = res;
						Shared::bIsMultiTravelling = true;
						*a_params.retVal = arrValues;
					}
				}
			}
		};

		class FastTravelToMultiLocation_ith_Loc : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params)
			{
				const auto ith_choice = a_params.args[0].GetUInt();  // From the list which one was selected. First is Exterior, Second is Interior
				Shared::chosenI = ith_choice;

				// @TODO: RESOLVE
				if (!Shared::bIsMultiTravelling) 
				{
					return;
				}

				ObjectRefHandle res;
				auto& mapData = PipboyDataManager::GetSingleton()->mapData;
				auto ress = mapData.travelLocationRefrHandles.find(Shared::markerID);
				if (ress != mapData.travelLocationRefrHandles.end())
				{
					res = ress->second;
				}

				if (res && res.get() && res.get().get())
				{
					if (res->IsMarker()) 
					{
						auto a = res->extraList->GetByType<ExtraLinkedRefChildren>();
						if (!a || a->linkedChildren.empty() || a->linkedChildren.size() <= 1)
						{
							return;
						}

						auto refr = a->linkedChildren.at(ith_choice).REFR;

						if (!refr || !refr.get() || !refr.get().get())
						{
							Shared::bIsMultiTravelling = false;
							return;
						}

						auto finalLocccc = refr.get().get();

						Shared::FinalMultiDestination = finalLocccc;
					}
				}
			}
		};

		class Debug_ActionScript : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params) {
				std::string s = std::format("Type is not registered for debug: {}", (std::int32_t)a_params.args[0].GetType());
				switch (a_params.args[0].GetType()) {
				case Scaleform::GFx::Value::ValueType::kUInt:
					s = std::to_string(a_params.args[0].GetUInt());
					break;
				case Scaleform::GFx::Value::ValueType::kInt:
					s = std::to_string(a_params.args[0].GetInt());
					break;
				case Scaleform::GFx::Value::ValueType::kBoolean:
					s = std::to_string(a_params.args[0].GetBoolean());
					break;
				case Scaleform::GFx::Value::ValueType::kString:
					s = a_params.args[0].GetString();
					break;
				default:
					break;
				}

				REX::DEBUG(std::format("Debug_ActionScript: {}", s).c_str());
			}
		};

		class Scaleform_SetCurrentTabNumber : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params) {
				Shared::currentInventoryTabNumber = a_params.args[0].GetUInt();
			}
		};

		bool RegisterScaleform(Scaleform::GFx::Movie* a_view, Scaleform::GFx::Value* a_value)
		{
			Scaleform::GFx::Value currentSWFPath;
			// Register native code handlers.
			if (a_view->asMovieRoot->GetVariable(&currentSWFPath, "root.loaderInfo.url"))
			{
				if (_stricmp(currentSWFPath.GetString(), "Interface/PipboyMenu.swf") == 0)
				{
					Scaleform::GFx::Value root, urlRequest, loader;

					Scaleform::GFx::Value SWFDeclaration = "PipboyTabs.swf";

					a_view->asMovieRoot->GetVariable(&root, "root");
					a_view->asMovieRoot->CreateObject(&loader, "flash.display.Loader");
					a_view->asMovieRoot->CreateObject(&urlRequest, "flash.net.URLRequest", &SWFDeclaration, 1);

					Scaleform::GFx::Value urlRequest2;
					Scaleform::GFx::Value url2 = "UIMapSearchArea.swf";
					a_view->asMovieRoot->CreateObject(&urlRequest2, "flash.net.URLRequest", &url2, 1);

					loader.SetMember("name", "PipboyTabs_loader");
					root.SetMember("PipboyTabs_loader", &loader);

					Scaleform::GFx::Value pipboyTabs;
					a_view->asMovieRoot->CreateObject(&pipboyTabs);
					root.SetMember("pbt", pipboyTabs);

					Shared::RegisterFunction<Ready>(&pipboyTabs, a_view->asMovieRoot, "ready");

					Shared::RegisterFunction<MarkerMultipleLocations>(&pipboyTabs, a_view->asMovieRoot, "MarkerMultipleLocations");
					Shared::RegisterFunction<FastTravelToMultiLocation_ith_Loc>(&pipboyTabs, a_view->asMovieRoot, "FastTravelToMultiLocation_ith_Loc");
					Shared::RegisterFunction<CancelTravel>(&pipboyTabs, a_view->asMovieRoot, "CancelTravel");
					Shared::RegisterFunction<Debug_ActionScript>(&pipboyTabs, a_view->asMovieRoot, "DebugPrint");
					Shared::RegisterFunction<Scaleform_GetAreas>(&pipboyTabs, a_view->asMovieRoot, "GetAreas");
					Shared::RegisterFunction<Scaleform_IsProximityMarker>(&pipboyTabs, a_view->asMovieRoot, "IsProximityMarker");

					Shared::RegisterFunction<Scaleform_GetNotesAndPasswords>(&pipboyTabs, a_view->asMovieRoot, "GetNotesAndPasswords");
					Shared::RegisterFunction<Scaleform_IsItemNoteOrKeyOrPassword>(&pipboyTabs, a_view->asMovieRoot, "IsItemNoteOrKeyOrPassword");

					Shared::RegisterFunction<Scaleform_SetCurrentTabNumber>(&pipboyTabs, a_view->asMovieRoot, "SetCurrentTabNumber");

					loader.Invoke("load", nullptr, &urlRequest, 1);

					// root.SetMember("UIMapSearchArea_loader", &loader);
					loader.Invoke("load", nullptr, &urlRequest2, 1);

					a_view->asMovieRoot->Invoke("root.Menu_mc.addChild", nullptr, &loader, 1);
					//a_view->asMovieRoot->Invoke("root.addChild", nullptr, &loader, 1);
					
				}
				return true;
			}
			return false;
		}
	}
}
