#include "KeypadF4.h"
#include "../Shared/SharedDeclarations.h"
#include "../Shared/SharedFunctions.h"
#include <chrono>
#include <RE/B/BSGeometry.h>
#include <RE/B/BSGraphics.h>
#include <RE/B/BSLightingShaderMaterialBase.h>
#include <RE/B/BSLightingShaderProperty.h>
#include <RE/B/BSModelDB.h>
#include <RE/B/BSShaderMaterial.h>
#include <RE/B/BSShaderProperty.h>
#include <RE/B/BSShaderTextureSet.h>
#include <RE/E/ENUM_LOD_MULT.h>
#include <RE/I/Interface3D.h>
#include <RE/I/Inventory3DManager.h>
#include <RE/N/NiAlphaProperty.h>
#include <RE/N/NiNode.h>
#include <RE/N/NiUpdateData.h>
#include <RE/T/ThumbstickEvent.h>
#include <RE/U/UIUtils.h>

namespace Cascadia
{
	namespace Keypad
	{
		std::string currentKeypadTargetPassword;
		std::string currentKeypadUserEnteredPassword;
		RE::TESObjectREFR* currentKeypadREF;
		bool bIsInKeypadMenu;
		static std::array<RE::BSShaderProperty*, kMaxDigits> s_clonedDigitShaders{};
		static double s_closeAtSeconds{ -1.0 };
		static double s_resetTintAtSeconds{ -1.0 };
		static RE::NiAVObject* s_panelNode{ nullptr };
		static RE::BSLightingShaderProperty* s_panelShader{ nullptr };
		static RE::NiPointer<RE::NiTexture> s_panelGreenTex{};
		static RE::NiPointer<RE::NiTexture> s_panelRedTex{};
		static std::string s_lastPressedButtonNode{};
		static float s_lastPressedButtonPeakY{ 0.0f };

		static RE::NiPointer<RE::NiTexture> LoadPanelTexture(const char* a_path)
		{
			RE::NiPointer<RE::NiTexture> outTex{};
			if (auto* texSet = RE::BSShaderTextureSet::CreateObject()) {
				texSet->SetTextureFilename(RE::BSShaderProperty::TextureTypeEnum::kBase, a_path);
				// MSVC reverses overloaded virtuals in the vtable relative to BSTextureSet.h:
				//   +0x150 (slot 0x2A) = 4-arg GetTexture(const void*, TextureTypeEnum, NiPointer<NiTexture>*, bool)
				//   +0x158 (slot 0x2B) = 3-arg GetTexture(TextureTypeEnum, NiPointer<NiTexture>*, bool)
				using GetTexture3_t = void (*)(RE::BSTextureSet*, RE::BSShaderProperty::TextureTypeEnum, RE::NiPointer<RE::NiTexture>*, bool);
				auto** vtbl = *reinterpret_cast<void***>(texSet);
				reinterpret_cast<GetTexture3_t>(vtbl[0x158 / sizeof(void*)])(
					texSet,
					RE::BSShaderProperty::TextureTypeEnum::kBase,
					&outTex,
					true);
			}
			REX::INFO("LoadPanelTexture('{}'): loaded={} name='{}'", a_path, outTex != nullptr, outTex ? outTex->GetName() : "");
			return outTex;
		}

		// Ghidra-verified (1.10.162):
		//  1) Object004:18 in keypad01.nif has corrupted sf2=0xFFFFFFFF -> runtime flags 0xde9d7e96804000c0
		//     (sets kLODLandscape/kLODObjects/kWireframe/kMenuScreen/kPipboyScreen), causing GetRenderPasses
		//     to skip rendering Object004:18 completely.
		//  2) Object004:18 spans Y=[-5.07, -4.02] around DisplayNumbers (Y=-4.26), so it must use smooth
		//     alpha blending (NiAlphaProperty flags=0x00ED -> SRCALPHA/INVSRCALPHA per BSShader::GetAlphaBlendMode
		//     0x142890DB0) so GetRenderPasses (0x1427CD790) skips opaque deferred G-buffer and GetRenderPasses_Forward
		//     (0x1427CE4E0) draws it translucently over the LCD with BSLightingShader::GeometrySetupConstantEmit
		//     (0x14289FB40).
		//  3) GetRenderPasses_Forward overwrites property->alpha from material+0x80 (SetMaterialAlpha, vslot 0x32).
		//  4) Updating emitColor/flags requires lastRenderPassState = 0x7FFFFFFF (BSShaderProperty::InvalidateRenderPasses
		//     0x140646D20) so cached render passes / command buffers rebuild on the next frame.
		static void InitKeypadPanelOverlay(RE::NiAVObject* a_root3D)
		{
			if (!a_root3D) {
				return;
			}
			auto* panelNode = a_root3D->GetObjectByName(RE::BSFixedString("Object004:18"));
			if (!panelNode) {
				return;
			}
			auto* geom = panelNode->IsGeometry();
			if (!geom) {
				return;
			}
			RE::BSLightingShaderProperty* lsp = nullptr;
			for (const auto& prop : geom->properties) {
				if (prop && prop->Type() == 1) {
					lsp = static_cast<RE::BSLightingShaderProperty*>(prop.get());
					break;
				}
			}
			if (!lsp) {
				return;
			}
			if (s_panelShader == lsp && s_panelNode == panelNode) {
				return;
			}

			s_panelNode = panelNode;
			s_panelShader = lsp;

			// Replace corrupted sf2=0xFFFFFFFF flags with clean forward-translucent flags:
			// kZBufferTest (bit 31) + kOwnEmit (bit 22, preserves MemoryManager ownership of emitColor).
			// Intentionally omit kZBufferWrite so the glass overlay never occludes digits.
			using Flag = RE::BSShaderProperty::EShaderPropertyFlag;
			lsp->flags = REX::TEnumSet<Flag, std::uint64_t>{ Flag::kZBufferTest, Flag::kOwnEmit };

			// Attach smooth alpha-blend NiAlphaProperty (0x00ED = blend ON, SrcAlpha=6, InvSrcAlpha=7, alphaTest OFF)
			// so GetRenderPasses skips deferred G-buffer and routes through BSLightingShader forward pass.
			RE::NiAlphaProperty* alphaProp = nullptr;
			if (geom->properties[0] && geom->properties[0]->Type() == 0) {
				alphaProp = static_cast<RE::NiAlphaProperty*>(geom->properties[0].get());
			} else {
				alphaProp = new RE::NiAlphaProperty();
				geom->properties[0].reset(alphaProp);
			}
			alphaProp->flags.flags = 0x00ED;
			alphaProp->alphaTestRef = 0;

			// Clone shared DisplayPanel01 material once and set material alpha (offset +0x80 via virtual SetMaterialAlpha).
			if (lsp->material) {
				if (auto* clonedMat = lsp->material->Create()) {
					clonedMat->CopyMembers(lsp->material);
					lsp->SetMaterial(clonedMat, true);
				}
			}

			// DisplayPanel01.BGEM has zero texture strings, so load our solid green/red DDS overlays via
			// BSShaderTextureSet::GetTexture (1.10.162 @ 0x1427BD2F0) and swap mat->diffuseTexture directly.
			if (!s_panelGreenTex) {
				s_panelGreenTex = LoadPanelTexture("Textures\\SetDressing\\KeyPad\\DisplayPanel_Green.dds");
			}
			if (!s_panelRedTex) {
				s_panelRedTex = LoadPanelTexture("Textures\\SetDressing\\KeyPad\\DisplayPanel_Red.dds");
			}
			if (auto* mat = static_cast<RE::BSLightingShaderMaterialBase*>(lsp->material)) {
				if (auto* gfxState = RE::BSGraphics::State::GetSingleton()) {
					if (!mat->normalTexture) {
						mat->normalTexture = gfxState->defaultTextureNormalMap;
					}
					if (s_panelGreenTex) {
						mat->diffuseTexture = s_panelGreenTex;
					} else {
						mat->diffuseTexture = gfxState->defaultTextureBlack;
					}
				}
				mat->specularColorScale = 0.0f;
			}

			lsp->SetMaterialAlpha(0.55f);
			lsp->alpha = 0.55f;
			lsp->lastRenderPassState = 0x7FFFFFFF;

			// Keep culled during idle so KeyPad:0's default olive-grey LCD background shows cleanly.
			panelNode->SetAppCulled(true);
		}

		static void SetKeypadPanelTint(RE::NiAVObject* a_root3D, bool a_isGreen)
		{
			InitKeypadPanelOverlay(a_root3D);
			if (!s_panelNode || !s_panelShader) {
				return;
			}

			auto& targetTex = a_isGreen ? s_panelGreenTex : s_panelRedTex;
			if (auto* mat = static_cast<RE::BSLightingShaderMaterialBase*>(s_panelShader->material)) {
				if (targetTex) {
					mat->diffuseTexture = targetTex;
				}
				mat->specularColorScale = 0.0f;
			}
			s_panelShader->SetMaterialAlpha(0.55f);
			s_panelShader->alpha = 0.55f;
			s_panelShader->lastRenderPassState = 0x7FFFFFFF;
			s_panelNode->SetAppCulled(false);

			REX::INFO(
				"SetKeypadPanelTint: green={} hasTex={} flags={:#x} culled={}",
				a_isGreen,
				targetTex != nullptr,
				s_panelShader->flags.underlying(),
				s_panelNode->GetAppCulled());
		}

		static void ClearKeypadPanelTint()
		{
			if (s_panelNode) {
				s_panelNode->SetAppCulled(true);
			}
			s_resetTintAtSeconds = -1.0;
		}


		bool ForceKeypadOpen(RE::TESObjectREFR* keypadObjectREF) {
			if (keypadObjectREF == nullptr)
				return false;

			RE::GameVM::GetSingleton()->GetVM()->DispatchStaticCall("CAS:CAS_Global", "KeypadSuccess", nullptr, keypadObjectREF);

			return true;
		}

		RE::Inventory3DManager* GetKeypad3DManager()
		{
			static RE::Inventory3DManager* s_mgr = nullptr;
			if (!s_mgr) {
				alignas(alignof(RE::Inventory3DManager)) static std::byte s_storage[sizeof(RE::Inventory3DManager)]{};
				using ctor_t = RE::Inventory3DManager* (*)(RE::Inventory3DManager*);
				static REL::Relocation<ctor_t> ctor{ RE::ID::Inventory3DManager::Ctor };
				s_mgr = ctor(reinterpret_cast<RE::Inventory3DManager*>(s_storage));
			}
			return s_mgr;
		}

		namespace Papyrus {
			bool RegisterPapyrusFunctions(RE::BSScript::IVirtualMachine* vm) {
				vm->BindNativeMethod("CAS:CAS_Global", "CloseKeypadMenu", CloseKeypadMenu);
				vm->BindNativeMethod("CAS:CAS_Global", "OpenKeypadMenu", OpenKeypadMenu);

				return true;
			}

			bool CloseKeypadMenu(std::monostate)
			{
				// Close
				currentKeypadREF = nullptr;
				currentKeypadTargetPassword.clear();
				currentKeypadUserEnteredPassword.clear();

				RE::UIMessageQueue* uiMessageQueue = RE::UIMessageQueue::GetSingleton();
				if (RE::UI* ui = RE::UI::GetSingleton())
				{
					if (ui->menuMap.contains("CASCKeypadMenu"))
					{
						uiMessageQueue->AddMessage("CASCKeypadMenu", RE::UI_MESSAGE_TYPE::kHide);
						bIsInKeypadMenu = false;
						return true;
					}
				}

				return false;
			}
			bool OpenKeypadMenu(std::monostate, RE::TESObjectREFR* KeypadObjectREF, RE::BSFixedString keypadPassword)
			{
				if (KeypadObjectREF == nullptr) {
					REX::CRITICAL("Keypad object was null");
					return false;
				}

				currentKeypadUserEnteredPassword.clear();
				s_closeAtSeconds = -1.0;
				currentKeypadTargetPassword = keypadPassword.data();
				if (currentKeypadTargetPassword.empty()) {
					REX::CRITICAL("Password given for keypad was empty");
					return false;
				}

				currentKeypadREF = KeypadObjectREF;

				RE::UIMessageQueue* uiMessageQueue = RE::UIMessageQueue::GetSingleton();
				if (RE::UI* ui = RE::UI::GetSingleton())
				{
					if (ui->menuMap.contains("CASCKeypadMenu"))
					{
						uiMessageQueue->AddMessage("CASCKeypadMenu", RE::UI_MESSAGE_TYPE::kShow);
						bIsInKeypadMenu = true;
						REX::INFO("Opening keypad menu...");
						return true;
					}
				}


				REX::CRITICAL("Keypad - Unknown error happened upon opening...");
				return false;
			}
		}

		CASC_KeypadMenu::CASC_KeypadMenu()
		{
			menuFlags.set(
				RE::UI_MENU_FLAGS::kPausesGame,
				RE::UI_MENU_FLAGS::kUsesCursor,
				RE::UI_MENU_FLAGS::kTopmostRenderedMenu,
				RE::UI_MENU_FLAGS::kUpdateUsesCursor,
				RE::UI_MENU_FLAGS::kUsesBlurredBackground,
				RE::UI_MENU_FLAGS::kRequiresUpdate
			);

			menuHUDMode = "SpecialMode";
			depthPriority = RE::UI_DEPTH_PRIORITY::kTerminal;
			const auto ScaleformManager = RE::BSScaleformManager::GetSingleton();

			[[maybe_unused]] const auto LoadMovieSuccess =
				ScaleformManager->LoadMovieEx(*this, "Interface/CAS_Keypad.swf"sv, "root", Scaleform::GFx::Movie::ScaleModeType::kExactFit);
			assert(LoadMovieSuccess);

			Scaleform::GFx::ASMovieRootBase* movieRoot = uiMovie.get()->asMovieRoot.get();
			Scaleform::GFx::Value bgsCodeObj;
			movieRoot->GetVariable(&bgsCodeObj, "root.Menu_mc.BGSCodeObj");

			filterHolder = std::make_unique<RE::BSGFxShaderFXTarget>(*uiMovie, "root.Menu_mc");
			if (filterHolder)
			{
				filterHolder->CreateAndSetFiltersToHUD(RE::HUDColorTypes::kGameplayHUDColor);
				shaderFXObjects.push_back(filterHolder.get());
			}

			Shared::RegisterFunction<OnNumberPressed>(&bgsCodeObj, uiMovie.get()->asMovieRoot, "NumberPressed");
			Shared::RegisterFunction<OnBackPressed>(&bgsCodeObj, uiMovie.get()->asMovieRoot, "BackPressed");
			Shared::RegisterFunction<OnClearPressed>(&bgsCodeObj, uiMovie.get()->asMovieRoot, "ClearPressed");
			Shared::RegisterFunction<Debug_ActionScript>(&bgsCodeObj, uiMovie.get()->asMovieRoot, "DebugPrint");
			//Shared::RegisterFunction<RepairMenu_RepairItemPipboy>(&bgsCodeObj, uiMovie.get()->asMovieRoot, "RepairItemPipboy");
			//Shared::RegisterFunction<Scaleform_PlayUISound>(&bgsCodeObj, uiMovie.get()->asMovieRoot, "PlayUISound");
			//Shared::RegisterFunction<RepairMenu_CloseMenu>(&bgsCodeObj, uiMovie.get()->asMovieRoot, "CloseMenu");

			movieRoot->Invoke("root.Menu_mc.onCodeObjCreate", nullptr, nullptr, 0);

			// Select aspect-ratio frame on Menu_mc (AS3 gotoAndStop is 1-based: 1=16:9, 2=16:10, 3=21:9).
			std::uint32_t resFrame = 1;
			if (auto* gfxState = RE::BSGraphics::State::GetSingleton(); gfxState && gfxState->screenHeight > 0) {
				const float aspect = static_cast<float>(gfxState->screenWidth) / static_cast<float>(gfxState->screenHeight);
				if (aspect < 1.69f) {
					resFrame = 2; // 16:10
				} else if (aspect > 2.05f) {
					resFrame = 3; // 21:9
				}
			}
			Scaleform::GFx::Value resArg{ resFrame };
			movieRoot->Invoke("root.Menu_mc.ResolutionUpdate", nullptr, &resArg, 1);

			// Align each SelectorRC_mc clip inside KeyRects_mc (1920x1080 FLA stage space) to the
			// uniform 3D button grid on keypad01.nif. Overrides uneven spacing (row 3 +8.2px) and
			// square box height inherited from FO76's KeypadMenu.swf.
			Scaleform::GFx::Value keyRects;
			if (movieRoot->GetVariable(&keyRects, "root.Menu_mc.KeyRects_mc") && keyRects.IsObject()) {
				constexpr double kBoxLocalMin = -2.65;
				constexpr double kBoxLocalSize = 143.85;
				constexpr double kPad = 2.0;

				constexpr double kGridStartX = 4.05;
				constexpr double kGridPitchX = 147.00;
				constexpr double kBtnWidth = 138.00;

				constexpr double kGridStartY = 11.35;
				constexpr double kGridPitchY = 133.50;
				constexpr double kBtnHeight = 126.00;

				const double scaleX = (kBtnWidth + 2.0 * kPad) / kBoxLocalSize;
				const double scaleY = (kBtnHeight + 2.0 * kPad) / kBoxLocalSize;

				for (std::int32_t r = 0; r < kGridRows; ++r) {
					for (std::int32_t c = 0; c < kGridCols; ++c) {
						char clipName[32]{};
						std::snprintf(clipName, sizeof(clipName), "Selector%d%d_mc", r, c);
						Scaleform::GFx::Value clip;
						if (keyRects.GetMember(clipName, &clip) && clip.IsObject()) {
							const double targetX0 = kGridStartX + c * kGridPitchX - kPad;
							const double targetY0 = kGridStartY + r * kGridPitchY - kPad;
							clip.SetMember("scaleX", Scaleform::GFx::Value(scaleX));
							clip.SetMember("scaleY", Scaleform::GFx::Value(scaleY));
							clip.SetMember("x", Scaleform::GFx::Value(targetX0 - kBoxLocalMin * scaleX));
							clip.SetMember("y", Scaleform::GFx::Value(targetY0 - kBoxLocalMin * scaleY));
						}
					}
				}
			}

			ApplySelectionToSWF();

			// Mirror WorkbenchMenuBase::UpdateMenu (1.10.162 @ 0x140BEBE90) verbatim:
			// Inventory3DManager renders into Interface3D::Renderer's offscreen buffer, and
			// Interface/GunModMenu/ModMenuRenderMesh.nif is the screen-attached quad that composites
			// Offscreen_Set3D onto the main screen at UI_DEPTH_PRIORITY::kStandard3DModel (below kTerminal).
			if (auto* inv3D = GetKeypad3DManager()) {
				inv3D->Begin3D();

				RE::BSModelDB::DBTraits::ArgsType args{};
				args.lodFadeMult = RE::ENUM_LOD_MULT::kNone;
				args.loadLevel = 0;
				args.prepareAfterLoad = 1;
				args.faceGenModel = 0;
				args.useErrorMarker = 1;
				args.performProcess = 1;
				args.createFadeNode = 1;
				args.loadTextures = 1;

				const auto err = RE::BSModelDB::Demand("Interface/GunModMenu/ModMenuRenderMesh.nif", &renderMesh, args);
				if (!renderMesh) {
					REX::CRITICAL("Keypad ModMenuRenderMesh.nif Demand failed (err={}).", static_cast<std::int32_t>(err));
				} else {
					savedRenderMeshTranslate = renderMesh->local.translate;
					renderMesh->local.translate = RE::NiPoint3{ 0.0f, 375.0f, 0.0f };
					RE::NiUpdateData updateData{};
					renderMesh->Update(updateData);

					const bool hasQuadGeom = (renderMesh->GetObjectByName(RE::BSFixedString("ModMenuRenderMesh:0")) != nullptr);
					REX::INFO(
						"Keypad ModMenuRenderMesh loaded (hasQuad={}, scale={:.3f}, boundR={:.2f}, culled={}).",
						hasQuadGeom,
						renderMesh->local.scale,
						renderMesh->worldBound.fRadius,
						renderMesh->GetAppCulled());
				}

				const RE::BSFixedString rendererName("CASCKeypad3D");
				auto* renderer = RE::Interface3D::Renderer::GetByName(rendererName);
				if (!renderer) {
					renderer = RE::Interface3D::Renderer::Create(rendererName, RE::UI_DEPTH_PRIORITY::kStandard3DModel, 0.0f, false);
				}

				if (renderer && renderMesh) {
					renderer->MainScreen_SetBackgroundMode(RE::Interface3D::BackgroundMode::kLive);
					renderer->MainScreen_SetScreenAttached3D(renderMesh.get());
					renderer->MainScreen_RegisterGeometryRequiringFullViewport(renderMesh.get());
					renderer->Offscreen_SetRenderTargetSize(RE::Interface3D::OffscreenMenuSize::kFullFrame);
					renderer->Offscreen_SetDisplayMode(RE::Interface3D::ScreenMode::kScreenAttached, "ModMenuRenderMesh:0", nullptr);
					renderer->useFullPremultAlpha = true;
					renderer->Offscreen_SetPostEffect(RE::Interface3D::PostEffect::kNone);
					renderer->Offscreen_SetDirectionalLight(0.0f, 15.0f, RE::NiColor{ 1.0f, 1.0f, 1.0f }, 1.2f);

					// Exact camera math from SetupCamera (0x140AE9B20) & UpdateModelTransform (0x14128CF00):
					//   Camera at (0,0,0) looking +Y, fDefaultFOV=80, m_fTop=tan(80*0.15 deg)=0.21256, near=15, far=15000.
					//   With useBoundForScale=true: dist = boundR (107.38) * ModelPosition.z * fInventory3DBoundRadiusMult (0.01).
					//   ModelPosition.z = 430.0f -> dist ~= 462 units -> keypad half-height 86.44 fills ~88% of screen height.
					inv3D->str3DRendererName = rendererName;
					inv3D->useBoundForScale = true;
					inv3D->centerOnBoundCenter = true;
					inv3D->SetModelScreenPosition(RE::NiPoint3{ 0.5f, 0.5f, 430.0f }, true);
					inv3D->EnableRendering(RE::BSFixedString("CASCKeypadMenu"));
					renderer->Enable(false);
					++inv3D->disableInputUserCount;

					if (auto* dataHandler = RE::TESDataHandler::GetSingleton()) {
						if (auto* keypadFurn = dataHandler->LookupForm<RE::TESFurniture>(0x0800, CURRENT_ESP)) {
							inv3D->LoadInventoryItem(keypadFurn, nullptr, 0);
							REX::INFO("Keypad Inventory3DManager queued furniture model load from '{}' (0x0800, renderer='CASCKeypad3D').", CURRENT_ESP);
						} else {
							REX::CRITICAL("Keypad Inventory3DManager: failed to look up TESFurniture 0x0800 in '{}'.", CURRENT_ESP);
						}
					} else {
						REX::CRITICAL("Keypad Inventory3DManager: TESDataHandler was null.");
					}
				} else {
					REX::CRITICAL("Keypad renderer setup failed (renderer={}, renderMesh={}).", renderer != nullptr, renderMesh.get() != nullptr);
				}
			}
		}

		CASC_KeypadMenu::~CASC_KeypadMenu()
		{
			ClearKeypadPanelTint();
			s_panelNode = nullptr;
			s_panelShader = nullptr;
			s_lastPressedButtonNode.clear();
			s_lastPressedButtonPeakY = 0.0f;
			if (auto* inv3D = GetKeypad3DManager()) {
				if (inv3D->disableInputUserCount > 0) {
					--inv3D->disableInputUserCount;
				}
				inv3D->ClearModel();
				inv3D->DisableRendering(RE::BSFixedString("CASCKeypadMenu"));
				inv3D->End3D();
				if (auto* renderer = RE::Interface3D::Renderer::GetByName(inv3D->str3DRendererName)) {
					renderer->Disable();
					renderer->MainScreen_SetScreenAttached3D(nullptr);
					renderer->MainScreen_RegisterGeometryRequiringFullViewport(nullptr);
					renderer->Offscreen_SetDisplayMode(RE::Interface3D::ScreenMode::kNone, nullptr, nullptr);
				}
			}
			if (renderMesh) {
				renderMesh->local.translate = savedRenderMeshTranslate;
				RE::NiUpdateData updateData{};
				renderMesh->Update(updateData);
			}
			renderMesh.reset();
			s_clonedDigitShaders.fill(nullptr);
			s_closeAtSeconds = -1.0;
		}

		RE::UI_MESSAGE_RESULTS CASC_KeypadMenu::ProcessMessage(RE::UIMessage& a_message)
		{
			return RE::GameMenuBase::ProcessMessage(a_message);
		}

		void CASC_KeypadMenu::PreDisplay()
		{
			if (s_closeAtSeconds > 0.0 || s_resetTintAtSeconds > 0.0) {
				const double nowSec = std::chrono::duration<double>(
					std::chrono::steady_clock::now().time_since_epoch()).count();
				if (s_resetTintAtSeconds > 0.0 && nowSec >= s_resetTintAtSeconds) {
					ClearKeypadPanelTint();
				}
				if (s_closeAtSeconds > 0.0 && nowSec >= s_closeAtSeconds) {
					s_closeAtSeconds = -1.0;
					Papyrus::CloseKeypadMenu(std::monostate{});
					return;
				}
			}

			if (auto* inv3D = GetKeypad3DManager(); inv3D && RE::Interface3D::Renderer::GetByName(inv3D->str3DRendererName)) {
				inv3D->Display();
				if (inv3D->GetModelAvailable()) {
					if (!modelInitialized) {
						modelInitialized = true;
						if (auto* root3D = GetActiveKeypad3DRoot()) {
							InitKeypadPanelOverlay(root3D);
							UpdateKeypadDigitDisplay(root3D, currentKeypadUserEnteredPassword);
							PlayAnimationOnKeypad(root3D, "ButtonIdle", true, 0.0f);
						}
					}
					// Inventory3DManager::Display() (0x14128A520) hardcodes NiUpdateData::flags = 0,
					// which skips NiNode::UpdateDownwardPass's (flags & 1) controller loop.
					// Calling root3D->Update(flags=1) walks root3D->controllers (NiControllerManager
					// followed by NiMultiTargetTransformController) and updates world transforms.
					if (auto* root3D = GetActiveKeypad3DRoot()) {
						const double nowSec = std::chrono::duration<double>(
							std::chrono::steady_clock::now().time_since_epoch()).count();
						if (animStartSeconds < 0.0) {
							animStartSeconds = nowSec;
						}
						RE::NiUpdateData animUpdate{};
						animUpdate.time = static_cast<float>(nowSec - animStartSeconds);
						animUpdate.flags = 1;
						root3D->Update(animUpdate);

						if (!s_lastPressedButtonNode.empty()) {
							if (auto* btnNode = root3D->GetObjectByName(RE::BSFixedString(s_lastPressedButtonNode))) {
								if (btnNode->local.translate.y > s_lastPressedButtonPeakY + 0.5f) {
									s_lastPressedButtonPeakY = btnNode->local.translate.y;
									REX::INFO(
										"Keypad anim verify: '{}' local.y={:.3f} world.y={:.3f}",
										s_lastPressedButtonNode,
										btnNode->local.translate.y,
										btnNode->world.translate.y);
								}
							}
						}
					}
					if (debugFrameCount == 0 || debugFrameCount == 30) {
						if (auto* root3D = GetActiveKeypad3DRoot()) {
							auto* r = RE::Interface3D::Renderer::GetByName(inv3D->str3DRendererName);
							REX::INFO(
								"Keypad [f{}] root='{}' local=({:.2f},{:.2f},{:.2f}) s={:.3f} world=({:.2f},{:.2f},{:.2f}) ws={:.3f} boundR={:.2f} culled={} | quad=({:.1f},{:.1f},{:.1f}) qs={:.2f} qculled={} | r en={} off={} sm={} d={} pf={}",
								debugFrameCount,
								root3D->name.c_str(),
								root3D->local.translate.x,
								root3D->local.translate.y,
								root3D->local.translate.z,
								root3D->local.scale,
								root3D->world.translate.x,
								root3D->world.translate.y,
								root3D->world.translate.z,
								root3D->world.scale,
								root3D->worldBound.fRadius,
								root3D->GetAppCulled(),
								renderMesh ? renderMesh->world.translate.x : 0.0f,
								renderMesh ? renderMesh->world.translate.y : 0.0f,
								renderMesh ? renderMesh->world.translate.z : 0.0f,
								renderMesh ? renderMesh->world.scale : 0.0f,
								renderMesh ? renderMesh->GetAppCulled() : true,
								r ? r->enabled : false,
								r ? r->offscreen3DEnabled : false,
								r ? static_cast<std::int32_t>(r->screenmode.get()) : -1,
								r ? static_cast<std::int32_t>(r->depth.get()) : -1,
								r ? static_cast<std::int32_t>(r->postfx.get()) : -1);
						}
					}
					++debugFrameCount;
				}
			}
		}

		void CASC_KeypadMenu::ApplySelectionToSWF() const
		{
			if (!uiMovie || !uiMovie->asMovieRoot) {
				return;
			}
			Scaleform::GFx::Value args[2];
			args[0] = static_cast<std::int32_t>(selectedRow);
			args[1] = static_cast<std::int32_t>(selectedCol);
			uiMovie->asMovieRoot->Invoke("root.Menu_mc.setSelection", nullptr, args, 2);
		}

		void CASC_KeypadMenu::MoveSelection(std::int32_t a_dRow, std::int32_t a_dCol)
		{
			selectedRow = (selectedRow + a_dRow + kGridRows) % kGridRows;
			selectedCol = (selectedCol + a_dCol + kGridCols) % kGridCols;
			ApplySelectionToSWF();
		}

		void CASC_KeypadMenu::PressCurrentSelection() const
		{
			if (selectedRow < 0 || selectedRow >= kGridRows || selectedCol < 0 || selectedCol >= kGridCols) {
				return;
			}
			const auto key = kKeypadGrid[selectedRow][selectedCol];
			if (key == -1) {
				HandleKeypadClearPress();
			} else if (key == -2) {
				HandleKeypadBackPress();
			} else {
				HandleKeypadDigitPress(static_cast<std::uint32_t>(key));
			}
		}

		void CASC_KeypadMenu::OnThumbstickEvent(const RE::ThumbstickEvent* a_event)
		{
			if (!a_event || a_event->idCode != RE::ThumbstickEvent::THUMBSTICK_ID::kLeft) {
				return;
			}
			if (a_event->currDir == a_event->prevDir || a_event->currDir == RE::DIRECTION_VAL::kNone) {
				return;
			}
			switch (a_event->currDir) {
			case RE::DIRECTION_VAL::kUp:
				MoveSelection(-1, 0);
				break;
			case RE::DIRECTION_VAL::kDown:
				MoveSelection(1, 0);
				break;
			case RE::DIRECTION_VAL::kLeft:
				MoveSelection(0, -1);
				break;
			case RE::DIRECTION_VAL::kRight:
				MoveSelection(0, 1);
				break;
			default:
				break;
			}
		}

		void CASC_KeypadMenu::AdvanceMovie(float a_timeDelta, std::uint64_t a_time)
		{
			RE::GameMenuBase::AdvanceMovie(a_timeDelta, a_time);
		}

		void RegisterMenu()
		{
			if (RE::UI* ui = RE::UI::GetSingleton())
			{
				if (!ui->menuMap.contains("CASCKeypadMenu"))
				{
					ui->RegisterMenu("CASCKeypadMenu", CASC_KeypadMenu::Create);
					REX::DEBUG("Registered 'CASCKeypadMenu'.");
				}
			}
		}


		void SyncExamineMenuModelProperties()
		{
		
		}

		RE::NiAVObject* GetActiveKeypad3DRoot()
		{
			// Option 1: grab loaded model matching exact 1.11.240.0 GetModelScale (0x105D460) layout:
			//   dataPtr = *(const std::byte* const*)(inv3D + 0x30)
			//   count   = *(const std::uint32_t*)(inv3D + 0x40)
			//   model   = *(RE::NiAVObject* const*)(dataPtr + (count - 1) * 0xA0 + 0x10)
			if (auto* inv3D = GetKeypad3DManager(); inv3D && inv3D->GetModelAvailable()) {
				const auto* mgrBytes = reinterpret_cast<const std::byte*>(inv3D);
				const auto* dataPtr = *reinterpret_cast<const std::byte* const*>(mgrBytes + 0x30);
				const auto  count = *reinterpret_cast<const std::uint32_t*>(mgrBytes + 0x40);
				if (dataPtr && count > 0 && count < 64) {
					const auto* lastEntry = dataPtr + (static_cast<std::size_t>(count - 1) * 0xA0);
					if (auto* model = *reinterpret_cast<RE::NiAVObject* const*>(lastEntry + 0x10)) {
						return model;
					}
				}
			}

			if (auto* ui = RE::UI::GetSingleton()) {
				if (auto examineMenu = ui->GetMenu<RE::ExamineMenu>()) {
					if (auto* root = examineMenu->GetCurrent3D()) {
						return root;
					}
				}
			}

			if (currentKeypadREF) {
				return currentKeypadREF->Get3D();
			}

			return nullptr;
		}

		RE::NiAVObject* GetKeypadDigitNode(RE::NiAVObject* a_root3D, std::size_t a_slotIndex)
		{
			if (!a_root3D || a_slotIndex >= kMaxDigits) {
				return nullptr;
			}

			return a_root3D->GetObjectByName(RE::BSFixedString(kDigitNodeNames[a_slotIndex]));
		}

		void UpdateKeypadDigitDisplay(RE::NiAVObject* a_root3D, std::string_view a_enteredDigits)
		{
			if (!a_root3D) {
				return;
			}

			for (std::size_t i = 0; i < kMaxDigits; ++i) {
				auto* digitNode = GetKeypadDigitNode(a_root3D, i);
				if (!digitNode) {
					continue;
				}

				if (i >= a_enteredDigits.size()) {
					digitNode->SetAppCulled(true);
					continue;
				}

				const char ch = a_enteredDigits[i];
				if (ch < '0' || ch > '9') {
					digitNode->SetAppCulled(true);
					continue;
				}

				digitNode->SetAppCulled(false);

				auto* geom = digitNode->IsGeometry();
				if (!geom) {
					continue;
				}

				RE::BSShaderProperty* shaderProp = nullptr;
				for (const auto& prop : geom->properties) {
					if (prop && prop->Type() == 1) {  // 0 = NiAlphaProperty, 1 = NiShadeProperty (BSShaderProperty)
						shaderProp = static_cast<RE::BSShaderProperty*>(prop.get());
						break;
					}
				}
				if (!shaderProp || !shaderProp->material) {
					continue;
				}

				const RE::NiPoint2 targetUV = kDigitUVOffsets[static_cast<std::size_t>(ch - '0')];

				// Clone the shared DisplayNumbers01.BGEM material ONCE per slot so each digit
				// owns a unique BSShaderMaterial instance. SetMaterial() internally calls
				// ReceiveValuesFromRootMaterial() which resets texCoordOffset[0] to (0, 0),
				// so texCoordOffset[0] MUST be assigned AFTER SetMaterial() returns.
				if (s_clonedDigitShaders[i] != shaderProp) {
					if (auto* clonedMat = shaderProp->material->Create()) {
						clonedMat->CopyMembers(shaderProp->material);
						shaderProp->SetMaterial(clonedMat, true);
					}
					s_clonedDigitShaders[i] = shaderProp;
				}

				// Set BOTH texCoordOffset[0] and texCoordOffset[1] because BSShaderMaterial is
				// double-buffered (Inventory3DManager::Display toggles uiTextureTransformFlipMode 0/1).
				if (shaderProp->material->texCoordOffset[0].x != targetUV.x ||
					shaderProp->material->texCoordOffset[0].y != targetUV.y ||
					shaderProp->material->texCoordOffset[1].x != targetUV.x ||
					shaderProp->material->texCoordOffset[1].y != targetUV.y) {
					shaderProp->material->texCoordOffset[0] = targetUV;
					shaderProp->material->texCoordOffset[1] = targetUV;
					shaderProp->flags.set(RE::BSShaderProperty::EShaderPropertyFlag::kTransformChanged);
				}
			}
		}

		bool PlayAnimationOnKeypad(RE::NiAVObject* a_root3D, std::string_view a_animationName, bool a_startOver, float a_easeInTime)
		{
			if (!a_root3D || a_animationName.empty()) {
				return false;
			}

			auto* niControllerManager = RE::NiControllerManager::GetNiControllerManager(a_root3D);
			if (!niControllerManager) {
				REX::CRITICAL("NiControllerManager was null during 'PlayAnimationOnKeypad' for '{}'.", a_animationName);
				return false;
			}

			auto* sequence = niControllerManager->GetSequenceByName(RE::BSFixedString(a_animationName));
			if (!sequence) {
				REX::CRITICAL("The loaded 3D object did NOT have animation '{}' for keypad.", a_animationName);
				return false;
			}

			// Match GameScript::mem_ObjectReference_PlayGamebryoAnimation (1.10.162 @ 0x14140BD60):
			// deactivate all sequences via vtable +0x140 before activating target sequence.
			// Include target sequence itself when a_startOver=true so CLAMPed button sequences
			// (e.g. pressing '5' twice in a row) deactivate and replay cleanly from t=0.
			for (std::uint16_t i = 0; i < niControllerManager->GetSequenceCount(); ++i) {
				auto* otherSeq = niControllerManager->GetSequenceAt(i);
				if (otherSeq && (a_startOver || otherSeq != sequence)) {
					using Deactivate_t = bool (*)(RE::NiControllerSequence*, float, bool);
					auto** vtbl = *reinterpret_cast<void***>(otherSeq);
					reinterpret_cast<Deactivate_t>(vtbl[0x140 / sizeof(void*)])(otherSeq, 0.0f, false);
				}
			}

			// NiControllerManager::ActivateSequence is a 1-line wrapper around NiControllerSequence::Activate (REL::ID 2271861).
			const bool activated = sequence->Activate(0, a_startOver, 1.0f, a_easeInTime, nullptr, false);
			niControllerManager->flags.flags |= 0x8u;

			if (a_animationName.starts_with("Button") && a_animationName != "ButtonIdle") {
				if (a_animationName == "ButtonClear") {
					s_lastPressedButtonNode = "ButtonClear01";
				} else if (a_animationName == "ButtonBack") {
					s_lastPressedButtonNode = "ButtonBack01";
				} else if (a_animationName.size() == 7) {
					s_lastPressedButtonNode = std::string("Button0") + a_animationName[6];
				}
				s_lastPressedButtonPeakY = 0.0f;
			}

			REX::INFO(
				"PlayAnimationOnKeypad('{}'): activated={} mgrFlags={:#x} lastTime={:.3f} rootFlags={:#x}",
				a_animationName,
				activated,
				niControllerManager->flags.flags,
				niControllerManager->lastTime,
				a_root3D->flags.flags);

			if (currentKeypadREF) {
				currentKeypadREF->AddChange(0x10000000);
			}

			return activated;
		}

		bool PlayAnimationOnKeypad(const std::string& a_animationName, bool a_startOver, float a_easeInTime)
		{
			return PlayAnimationOnKeypad(GetActiveKeypad3DRoot(), a_animationName, a_startOver, a_easeInTime);
		}

		bool CheckKeypadPassword(RE::NiAVObject* a_root3D)
		{
			const bool match = !currentKeypadTargetPassword.empty() &&
				currentKeypadUserEnteredPassword == currentKeypadTargetPassword;

			if (match) {
				REX::DEBUG("Keypad password MATCHED.");
				if (SoundCorrectPassword && SoundCorrectPassword[0] != '\0') {
					RE::UIUtils::PlayMenuSound(SoundCorrectPassword);
				}
				PlayAnimationOnKeypad(a_root3D, "DisplayGreen", true, 0.0f);
				SetKeypadPanelTint(a_root3D, true);
				s_resetTintAtSeconds = -1.0;
				ForceKeypadOpen(currentKeypadREF);
				const double nowSec = std::chrono::duration<double>(
					std::chrono::steady_clock::now().time_since_epoch()).count();
				s_closeAtSeconds = nowSec + 1.0;
			} else {
				REX::DEBUG("Keypad password MISMATCH ('{}').", currentKeypadUserEnteredPassword);
				if (SoundWrongPassword && SoundWrongPassword[0] != '\0') {
					RE::UIUtils::PlayMenuSound(SoundWrongPassword);
				}
				PlayAnimationOnKeypad(a_root3D, "DisplayRed", true, 0.0f);
				SetKeypadPanelTint(a_root3D, false);
				const double nowSec = std::chrono::duration<double>(
					std::chrono::steady_clock::now().time_since_epoch()).count();
				s_resetTintAtSeconds = nowSec + 0.6;
				currentKeypadUserEnteredPassword.clear();
				UpdateKeypadDigitDisplay(a_root3D, currentKeypadUserEnteredPassword);
			}

			return match;
		}

		void ResetKeypadState(RE::NiAVObject* a_root3D)
		{
			currentKeypadUserEnteredPassword.clear();
			UpdateKeypadDigitDisplay(a_root3D, currentKeypadUserEnteredPassword);
		}

		void HandleKeypadDigitPress(std::uint32_t a_digit)
		{
			if (a_digit > 9) {
				return;
			}

			REX::DEBUG("Number Pressed: {}", a_digit);

			auto* root3D = GetActiveKeypad3DRoot();
			if (SoundKeyPress && SoundKeyPress[0] != '\0') {
				RE::UIUtils::PlayMenuSound(SoundKeyPress);
			}
			PlayAnimationOnKeypad(root3D, std::format("Button{}", a_digit), true, 0.0f);

			if (currentKeypadUserEnteredPassword.length() < kMaxDigits) {
				currentKeypadUserEnteredPassword += std::to_string(a_digit);
				UpdateKeypadDigitDisplay(root3D, currentKeypadUserEnteredPassword);
			}

			if (!currentKeypadTargetPassword.empty() &&
				currentKeypadUserEnteredPassword.length() >= currentKeypadTargetPassword.length()) {
				CheckKeypadPassword(root3D);
			}
		}

		void HandleKeypadBackPress()
		{
			auto* root3D = GetActiveKeypad3DRoot();
			if (SoundKeyPress && SoundKeyPress[0] != '\0') {
				RE::UIUtils::PlayMenuSound(SoundKeyPress);
			}
			PlayAnimationOnKeypad(root3D, "ButtonBack", true, 0.0f);

			if (!currentKeypadUserEnteredPassword.empty()) {
				currentKeypadUserEnteredPassword.pop_back();
				UpdateKeypadDigitDisplay(root3D, currentKeypadUserEnteredPassword);
			}
		}

		void HandleKeypadClearPress()
		{
			auto* root3D = GetActiveKeypad3DRoot();
			if (SoundKeyPress && SoundKeyPress[0] != '\0') {
				RE::UIUtils::PlayMenuSound(SoundKeyPress);
			}
			PlayAnimationOnKeypad(root3D, "ButtonClear", true, 0.0f);
			ResetKeypadState(root3D);
		}
	}
}

