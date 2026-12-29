#pragma once

#include "Shared/SharedDeclarations.h"

namespace Cascadia
{
	namespace ProximityMarkers
	{
		struct ProximityMarkerInfo
		{
			bool                    isProximity = false;
			bool                    isInsideZone = false;
			float                   radius = 0.0f;            // World units
			float                   distToCenter = 0.0f;      // 2D XY world units
			float                   distToEdge = 0.0f;        // 2D XY world units, clamped >= 0
			float                   edgeDisplayDist = 0.0f;   // Same scale as HUDMarkerData::markerDisplayDistance
			const RE::TESQuest*     quest = nullptr;
			const RE::BGSQuestObjective* objective = nullptr;
		};

		// Returns true only when player and target share the same interior cell or same exterior worldspace.
		[[nodiscard]] bool IsInSameCellOrWorldspace(const RE::TESObjectREFR* a_player, const RE::TESObjectREFR* a_target);

		// Returns true if target is a proximity objective (static ExtraRadius marker or active Papyrus MapProximityAreas entry),
		// regardless of cell (used by Pip-Boy map diamond suppression).
		[[nodiscard]] bool IsProximityTarget(const RE::TESObjectREFR* a_targetRef);

		// Resolves whether a quest marker reference is an active same-cell proximity objective.
		// Non-quest markers, load doors, and different-cell targets return isProximity = false.
		[[nodiscard]] ProximityMarkerInfo Resolve(
			const RE::TESObjectREFR* a_targetRef,
			const RE::NiPoint3&      a_markerWorldPos,
			float                    a_vanillaDistToPlayerSq = 0.0f,
			float                    a_vanillaDisplayDist = 0.0f);

		// Tracks global "player is inside at least one same-cell proximity objective area" state.
		// Returns: 0 = unchanged, 1 = true->false (exited area), 2 = false->true (entered area).
		std::uint8_t UpdateInsideObjectiveAreaState(bool a_anyInsideNow) noexcept;

		// Current cached inside-zone status.
		[[nodiscard]] bool IsInsideAnyObjectiveArea() noexcept;

		// Verified 1.10.162 PDB / 1.11.240 machine-code offsets (used by HUD hooks).
		inline constexpr std::uintptr_t kHUDCompassBase_QuestMarkersA_Offset = 0x3B8;
		inline constexpr std::uintptr_t kHUDCompassMarker_Data_Offset = 0x0B8;
		inline constexpr std::uintptr_t kHUDFloatingQuestMarkers_MarkersA_Offset = 0x0F8;
		inline constexpr std::uintptr_t kHUDFloatingQuestMarker_Data_Offset = 0x0B0;

		// Resets tracked state (e.g., on game load / revert).
		void ResetState() noexcept;

		// Scaleform / AS3 dispatch helpers for HUDMenu.
		void DispatchMarkerTypeToAS3(
			RE::BSGFxDisplayObject*     a_displayObj,
			const ProximityMarkerInfo&  a_info);

		void SetDisplayObjectVisibility(
			RE::BSGFxDisplayObject* a_displayObj,
			bool                    a_visible);

		void SetCompassEdgeDistanceText(
			RE::BSGFxDisplayObject* a_displayObj,
			float                   a_edgeDisplayDist);

		// a_transition: 0 = unchanged, 1 = true->false (exited area), 2 = false->true (entered area).
		void DispatchInsideObjectiveAreaToAS3(
			RE::BSGFxShaderFXTarget* a_compassWidget,
			std::uint8_t             a_transition);
	}
}
