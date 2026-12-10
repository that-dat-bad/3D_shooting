#pragma once

namespace dawnEngine {

class UIButton;

// ボタン状態識別子
enum class UIButtonStateId {
	kNormal,	// 通常
	kHovered,	// マウスホバー中
	kPressed,	// 押下中
	kSelected,	// 選択中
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
	UIButtonStateId GetStateId() const override { return UIButtonStateId::kNormal; }
};

// ホバー状態
class UIButtonHoveredState : public IUIButtonState {
public:
	void OnEnter(UIButton& button) override;
	void Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) override;
	UIButtonStateId GetStateId() const override { return UIButtonStateId::kHovered; }
};

// 押下状態
class UIButtonPressedState : public IUIButtonState {
public:
	void OnEnter(UIButton& button) override;
	void Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) override;
	UIButtonStateId GetStateId() const override { return UIButtonStateId::kPressed; }
};

// 選択中状態
class UIButtonSelectedState : public IUIButtonState {
public:
	void OnEnter(UIButton& button) override;
	void Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) override;
	void DrawDecoration(const UIButton& button) const override;
	UIButtonStateId GetStateId() const override { return UIButtonStateId::kSelected; }
};
} // namespace dawnEngine
