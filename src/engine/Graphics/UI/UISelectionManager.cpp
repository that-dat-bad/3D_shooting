#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include "UISelectionManager.h"
#include "../../io/Input.h"
#include "../../Audio/AudioManager.h"

namespace dawnEngine {

namespace {

void NavigateKeyboardGamepad(UISelectionManager& manager, Input* input) {
	if (!input) return;
	if (input->TriggerKey(DIK_DOWN) || input->TriggerKey(DIK_RIGHT) || input->TriggerKey(DIK_S) || input->TriggerKey(DIK_D)) {
		manager.MoveSelection(1);
	}
	if (input->TriggerKey(DIK_UP) || input->TriggerKey(DIK_LEFT) || input->TriggerKey(DIK_W) || input->TriggerKey(DIK_A)) {
		manager.MoveSelection(-1);
	}
}

void NavigateMousePointer(UISelectionManager& manager, Input* input) {
	if (!input) return;
	Input::MouseMove move = input->GetMouseMove();
	if (move.lX != 0 || move.lY != 0) {
		const int32_t count = manager.GetButtonCount();
		for (int32_t i = 0; i < count; ++i) {
			UIButton* btn = manager.GetButton(i);
			if (btn && btn->IsMouseInside()) {
				manager.SetSelectedIndex(i);
				break;
			}
		}
	}
}

bool ConfirmKeyboardGamepad(Input* input) {
	return input && (input->TriggerKey(DIK_RETURN) || input->TriggerKey(DIK_SPACE));
}

bool ConfirmMousePointer(UISelectionManager& manager, Input* input) {
	if (!input || !input->TriggerMouse(0)) {
		return false;
	}
	UIButton* selected = manager.GetButton(manager.GetSelectedIndex());
	return selected && selected->IsMouseInside();
}

} // namespace

void UIKeyboardGamepadInputState::HandleNavigation(UISelectionManager& manager, Input* input) {
	NavigateKeyboardGamepad(manager, input);
}

bool UIKeyboardGamepadInputState::CheckConfirm(UISelectionManager& manager, Input* input) {
	(void)manager;
	return ConfirmKeyboardGamepad(input);
}

void UIMousePointerInputState::HandleNavigation(UISelectionManager& manager, Input* input) {
	NavigateMousePointer(manager, input);
}

bool UIMousePointerInputState::CheckConfirm(UISelectionManager& manager, Input* input) {
	return ConfirmMousePointer(manager, input);
}

void UIBothInputState::HandleNavigation(UISelectionManager& manager, Input* input) {
	NavigateKeyboardGamepad(manager, input);
	NavigateMousePointer(manager, input);
}

bool UIBothInputState::CheckConfirm(UISelectionManager& manager, Input* input) {
	return ConfirmKeyboardGamepad(input) || ConfirmMousePointer(manager, input);
}

UISelectionManager::UISelectionManager() {
	inputModeState_ = std::make_unique<UIBothInputState>();
}

void UISelectionManager::ChangeInputModeState(std::unique_ptr<IUIInputModeState> nextState) {
	if (nextState) {
		inputModeState_ = std::move(nextState);
	}
}

void UISelectionManager::SetInputMode(UIInputMode mode) {
	switch (mode) {
	case UIInputMode::kKeyboardGamepad:
		ChangeInputModeState(std::make_unique<UIKeyboardGamepadInputState>());
		break;
	case UIInputMode::kMousePointer:
		ChangeInputModeState(std::make_unique<UIMousePointerInputState>());
		break;
	case UIInputMode::kBoth:
	default:
		ChangeInputModeState(std::make_unique<UIBothInputState>());
		break;
	}
}

void UISelectionManager::AddButton(UIButton* button) {
	if (button) {
		buttons_.push_back(button);
	}
}

void UISelectionManager::Clear() {
	buttons_.clear();
	selectedIndex_ = 0;
}

void UISelectionManager::Update() {
	if (buttons_.empty()) return;

	if (!inputModeState_) {
		inputModeState_ = std::make_unique<UIBothInputState>();
	}

	Input* input = Input::GetInstance();
	int32_t count = static_cast<int32_t>(buttons_.size());
	const int32_t prevSelected = selectedIndex_;

	// 入力モード状態に応じたナビゲーション処理 (State Pattern)
	inputModeState_->HandleNavigation(*this, input);

	if (selectedIndex_ != prevSelected) {
		AudioManager::GetInstance()->NotifyUIMove();
	}

	// ボタンの更新
	for (int32_t i = 0; i < count; ++i) {
		buttons_[i]->SetSelected(i == selectedIndex_);
		buttons_[i]->Update();
	}

	// 決定操作 (State Pattern)
	const bool isTriggered = inputModeState_->CheckConfirm(*this, input);

	if (isTriggered && selectedIndex_ >= 0 && selectedIndex_ < count) {
		buttons_[selectedIndex_]->Click();
	}
}
} // namespace dawnEngine
