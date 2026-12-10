#pragma once
#include<Windows.h>
#include <wrl/client.h>
#define DIRECTINPUT_VERSION     0x0800
#include <dinput.h>
#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")
#include <memory>
#include "../base/Math/Vector2.h"

namespace dawnEngine {

/// <summary>
/// 入力管理クラス
/// </summary>
class Input {
public:
	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

	/// <summary>
	/// シングルトンインスタンスの取得
	/// </summary>
	/// <returns>インスタンスポインタ</returns>
	static Input* GetInstance();

	/// <summary>
	/// デフォルトコンストラクタ
	/// </summary>
	Input() = default;

	/// <summary>
	/// 初期化
	/// </summary>
	/// <param name="hInstance">インスタンスハンドル</param>
	/// <param name="hwnd">ウィンドウハンドル</param>
	/// <param name="disableWinKey">アクティブ中にWindowsキーを無効化するか（デフォルト: false）</param>
	void Initialize(HINSTANCE hInstance, HWND hwnd, bool disableWinKey = false);

	/// <summary>
	/// マウスカーソルをウィンドウ中央にロック＆非表示にする
	/// </summary>
	void LockCursor();

	/// <summary>
	/// マウスカーソルのロックを解除＆表示する
	/// </summary>
	void UnlockCursor();

	/// <summary>
	/// カーソルがロックされているか取得
	/// </summary>
	/// <returns>ロックされていればtrue</returns>
	bool IsCursorLocked() const { return cursorLocked_; }

	/// <summary>
	/// アクティブ中のWindowsキー無効化（DISCL_NOWINKEY）を設定する
	/// </summary>
	/// <param name="disabled">trueで無効化、falseで有効化（OS標準）</param>
	void SetWinKeyDisabled(bool disabled);

	/// <summary>
	/// Windowsキー無効化が有効か取得
	/// </summary>
	/// <returns>無効化されていればtrue</returns>
	bool IsWinKeyDisabled() const { return winKeyDisabled_; }

	/// <summary>
	/// 更新処理
	/// </summary>
	void Update();

	/// <summary>
	/// キーの押下状態取得
	/// </summary>
	/// <param name="keyNumber">キーコード</param>
	/// <returns>押されていればtrue</returns>
	bool PushKey(BYTE keyNumber);

	/// <summary>
	/// キーのトリガー状態取得
	/// </summary>
	/// <param name="keyNumber">キーコード</param>
	/// <returns>押した瞬間であればtrue</returns>
	bool TriggerKey(BYTE keyNumber);

	struct MouseMove {
		long lX;
		long lY;
		long lZ;
	};

	/// <summary>
	/// マウスの移動量取得
	/// </summary>
	/// <returns>移動量構造体</returns>
	MouseMove GetMouseMove();

	/// <summary>
	/// マウスボタンの押下状態取得
	/// </summary>
	/// <param name="buttonNumber">ボタン番号</param>
	/// <returns>押されていればtrue</returns>
	bool PushMouse(int buttonNumber);

	/// <summary>
	/// マウスボタンのトリガー状態取得
	/// </summary>
	/// <param name="buttonNumber">ボタン番号</param>
	/// <returns>押した瞬間であればtrue</returns>
	bool TriggerMouse(int buttonNumber);

	// スクリーン座標でのマウス位置取得
	struct MousePosition {
		long x;
		long y;
	};

	/// <summary>
	/// クライアント領域基準でのマウス位置取得
	/// </summary>
	/// <param name="hwnd">ウィンドウハンドル</param>
	/// <returns>座標構造体</returns>
	MousePosition GetMouseScreenPosition(HWND hwnd = nullptr);

	/// <summary>
	/// 仮想画面解像度にスケーリングしたマウス座標取得
	/// </summary>
	/// <param name="virtualWidth">仮想画面幅</param>
	/// <param name="virtualHeight">仮想画面高</param>
	/// <param name="hwnd">ウィンドウハンドル</param>
	/// <returns>スケーリング済みマウス座標</returns>
	Vector2 GetVirtualMousePosition(float virtualWidth, float virtualHeight, HWND hwnd = nullptr);

	/// <summary>
	/// ウィンドウハンドル取得
	/// </summary>
	HWND GetHwnd() const { return hwnd_; }

	~Input() = default;

private:
	void ApplyKeyboardCooperativeLevel();

	Input(const Input&) = delete;
	Input& operator=(const Input&) = delete;
	static std::unique_ptr<Input> sInstance_;

	ComPtr<IDirectInput8> directInput_;
	ComPtr<IDirectInputDevice8> keyboard_;
	ComPtr<IDirectInputDevice8> mouse_;
	BYTE keys_[256] = {};
	BYTE preKeys_[256] = {};
	DIMOUSESTATE2 mouseState_ = {};
	DIMOUSESTATE2 preMouseState_ = {};

	HWND hwnd_ = nullptr;           // ウィンドウハンドル
	bool cursorLocked_ = false;     // カーソルロック状態
	int cursorLockIgnoreFrames_ = 0; // ロック直後のカーソル中央ワープ移動スパイク吸収フレーム数
	bool winKeyDisabled_ = false;   // Windowsキー無効化フラグ（DISCL_NOWINKEY）
};

} // namespace dawnEngine
