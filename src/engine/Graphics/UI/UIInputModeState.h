#pragma once

namespace DawnEngine {

class UISelectionManager;
class Input;

// 入力モード識別子
enum class UIInputMode {
	KeyboardGamepad,
	MousePointer,
	Both
};

// UI入力モード状態基底インターフェース (State Pattern)
class IUIInputModeState {
public:
	virtual ~IUIInputModeState() = default;
	virtual void HandleNavigation(UISelectionManager& manager, Input* input) = 0;
	virtual bool CheckConfirm(UISelectionManager& manager, Input* input) = 0;
	virtual UIInputMode GetModeId() const = 0;
};

// キーボード・ゲームパッド入力状態
class UIKeyboardGamepadInputState : public IUIInputModeState {
public:
	void HandleNavigation(UISelectionManager& manager, Input* input) override;
	bool CheckConfirm(UISelectionManager& manager, Input* input) override;
	UIInputMode GetModeId() const override { return UIInputMode::KeyboardGamepad; }
};

// マウスポインター入力状態
class UIMousePointerInputState : public IUIInputModeState {
public:
	void HandleNavigation(UISelectionManager& manager, Input* input) override;
	bool CheckConfirm(UISelectionManager& manager, Input* input) override;
	UIInputMode GetModeId() const override { return UIInputMode::MousePointer; }
};

// キーボード・マウス両対応入力状態
class UIBothInputState : public IUIInputModeState {
public:
	void HandleNavigation(UISelectionManager& manager, Input* input) override;
	bool CheckConfirm(UISelectionManager& manager, Input* input) override;
	UIInputMode GetModeId() const override { return UIInputMode::Both; }
};
} // namespace DawnEngine
