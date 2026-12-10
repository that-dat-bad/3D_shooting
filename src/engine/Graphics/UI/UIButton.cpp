#define DIRECTINPUT_VERSION     0x0800
#include <dinput.h>
#include "UIButton.h"
#include "../Sprite/SpriteCommon.h"
#include "../Text/TextRenderer.h"
#include "../../io/Input.h"
#include "../../base/WinApp.h"
#include "../../Audio/AudioManager.h"
#include <algorithm>
#include <cmath>

namespace DawnEngine {

namespace {
	constexpr float kFrameDeltaTime = 1.0f / 60.0f;
	constexpr float kPromptBlinkPeriod = 0.36f;
	constexpr float kPromptBlinkOnDuration = 0.18f;
	constexpr float kPromptLeftOffset = 24.0f;
	constexpr float kPromptMinLeftMargin = 8.0f;
	constexpr float kPromptCursorOffset = 6.0f;
	constexpr float kCenterAlignFactor = 0.5f;
}

UIButton::UIButton() {
	currentState_ = std::make_unique<UIButtonNormalState>();
}

void UIButton::ChangeState(std::unique_ptr<IUIButtonState> nextState) {
	if (!nextState) {
		return;
	}
	currentState_ = std::move(nextState);
	currentState_->OnEnter(*this);
}

void UIButton::ApplyVisualState(const std::string& stateName) {
	labelText_.SetState(stateName);
	backgroundPanel_.SetState(stateName);
}

void UIButtonNormalState::OnEnter(UIButton& button) {
	button.ApplyVisualState("Normal");
}

void UIButtonNormalState::Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) {
	if (isSelected) {
		button.ChangeState(std::make_unique<UIButtonSelectedState>());
		return;
	}
	if (isMouseInside && isPressed) {
		button.ChangeState(std::make_unique<UIButtonPressedState>());
		return;
	}
	if (isMouseInside) {
		button.ChangeState(std::make_unique<UIButtonHoveredState>());
		return;
	}
}

void UIButtonHoveredState::OnEnter(UIButton& button) {
	button.ApplyVisualState("Hovered");
}

void UIButtonHoveredState::Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) {
	if (isSelected) {
		button.ChangeState(std::make_unique<UIButtonSelectedState>());
		return;
	}
	if (!isMouseInside) {
		button.ChangeState(std::make_unique<UIButtonNormalState>());
		return;
	}
	if (isPressed) {
		button.ChangeState(std::make_unique<UIButtonPressedState>());
		return;
	}
}

void UIButtonPressedState::OnEnter(UIButton& button) {
	button.ApplyVisualState("Selected");
}

void UIButtonPressedState::Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) {
	if (isSelected) {
		button.ChangeState(std::make_unique<UIButtonSelectedState>());
		return;
	}
	if (!isMouseInside) {
		button.ChangeState(std::make_unique<UIButtonNormalState>());
		return;
	}
	if (!isPressed) {
		button.ChangeState(std::make_unique<UIButtonHoveredState>());
		return;
	}
}

void UIButtonSelectedState::OnEnter(UIButton& button) {
	button.ApplyVisualState("Selected");
}

void UIButtonSelectedState::Update(UIButton& button, bool isSelected, bool isMouseInside, bool isPressed) {
	if (!isSelected) {
		if (isMouseInside && isPressed) {
			button.ChangeState(std::make_unique<UIButtonPressedState>());
		} else if (isMouseInside) {
			button.ChangeState(std::make_unique<UIButtonHoveredState>());
		} else {
			button.ChangeState(std::make_unique<UIButtonNormalState>());
		}
		return;
	}
}

void UIButtonSelectedState::DrawDecoration(const UIButton& button) const {
	button.DrawSelectedPromptDecoration();
}

void UIButton::Initialize(SpriteCommon* spriteCommon, const std::string& label, float fontSize) {
	label_ = label;
	fontSize_ = fontSize;

	// 背景パネルの初期化
	backgroundPanel_.Initialize(spriteCommon);
	backgroundPanel_.SetColor(normalColor_);
	backgroundPanel_.SetStyle("Normal",   UIStateStyle{ normalColor_,   1.00f, { 0.0f,  0.0f }, UILoopMotion::None, 1.0f, 1.0f });
	backgroundPanel_.SetStyle("Hovered",  UIStateStyle{ hoverColor_,    1.00f, { 0.0f,  0.0f }, UILoopMotion::None, 1.0f, 1.0f });
	backgroundPanel_.SetStyle("Selected", UIStateStyle{ selectedColor_, 1.00f, { 0.0f,  0.0f }, UILoopMotion::None, 1.0f, 1.0f });

	// ラベルテキストの初期化
	labelText_.Initialize("HackGen", label, fontSize);
	labelText_.SetAnchorPoint({ 0.5f, 0.5f });
	labelText_.SetColor(textColor_);
	labelText_.SetStyle("Normal",   UIStateStyle{ textColor_,         1.00f, { 0.0f, 0.0f }, UILoopMotion::None, 1.0f, 1.0f });
	labelText_.SetStyle("Hovered",  UIStateStyle{ selectedTextColor_, 1.00f, { 0.0f, 0.0f }, UILoopMotion::None, 1.0f, 1.0f });
	labelText_.SetStyle("Selected", UIStateStyle{ selectedTextColor_, 1.00f, { 0.0f, 0.0f }, UILoopMotion::None, 1.0f, 1.0f });

	ChangeState(std::make_unique<UIButtonNormalState>());
}

void UIButton::SetLabel(const std::string& label) {
	label_ = label;
	labelText_.SetText(label);
}

const std::string& UIButton::GetLabel() const {
	return labelText_.GetText();
}

void UIButton::SetNormalColor(const Vector4& color) {
	normalColor_ = color;
	backgroundPanel_.SetStyle("Normal", UIStateStyle{ normalColor_, 1.00f, { 0.0f, 0.0f }, UILoopMotion::None, 1.0f, 1.0f });
}

void UIButton::SetHoverColor(const Vector4& color) {
	hoverColor_ = color;
	backgroundPanel_.SetStyle("Hovered", UIStateStyle{ hoverColor_, 1.00f, { 0.0f, 0.0f }, UILoopMotion::None, 1.0f, 1.0f });
}

void UIButton::SetSelectedColor(const Vector4& color) {
	selectedColor_ = color;
	backgroundPanel_.SetStyle("Selected", UIStateStyle{ selectedColor_, 1.00f, { 0.0f, 0.0f }, UILoopMotion::None, 1.0f, 1.0f });
}

void UIButton::SetTextColor(const Vector4& color) {
	textColor_ = color;
	labelText_.SetColor(color);
	labelText_.SetStyle("Normal", UIStateStyle{ textColor_, 1.00f, { 0.0f, 0.0f }, UILoopMotion::None, 1.0f, 1.0f });
}

void UIButton::SetSelectedTextColor(const Vector4& color) {
	selectedTextColor_ = color;
	labelText_.SetStyle("Hovered", UIStateStyle{ selectedTextColor_, 1.00f, { 0.0f, 0.0f }, UILoopMotion::None, 1.0f, 1.0f });
	labelText_.SetStyle("Selected", UIStateStyle{ selectedTextColor_, 1.00f, { 0.0f, 0.0f }, UILoopMotion::None, 1.0f, 1.0f });
}

void UIButton::Update() {
	if (!isVisible_ || !isActive_) return;

	isClicked_ = false;
	promptBlinkTimer_ += kFrameDeltaTime;

	// マウスホバー・押下判定
	bool mouseInside = IsMouseInside();
	Input* input = Input::GetInstance();
	bool isPressed = mouseInside && input && input->PushMouse(0);

	// 状態遷移 (State Pattern)
	if (!currentState_) {
		ChangeState(std::make_unique<UIButtonNormalState>());
	}
	currentState_->Update(*this, isSelected_, mouseInside, isPressed);

	// 背景パネルの更新
	backgroundPanel_.SetPosition(position_);
	backgroundPanel_.SetSize(size_);
	backgroundPanel_.SetAnchorPoint(anchorPoint_);
	backgroundPanel_.Update();

	// ラベルテキストの更新
	float btnLeft = position_.x - size_.x * anchorPoint_.x;
	float textX = 0.0f;
	float textY = position_.y + size_.y * (0.5f - anchorPoint_.y) + textOffset_.y;

	if (textAlignment_ == TextAlignment::Left) {
		textX = btnLeft + leftPadding_ + textOffset_.x;
		labelText_.SetAnchorPoint({ 0.0f, 0.5f });
	} else {
		textX = position_.x + size_.x * (0.5f - anchorPoint_.x) + textOffset_.x;
		labelText_.SetAnchorPoint({ 0.5f, 0.5f });
	}

	labelText_.SetPosition({ textX, textY });
	labelText_.SetVisible(isVisible_);
	labelText_.Update();
}

void UIButton::Draw() {
	if (!isVisible_) return;

	// 背景描画
	backgroundPanel_.Draw();

	// テキスト描画
	labelText_.Draw();

	// 状態固有の装飾描画 (State Pattern)
	if (currentState_) {
		currentState_->DrawDecoration(*this);
	}
}

void UIButton::DrawSelectedPromptDecoration() const {
	// 選択時のプロンプト装飾
	if (enablePromptDecorators_) {
		TextRenderer* tr = TextRenderer::GetInstance();
		if (tr) {
			const std::string& fontName = labelText_.GetFontName();
			Vector2 textSize = tr->CalculateTextSize(fontName, label_, fontSize_);

			float btnLeft = position_.x - size_.x * anchorPoint_.x;
			float textCenterY = position_.y + size_.y * (kCenterAlignFactor - anchorPoint_.y) + textOffset_.y;

			// 1. 左側余白の ">>"
			float promptX = 0.0f;
			if (textAlignment_ == TextAlignment::Left) {
				promptX = btnLeft + (std::max)(kPromptMinLeftMargin, leftPadding_ - kPromptLeftOffset);
			} else {
				float textCenterX = position_.x + size_.x * (kCenterAlignFactor - anchorPoint_.x) + textOffset_.x;
				promptX = textCenterX - textSize.x * kCenterAlignFactor - kPromptLeftOffset;
			}
			tr->Print(fontName, ">>", promptX, textCenterY, fontSize_, selectedTextColor_, { 0.0f, kCenterAlignFactor });

			// 2. テキスト末尾の点滅カーソル "_"
			bool blink = (std::fmod(promptBlinkTimer_, kPromptBlinkPeriod) < kPromptBlinkOnDuration);
			if (blink) {
				float cursorX = 0.0f;
				if (textAlignment_ == TextAlignment::Left) {
					cursorX = btnLeft + leftPadding_ + textOffset_.x + textSize.x + kPromptCursorOffset;
				} else {
					float textCenterX = position_.x + size_.x * (kCenterAlignFactor - anchorPoint_.x) + textOffset_.x;
					cursorX = textCenterX + textSize.x * kCenterAlignFactor + kPromptCursorOffset;
				}
				tr->Print(fontName, "_", cursorX, textCenterY, fontSize_, selectedTextColor_, { 0.0f, kCenterAlignFactor });
			}
		}
	}
}

bool UIButton::IsMouseInside() const {
	Input* input = Input::GetInstance();
	HWND hwnd = input->GetHwnd();
	Input::MousePosition mousePos = input->GetMouseScreenPosition();

	float mx = static_cast<float>(mousePos.x);
	float my = static_cast<float>(mousePos.y);

	if (hwnd) {
		RECT rc;
		if (::GetClientRect(hwnd, &rc) && (rc.right - rc.left > 0) && (rc.bottom - rc.top > 0)) {
			float actualW = static_cast<float>(rc.right - rc.left);
			float actualH = static_cast<float>(rc.bottom - rc.top);
			mx *= (static_cast<float>(WinApp::kClientWidth) / actualW);
			my *= (static_cast<float>(WinApp::kClientHeight) / actualH);
		}
	}

	float left = position_.x - size_.x * anchorPoint_.x;
	float right = left + size_.x;
	float top = position_.y - size_.y * anchorPoint_.y;
	float bottom = top + size_.y;

	return (mx >= left && mx <= right && my >= top && my <= bottom);
}

void UIButton::Click() {
	AudioManager::GetInstance()->NotifyUIClick();
	if (onClick_) {
		onClick_();
	}
}
} // namespace DawnEngine
