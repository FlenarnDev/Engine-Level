#include "Systems/ProximityMarkers.h"
#include "Shared/SharedFunctions.h"

#include <algorithm>
#include <cmath>

namespace Cascadia
{
	namespace ProximityMarkers
	{
		namespace
		{
			bool g_isInsideAnyObjectiveArea = false;

			// Fallback ratio used only if vanilla distanceToPlayerSq/markerDisplayDistance are unavailable.
			constexpr float kFallbackUnitsPerMeter = 70.0f;

			[[nodiscard]] float ComputeEdgeDisplayDistance(
				float a_distToEdge,
				float a_vanillaDistToPlayerSq,
				float a_vanillaDisplayDist) noexcept
			{
				if (a_distToEdge <= 0.0f) {
					return 0.0f;
				}

				if (a_vanillaDistToPlayerSq > 1.0f && a_vanillaDisplayDist > 0.0f) {
					const float vanillaDist = std::sqrt(a_vanillaDistToPlayerSq);
					if (vanillaDist > 0.0f) {
						return (a_distToEdge / vanillaDist) * a_vanillaDisplayDist;
					}
				}

				return a_distToEdge / kFallbackUnitsPerMeter;
			}
		}

		bool IsInSameCellOrWorldspace(const RE::TESObjectREFR* a_player, const RE::TESObjectREFR* a_target)
		{
			if (!a_player || !a_target) {
				return false;
			}

			const auto* playerCell = a_player->GetParentCell();
			if (!playerCell) {
				playerCell = a_player->GetSaveParentCell();
			}

			const auto* targetCell = a_target->GetParentCell();
			if (!targetCell) {
				targetCell = a_target->GetSaveParentCell();
			}

			if (!playerCell || !targetCell) {
				return false;
			}

			const bool playerInterior = playerCell->IsInterior();
			const bool targetInterior = targetCell->IsInterior();
			if (playerInterior != targetInterior) {
				return false;
			}

			if (playerInterior) {
				return playerCell == targetCell;
			}

			const auto* playerWorld = playerCell->worldSpace;
			const auto* targetWorld = targetCell->worldSpace;
			return playerWorld != nullptr && playerWorld == targetWorld;
		}

		bool IsProximityTarget(const RE::TESObjectREFR* a_targetRef)
		{
			if (!a_targetRef) {
				return false;
			}

			if (Shared::IsRadiusMarkerStatic(a_targetRef)) {
				return true;
			}

			if (Shared::PipboyMap::MapProximityAreas.empty()) {
				return false;
			}

			const auto targetFormID = a_targetRef->GetFormID();
			for (const auto& [quest, areasByObj] : Shared::PipboyMap::MapProximityAreas) {
				if (!quest || areasByObj.empty() || !Shared::IsQuestActive(quest)) {
					continue;
				}

				for (const auto& [objIndex, area] : areasByObj) {
					if (area._radius <= 0.0f || !area._objective || !Shared::IsObjectiveDisplayed(area._objective) || !area._objective->targets) {
						continue;
					}

					for (std::uint32_t t = 0; t < area._objective->numTargets; ++t) {
						const auto* qTarget = area._objective->targets[t];
						if (!qTarget) {
							continue;
						}

						for (const auto* refData : qTarget->target) {
							if (!refData) {
								continue;
							}

							const auto refr = refData->reference.get();
							if (refr && refr->GetFormID() == targetFormID) {
								return true;
							}
						}
					}
				}
			}

			return false;
		}

		ProximityMarkerInfo Resolve(
			const RE::TESObjectREFR* a_targetRef,
			const RE::NiPoint3&      a_markerWorldPos,
			float                    a_vanillaDistToPlayerSq,
			float                    a_vanillaDisplayDist)
		{
			ProximityMarkerInfo info{};

			if (!a_targetRef) {
				return info;
			}

			const auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return info;
			}

			// Requirement: proximity UI applies only when target is in the same cell / exterior worldspace.
			if (!IsInSameCellOrWorldspace(player, a_targetRef)) {
				return info;
			}

			float        centerX = a_markerWorldPos.x;
			float        centerY = a_markerWorldPos.y;
			float        foundRadius = 0.0f;
			const RE::TESQuest*          foundQuest = nullptr;
			const RE::BGSQuestObjective* foundObjective = nullptr;

			// Fast path: custom proximity static marker carrying ExtraRadius.
			if (Shared::IsRadiusMarkerStatic(a_targetRef)) {
				if (const auto* extraRadius = a_targetRef->extraList ? a_targetRef->extraList->GetByType<RE::ExtraRadius>() : nullptr) {
					if (extraRadius->radius > 0.0f) {
						foundRadius = extraRadius->radius;
					}
				}
			}

			// Secondary path: Papyrus-registered MapProximityAreas (supports offset X/Y & non-static refs).
			if (!Shared::PipboyMap::MapProximityAreas.empty()) {
				const auto targetFormID = a_targetRef->GetFormID();
				for (const auto& [quest, areasByObj] : Shared::PipboyMap::MapProximityAreas) {
					if (!quest || areasByObj.empty() || !Shared::IsQuestActive(quest)) {
						continue;
					}

					for (const auto& [objIndex, area] : areasByObj) {
						if (!area._objective || !Shared::IsObjectiveDisplayed(area._objective) || !area._objective->targets) {
							continue;
						}

						for (std::uint32_t t = 0; t < area._objective->numTargets; ++t) {
							const auto* qTarget = area._objective->targets[t];
							if (!qTarget) {
								continue;
							}

							for (const auto* refData : qTarget->target) {
								if (!refData) {
									continue;
								}

								const auto refHandle = refData->reference;
								const auto refr = refHandle.get();
								if (!refr || refr->GetFormID() != targetFormID) {
									continue;
								}

								const float areaRadius = (area._radius > 0.0f) ? area._radius : foundRadius;
								if (areaRadius > 0.0f) {
									foundRadius = areaRadius;
									centerX = a_markerWorldPos.x + area._x;
									centerY = a_markerWorldPos.y + area._y;
									foundQuest = area._quest;
									foundObjective = area._objective;
									break;
								}
							}
							if (foundObjective) {
								break;
							}
						}
						if (foundObjective) {
							break;
						}
					}
					if (foundObjective) {
						break;
					}
				}
			}

			if (foundRadius <= 0.0f) {
				return info;
			}

			const auto  playerPos = player->GetPosition();
			const float dx = playerPos.x - centerX;
			const float dy = playerPos.y - centerY;
			const float distToCenter = std::sqrt(dx * dx + dy * dy);
			const float distToEdge = std::max(0.0f, distToCenter - foundRadius);

			info.isProximity = true;
			info.radius = foundRadius;
			info.distToCenter = distToCenter;
			info.distToEdge = distToEdge;
			info.isInsideZone = (distToCenter <= foundRadius);
			info.edgeDisplayDist = ComputeEdgeDisplayDistance(distToEdge, a_vanillaDistToPlayerSq, a_vanillaDisplayDist);
			info.quest = foundQuest;
			info.objective = foundObjective;
			return info;
		}

		std::uint8_t UpdateInsideObjectiveAreaState(bool a_anyInsideNow) noexcept
		{
			if (g_isInsideAnyObjectiveArea == a_anyInsideNow) {
				return 0;
			}

			const bool wasInside = g_isInsideAnyObjectiveArea;
			g_isInsideAnyObjectiveArea = a_anyInsideNow;
			return wasInside ? 1 : 2;
		}

		bool IsInsideAnyObjectiveArea() noexcept
		{
			return g_isInsideAnyObjectiveArea;
		}

		void ResetState() noexcept
		{
			g_isInsideAnyObjectiveArea = false;
		}

		void DispatchMarkerTypeToAS3(
			RE::BSGFxDisplayObject*    a_displayObj,
			const ProximityMarkerInfo& a_info)
		{
			if (!a_displayObj) {
				return;
			}

			Scaleform::GFx::Value args[4];
			args[0] = a_info.isProximity;
			args[1] = static_cast<double>(a_info.radius);
			args[2] = static_cast<double>(a_info.edgeDisplayDist);
			args[3] = a_info.isInsideZone;

			if (a_displayObj->HasMember("SetMarkerType")) {
				a_displayObj->Invoke("SetMarkerType", nullptr, args, 4);
				return;
			}

			// HUDCompassMarker wraps QuestCompassMarkers_136 at MarkerIcon_mc.
			Scaleform::GFx::Value markerIcon;
			if (a_displayObj->GetMember("MarkerIcon_mc", &markerIcon) && markerIcon.IsObject() && markerIcon.HasMember("SetMarkerType")) {
				markerIcon.Invoke("SetMarkerType", nullptr, args, 4);
				return;
			}

			// HUDFloatingQuestMarkers::QuestMarker wraps the marker clip at FloatingTargetSubClip.
			Scaleform::GFx::Value floatingSubClip;
			if (a_displayObj->GetMember("FloatingTargetSubClip", &floatingSubClip) && floatingSubClip.IsObject() && floatingSubClip.HasMember("SetMarkerType")) {
				floatingSubClip.Invoke("SetMarkerType", nullptr, args, 4);
			}
		}

		void SetDisplayObjectVisibility(
			RE::BSGFxDisplayObject* a_displayObj,
			bool                    a_visible)
		{
			if (!a_displayObj) {
				return;
			}

			Scaleform::GFx::Value visibleVal(a_visible);
			a_displayObj->SetMember("visible", visibleVal);

			// Restore alpha if a previous build/hook set it to 0; leaving it untouched on hide
			// avoids permanently sticking invisible after exiting a proximity zone.
			if (a_visible) {
				Scaleform::GFx::Value alphaVal(1.0);
				a_displayObj->SetMember("alpha", alphaVal);
			}
		}

		void SetCompassEdgeDistanceText(
			RE::BSGFxDisplayObject* a_displayObj,
			float                   a_edgeDisplayDist)
		{
			if (!a_displayObj) {
				return;
			}

			Scaleform::GFx::Value markerIcon;
			if (!a_displayObj->GetMember("MarkerIcon_mc", &markerIcon) || !markerIcon.IsObject()) {
				return;
			}

			Scaleform::GFx::Value distanceTF;
			if (!markerIcon.GetMember("Distance_tf", &distanceTF) || !distanceTF.IsObject()) {
				return;
			}

			const auto distInt = static_cast<std::uint32_t>(a_edgeDisplayDist);
			char buf[16]{};
			if (distInt > 99) {
				buf[0] = ' ';
				buf[1] = '\0';
			}
			else {
				std::snprintf(buf, sizeof(buf), "%02u", distInt);
			}

			Scaleform::GFx::Value textVal(buf);
			distanceTF.SetMember("text", textVal);
		}

		void DispatchInsideObjectiveAreaToAS3(
			RE::BSGFxShaderFXTarget* a_compassWidget,
			std::uint8_t             a_transition)
		{
			if (!a_compassWidget) {
				REX::INFO("InsideObjectiveArea transition={} skipped: compassWidget is null", a_transition);
				return;
			}

			Scaleform::GFx::Value transitionVal(static_cast<std::uint32_t>(a_transition));

			// Prefer BottomCenterGroup_mc (parent of CompassWidget_mc).
			Scaleform::GFx::Value parentObj;
			if (a_compassWidget->GetMember("parent", &parentObj) && parentObj.IsObject() && parentObj.HasMember("SetInsideObjectiveArea")) {
				REX::INFO("InsideObjectiveArea transition={} -> parent.SetInsideObjectiveArea", a_transition);
				parentObj.Invoke("SetInsideObjectiveArea", nullptr, &transitionVal, 1);
				return;
			}

			const bool hasMember = a_compassWidget->HasMember("SetInsideObjectiveArea");
			REX::INFO("InsideObjectiveArea transition={} parent missing method; widget hasMember={}", a_transition, hasMember);
			if (hasMember) {
				a_compassWidget->Invoke("SetInsideObjectiveArea", nullptr, &transitionVal, 1);
			}
		}
	}
}
