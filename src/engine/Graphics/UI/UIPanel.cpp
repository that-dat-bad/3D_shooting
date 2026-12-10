#include "UIPanel.h"
#include "../Sprite/SpriteCommon.h"
#include "../System/TextureManager.h"

namespace DawnEngine {

void UIPanel::Initialize(SpriteCommon* spriteCommon) {
	spriteCommon_ = spriteCommon;

	// white1x1.png をパネル背景に使用
	backgroundSprite_ = std::make_unique<Sprite>();
	backgroundSprite_->Initialize(spriteCommon_, "assets/textures/white1x1.png");
}

void UIPanel::Update() {
	if (!isVisible_ || !isActive_) return;

	UpdateAnimation(1.0f / 60.0f);

	if (backgroundSprite_) {
		backgroundSprite_->SetPosition(GetRenderPosition());
		backgroundSprite_->SetSize(GetRenderSize());
		backgroundSprite_->SetColor(GetRenderColor());
		backgroundSprite_->SetAnchorPoint(anchorPoint_);
		backgroundSprite_->Update();
	}
}

void UIPanel::Draw() {
	if (!isVisible_) return;

	if (backgroundSprite_) {
		backgroundSprite_->Draw();
	}
}
} // namespace DawnEngine
