#pragma once

#include <RE/N/NiPoint2.h>

using namespace RE;

namespace Cascadia
{
	namespace Keypad
	{
		// Verified from keypad01.nif & NumberAlpha02_d.dds (1024x1024 BC3, displaynumbers01.bgem):
		// 4x4 sprite grid (0.25f UV step per cell):
		//   Row 0 (v=0.00f): 0, 1, 2, 3
		//   Row 1 (v=0.25f): 4, 5, 6, 7
		//   Row 2 (v=0.50f): 8, 9, blank, blank
		//   Row 3 (v=0.75f): blank, blank, blank, blank
		inline constexpr std::size_t                 kMaxDigits = 8;
		inline constexpr std::int32_t                kGridRows = 4;
		inline constexpr std::int32_t                kGridCols = 3;
		inline constexpr std::int32_t                kKeypadGrid[kGridRows][kGridCols]{
			{ 1, 2, 3 },
			{ 4, 5, 6 },
			{ 7, 8, 9 },
			{ -1, 0, -2 },  // -1 = CLR, -2 = BCK
		};
		inline constexpr std::array<const char*, 8>  kDigitNodeNames{
			"DisplayNumbers002:10",
			"DisplayNumbers002:11",
			"DisplayNumbers002:12",
			"DisplayNumbers002:13",
			"DisplayNumbers002:14",
			"DisplayNumbers002:15",
			"DisplayNumbers002:16",
			"DisplayNumbers002:17",
		};
		inline constexpr RE::NiPoint2                kBlankUV{ 0.50f, 0.50f };
		inline constexpr std::array<RE::NiPoint2, 10> kDigitUVOffsets{ {
			{ 0.00f, 0.00f },  // 0
			{ 0.25f, 0.00f },  // 1
			{ 0.50f, 0.00f },  // 2
			{ 0.75f, 0.00f },  // 3
			{ 0.00f, 0.25f },  // 4
			{ 0.25f, 0.25f },  // 5
			{ 0.50f, 0.25f },  // 6
			{ 0.75f, 0.25f },  // 7
			{ 0.00f, 0.50f },  // 8
			{ 0.25f, 0.50f },  // 9
		} };

		// Leave empty ("") to disable a sound until assigned.
		inline constexpr const char* SoundCorrectPassword = "CAS_KeypadSuccessPassword";
		inline constexpr const char* SoundWrongPassword = "CAS_KeypadWrongPassword";
		inline constexpr const char* SoundKeyPress = "CAS_KeypadKeyPress";

		extern std::string currentKeypadTargetPassword;
		extern std::string currentKeypadUserEnteredPassword;
		extern RE::TESObjectREFR* currentKeypadREF;
		extern bool bIsInKeypadMenu;

		namespace Papyrus {
			bool CloseKeypadMenu(std::monostate);
			bool OpenKeypadMenu(std::monostate, RE::TESObjectREFR* KeypadObjectREF, RE::BSFixedString keypadPassword);
			bool RegisterPapyrusFunctions(RE::BSScript::IVirtualMachine* vm);
		}

		void RegisterMenu();


		void SyncExamineMenuModelProperties();

		RE::Inventory3DManager* GetKeypad3DManager();
		RE::NiAVObject*         GetActiveKeypad3DRoot();
		RE::NiAVObject* GetKeypadDigitNode(RE::NiAVObject* a_root3D, std::size_t a_slotIndex);
		void            UpdateKeypadDigitDisplay(RE::NiAVObject* a_root3D, std::string_view a_enteredDigits);
		bool            PlayAnimationOnKeypad(RE::NiAVObject* a_root3D, std::string_view a_animationName, bool a_startOver = true, float a_easeInTime = 0.0f);
		bool            PlayAnimationOnKeypad(const std::string& a_animationName, bool a_startOver = true, float a_easeInTime = 0.0f);
		bool            CheckKeypadPassword(RE::NiAVObject* a_root3D);
		void            ResetKeypadState(RE::NiAVObject* a_root3D);
		void            HandleKeypadDigitPress(std::uint32_t a_digit);
		void            HandleKeypadBackPress();
		void            HandleKeypadClearPress();

		class CASC_KeypadMenu :
			public RE::GameMenuBase
		{
		public:

			const char* sMenuName = "CASCKeypadMenu";

			void ProcessUserEventExternal(const char* controlName, bool isDown, std::uint32_t deviceType, RE::BS_BUTTON_CODE buttonCode)
			{
				/*
				RE::UI* ui = RE::UI::GetSingleton();

				if (ui->GetMenuOpen(sMenuName))
				{
					RE::IMenu* menu = ui->GetMenu(sMenuName).get();
					Scaleform::GFx::ASMovieRootBase* movieRoot = menu->uiMovie->asMovieRoot.get();
					Scaleform::GFx::Value arguments[4];
					arguments[0] = controlName;
					arguments[1] = true;
					arguments[2] = deviceType;
					arguments[3] = (std::int32_t)buttonCode;

					// REX::DEBUG("RepairMenu: USER INPUT TRIGGERED!");

					// ProcessUserEvent(controlName, isDown, deviceType, (std::int32_t)buttonCode);
					REX::DEBUG(std::format("repair menu - controlname: '{}', isDown: '{}', deviceType: '{}', buttonCode: '{}'", controlName, isDown ? 1 : 0, deviceType, (std::int32_t)buttonCode).c_str());
					
					if (!movieRoot->Invoke("root.Menu_mc.ProcessUserEventExternal", nullptr, arguments, 4)) {
						REX::DEBUG("RepairMenu - Could not call 'root.Menu_mc.ProcessUserEventExternal'");
					}
					
				}
				*/
			}

			void MoveSelection(std::int32_t a_dRow, std::int32_t a_dCol);
			void ApplySelectionToSWF() const;
			void PressCurrentSelection() const;

			void OnButtonEvent(const RE::ButtonEvent* a_event) override
			{
				if (!a_event || !a_event->QJustPressed()) {
					return;
				}
				const auto code = a_event->GetBSButtonCode();
				switch (code) {
				case RE::BS_BUTTON_CODE::kTab:
				case RE::BS_BUTTON_CODE::kEscape:
				case RE::BS_BUTTON_CODE::kBButton:
					Papyrus::CloseKeypadMenu(std::monostate{});
					return;
				case RE::BS_BUTTON_CODE::kW:
				case RE::BS_BUTTON_CODE::kUp:
				case RE::BS_BUTTON_CODE::kDPAD_Up:
					MoveSelection(-1, 0);
					return;
				case RE::BS_BUTTON_CODE::kS:
				case RE::BS_BUTTON_CODE::kDown:
				case RE::BS_BUTTON_CODE::kDPAD_Down:
					MoveSelection(1, 0);
					return;
				case RE::BS_BUTTON_CODE::kA:
				case RE::BS_BUTTON_CODE::kLeft:
				case RE::BS_BUTTON_CODE::kDPAD_Left:
					MoveSelection(0, -1);
					return;
				case RE::BS_BUTTON_CODE::kD:
				case RE::BS_BUTTON_CODE::kRight:
				case RE::BS_BUTTON_CODE::kDPAD_Right:
					MoveSelection(0, 1);
					return;
				case RE::BS_BUTTON_CODE::kEnter:
				case RE::BS_BUTTON_CODE::kSpace:
				case RE::BS_BUTTON_CODE::kE:
				case RE::BS_BUTTON_CODE::kAButton:
					PressCurrentSelection();
					return;
				case RE::BS_BUTTON_CODE::kBackspace:
					HandleKeypadBackPress();
					return;
				default:
					if (code >= RE::BS_BUTTON_CODE::k0 && code <= RE::BS_BUTTON_CODE::k9) {
						HandleKeypadDigitPress(static_cast<std::uint32_t>(code) - static_cast<std::uint32_t>(RE::BS_BUTTON_CODE::k0));
						return;
					}
					if (code >= RE::BS_BUTTON_CODE::kNumpad_0 && code <= RE::BS_BUTTON_CODE::kNumpad_9) {
						HandleKeypadDigitPress(static_cast<std::uint32_t>(code) - static_cast<std::uint32_t>(RE::BS_BUTTON_CODE::kNumpad_0));
						return;
					}
					break;
				}
				ProcessUserEventExternal(a_event->QUserEvent().c_str(), a_event->QHeldDown(), a_event->device.underlying(), code);
			}

			void OnThumbstickEvent(const RE::ThumbstickEvent* a_event) override;

			CASC_KeypadMenu();
			~CASC_KeypadMenu() override;

			RE::UI_MESSAGE_RESULTS ProcessMessage(RE::UIMessage& a_message) override;
			void                   AdvanceMovie(float a_timeDelta, std::uint64_t a_time) override;
			void                   PreDisplay() override;

			std::int32_t                selectedRow{ 0 };
			std::int32_t                selectedCol{ 0 };
			bool                        modelInitialized{ false };
			std::uint32_t               debugFrameCount{ 0 };
			double                      animStartSeconds{ -1.0 };
			RE::NiPoint3                savedRenderMeshTranslate{};
			RE::NiPointer<RE::NiNode>   renderMesh{};

			static IMenu* Create(const RE::UIMessage&)
			{
				return new CASC_KeypadMenu();
			}

		};

		class OnEscapePress : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params)
			{
				REX::DEBUG("this.BGSCodeObj.OnEscapePress");
				Scaleform::Ptr<RE::ExamineMenu> examineMenu = UI::GetSingleton()->GetMenu<RE::ExamineMenu>();
				if (examineMenu)
				{
					REX::DEBUG("Examine menu!");
					//examineMenu->repairing = false;
				}
			}
		};

		class OnNumberPressed : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params& a_params)
			{
				if (!a_params.args || a_params.argCount < 1) {
					return;
				}
				HandleKeypadDigitPress(static_cast<std::uint32_t>(a_params.args[0].GetUInt()));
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

		class OnBackPressed : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params&)
			{
				HandleKeypadBackPress();
			}
		};

		class OnClearPressed : public Scaleform::GFx::FunctionHandler
		{
		public:
			virtual void Call(const Params&)
			{
				HandleKeypadClearPress();
			}
		};

		bool ForceKeypadOpen(RE::TESObjectREFR* keypadObjectREF);
	}
}
