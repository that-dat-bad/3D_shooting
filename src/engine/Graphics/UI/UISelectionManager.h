#pragma once
#include "UIButton.h"
#include "UIInputModeState.h"
#include <cstdint>
#include <memory>
#include <vector>

namespace dawnEngine {

// UI選択管理
class UISelectionManager {
public:
	UISelectionManager();
	~UISelectionManager() = default;

	// ボタンの登録
	// button: 登録するボタン
	void AddButton(UIButton* button);

	// ボタンのクリア
	void Clear();

	void SetInputMode(UIInputMode mode);
	void ChangeInputModeState(std::unique_ptr<IUIInputModeState> nextState);
	UIInputMode GetInputMode() const { return inputModeState_ ? inputModeState_->GetModeId() : UIInputMode::kBoth; }

	int32_t GetSelectedIndex() const { return selectedIndex_; }
	void SetSelectedIndex(int32_t index) {
		if (!buttons_.empty() && index >= 0 && index < static_cast<int32_t>(buttons_.size())) {
			selectedIndex_ = index;
		}
	}
	int32_t GetButtonCount() const { return static_cast<int32_t>(buttons_.size()); }
	UIButton* GetButton(int32_t index) const {
		if (index >= 0 && index < static_cast<int32_t>(buttons_.size())) {
			return buttons_[index];
		}
		return nullptr;
	}
	void MoveSelection(int32_t delta) {
		if (buttons_.empty()) return;
		const int32_t count = static_cast<int32_t>(buttons_.size());
		selectedIndex_ = ((selectedIndex_ + delta) % count + count) % count;
	}

	// 更新
	void Update();

private:
	std::vector<UIButton*> buttons_;
	std::unique_ptr<IUIInputModeState> inputModeState_;
	int32_t selectedIndex_ = 0;
};
} // namespace dawnEngine
