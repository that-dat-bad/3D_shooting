
#include "Input.h"
#define DIRECTINPUT_VERSION     0x0800
#include <dinput.h>
#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")
#include <cassert>

namespace DawnEngine {


std::unique_ptr<Input> Input::instance_ = nullptr;

Input* Input::GetInstance() {
	if (instance_ == nullptr) {
		instance_ = std::make_unique<Input>();
	}
	return instance_.get();
}

void Input::Initialize(HINSTANCE hInstance, HWND hwnd, bool disableWinKey)
{
	HRESULT result;
	hwnd_ = hwnd;
	winKeyDisabled_ = disableWinKey;



	//インスタンスの生成
	result = DirectInput8Create(hInstance, DIRECTINPUT_VERSION, IID_IDirectInput8, (void**)&directInput_, nullptr);
	assert(SUCCEEDED(result));

	//キーボードデバイスの生成
	result = directInput_->CreateDevice(GUID_SysKeyboard, &keyboard_, NULL);
	assert(SUCCEEDED(result));

	//入力データのセット
	result = keyboard_->SetDataFormat(&c_dfDIKeyboard);
	assert(SUCCEEDED(result));

	//排他制御レベルのセット
	ApplyKeyboardCooperativeLevel();



	//マウスデバイスの生成
	result = directInput_->CreateDevice(GUID_SysMouse, &mouse_, NULL);
	assert(SUCCEEDED(result));

	//入力データのセット
	result = mouse_->SetDataFormat(&c_dfDIMouse2);
	assert(SUCCEEDED(result));

	//排他制御レベルのセット
	mouse_->SetCooperativeLevel(hwnd, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE);
	assert(SUCCEEDED(result));
}

void Input::Update()
{
	//キー入力を保存
	memcpy(preKeys_, keys_, sizeof(keys_));
	memcpy(&preMouseState_, &mouseState_, sizeof(mouseState_));

	// 入力取得
	keyboard_->Acquire();
	keyboard_->GetDeviceState(sizeof(keys_), keys_);
	
	HRESULT hr = mouse_->Acquire();
	hr = mouse_->GetDeviceState(sizeof(mouseState_), &mouseState_);
	if (FAILED(hr)) {
		mouse_->Acquire();
		mouse_->GetDeviceState(sizeof(mouseState_), &mouseState_);
	}

	// Win32 API のマウスボタン状態も統合
	if ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) {
		mouseState_.rgbButtons[0] = 0x80;
	}
	if ((::GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0) {
		mouseState_.rgbButtons[1] = 0x80;
	}
	if ((::GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0) {
		mouseState_.rgbButtons[2] = 0x80;
	}

	// Win32 API のキー状態も統合
	if ((::GetAsyncKeyState(VK_SPACE) & 0x8000) != 0) {
		keys_[DIK_SPACE] = 0x80;
	}
	if ((::GetAsyncKeyState(VK_RETURN) & 0x8000) != 0) {
		keys_[DIK_RETURN] = 0x80;
	}

	// カーソルロック中は自ウィンドウがフォアグラウンドの時のみ、OSカーソルをウィンドウ中央に戻す
	bool isForeground = (hwnd_ && (::GetForegroundWindow() == hwnd_));
	if (cursorLockIgnoreFrames_ > 0) {
		--cursorLockIgnoreFrames_;
		mouseState_.lX = 0;
		mouseState_.lY = 0;
	}
	if (cursorLocked_ && isForeground) {
		RECT rect;
		::GetClientRect(hwnd_, &rect);
		POINT center;
		center.x = (rect.right - rect.left) / 2;
		center.y = (rect.bottom - rect.top) / 2;
		::ClientToScreen(hwnd_, &center);
		::SetCursorPos(center.x, center.y);
	}

}

Input::MouseMove Input::GetMouseMove() {
	MouseMove tmp;
	tmp.lX = mouseState_.lX;
	tmp.lY = mouseState_.lY;
	tmp.lZ = mouseState_.lZ;
	return tmp;
}

bool Input::PushMouse(int buttonNumber)
{
	if (mouseState_.rgbButtons[buttonNumber])
	{
		return true;
	}
	return false;
}

bool Input::TriggerMouse(int buttonNumber)
{
	if (!preMouseState_.rgbButtons[buttonNumber] && mouseState_.rgbButtons[buttonNumber])
	{
		return true;
	}
	return false;
}

Input::MousePosition Input::GetMouseScreenPosition(HWND hwnd)
{
	POINT pt;
	::GetCursorPos(&pt);
	HWND targetHwnd = hwnd ? hwnd : hwnd_;
	if (targetHwnd)
	{
		::ScreenToClient(targetHwnd, &pt);
	}
	return { pt.x, pt.y };
}

Vector2 Input::GetVirtualMousePosition(float virtualWidth, float virtualHeight, HWND hwnd)
{
	HWND targetHwnd = hwnd ? hwnd : hwnd_;
	if (!targetHwnd)
	{
		return { 0.0f, 0.0f };
	}

	POINT pt;
	::GetCursorPos(&pt);
	::ScreenToClient(targetHwnd, &pt);

	Vector2 mousePos = { static_cast<float>(pt.x), static_cast<float>(pt.y) };

	RECT rc;
	if (::GetClientRect(targetHwnd, &rc) && (rc.right - rc.left > 0) && (rc.bottom - rc.top > 0))
	{
		float actualW = static_cast<float>(rc.right - rc.left);
		float actualH = static_cast<float>(rc.bottom - rc.top);
		mousePos.x *= (virtualWidth / actualW);
		mousePos.y *= (virtualHeight / actualH);
	}

	return mousePos;
}

bool Input::PushKey(BYTE keyNumber)
{
	if (keys_[keyNumber])
	{
		return true;
	}
	return false;
}

bool Input::TriggerKey(BYTE keyNumber)
{
	if (!preKeys_[keyNumber]&&keys_[keyNumber])
	{
		return true;
	}

	return false;
}

void Input::LockCursor()
{
	if (!cursorLocked_) {
		cursorLocked_ = true;
		cursorLockIgnoreFrames_ = 2;
		mouseState_.lX = 0;
		mouseState_.lY = 0;
		if (hwnd_ && ::GetForegroundWindow() == hwnd_) {
			RECT rect;
			::GetClientRect(hwnd_, &rect);
			POINT center;
			center.x = (rect.right - rect.left) / 2;
			center.y = (rect.bottom - rect.top) / 2;
			::ClientToScreen(hwnd_, &center);
			::SetCursorPos(center.x, center.y);
			while (::ShowCursor(FALSE) >= 0) {}
		}
	}
}

void Input::UnlockCursor()
{
	if (cursorLocked_) {
		cursorLocked_ = false;
		while (::ShowCursor(TRUE) < 0) {}
		::SetCursor(::LoadCursor(nullptr, IDC_ARROW));
	}
}

void Input::ApplyKeyboardCooperativeLevel()
{
	if (!keyboard_ || !hwnd_) {
		return;
	}

	DWORD flags = DISCL_FOREGROUND | DISCL_NONEXCLUSIVE;
	if (winKeyDisabled_) {
		flags |= DISCL_NOWINKEY;
	}

	// SetCooperativeLevel は未 Acquire 状態でのみ成功するため、事前に Unacquire する
	keyboard_->Unacquire();
	HRESULT result = keyboard_->SetCooperativeLevel(hwnd_, flags);
	assert(SUCCEEDED(result));
}

void Input::SetWinKeyDisabled(bool disabled)
{
	if (winKeyDisabled_ == disabled) {
		return;
	}
	winKeyDisabled_ = disabled;
	ApplyKeyboardCooperativeLevel();
}
} // namespace DawnEngine
