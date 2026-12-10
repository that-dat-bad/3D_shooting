#pragma once

namespace DawnEngine {

class UIButton;

// ボタン状態識別子
enum class UIButtonStateId {
	Normal,		// 通常
	Hovered,	// マウスホバー中
	Pressed,	// 押下中
	Selected,	// 選択中
};

// ボタン状態基底インターフェース (State Pattern)
class IUIButtonState {
public:
	virtual ~IUIButtonState() = default;
	virtual void OnEnter(UIButton& button) = 0;
	virtual void Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) = 0;
	virtual void DrawDecoration(const UIButton& button) const { (void)button; }
	virtual UIButtonStateId GetStateId() const = 0;
};

// 通常状態
class UIButtonNormalState : public IUIButtonState {
public:
	void OnEnter(UIButton& button) override;
	void Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) override;
	UIButtonStateId GetStateId() const override { return UIButtonStateId::Normal; }
};

// ホバー状態
class UIButtonHoveredState : public IUIButtonState {
public:
	void OnEnter(UIButton& button) override;
	void Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) override;
	UIButtonStateId GetStateId() const override { return UIButtonStateId::Hovered; }
};

// 押下状態
class UIButtonPressedState : public IUIButtonState {
public:
	void OnEnter(UIButton& button) override;
	void Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) override;
	UIButtonStateId GetStateId() const override { return UIButtonStateId::Pressed; }
};

// 選択中状態
class UIButtonSelectedState : public IUIButtonState {
public:
	void OnEnter(UIButton& button) override;
	void Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) override;
	void DrawDecoration(const UIButton& button) const override;
	UIButtonStateId GetStateId() const override { return UIButtonStateId::Selected; }
};
} // namespace DawnEngine
