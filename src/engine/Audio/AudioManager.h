#pragma once
#include <xaudio2.h>
#include <cstdint>
#include <vector>
#include <wrl.h>
#include <memory>
#include <mutex>
#include <list>
#include <functional>

#pragma comment(lib, "xaudio2.lib")

namespace dawnEngine {

struct ChunkHeader {
	char id[4];
	int32_t size;
};

struct RiffHeader {
	ChunkHeader chunk;
	char type[4];
};

struct FormatChunk {
	ChunkHeader chunk;
	WAVEFORMATEX fmt;
};

// 音声データ構造体
struct SoundData {
	WAVEFORMATEX wfex;
	std::vector<BYTE> buffer;
};

// ============================
// 再生完了時に自動でDestroyVoiceを呼ぶコールバック
// ============================
class VoiceCallback : public IXAudio2VoiceCallback {
public:
	VoiceCallback() = default;
	~VoiceCallback() = default;

	// ストリーム終端に到達 → 再生完了
	STDMETHOD_(void, OnStreamEnd)() override;

	// --- 以下は使わないが純粋仮想なので実装が必要 ---
	STDMETHOD_(void, OnVoiceProcessingPassStart)(UINT32) override {}
	STDMETHOD_(void, OnVoiceProcessingPassEnd)() override {}
	STDMETHOD_(void, OnBufferStart)(void*) override {}
	STDMETHOD_(void, OnBufferEnd)(void*) override {}
	STDMETHOD_(void, OnLoopEnd)(void*) override {}
	STDMETHOD_(void, OnVoiceError)(void*, HRESULT) override {}

	// コールバックが所属する SourceVoice
	IXAudio2SourceVoice* sourceVoice = nullptr;
};

// 再生中ボイスの識別ハンドル（0は無効）
using VoiceHandle = uint32_t;

// ============================
// 再生中の音声を管理するハンドル
// ============================
struct PlayingVoice {
	VoiceHandle handle = 0;
	IXAudio2SourceVoice* sourceVoice = nullptr;
	std::unique_ptr<VoiceCallback> callback;
	bool isFinished = false; // コールバックから再生完了フラグを立てる
};

class AudioManager {
public:
	AudioManager() = default;
	static AudioManager* GetInstance();
	// 初期化
	void Initialize();
	// 終了処理
	void Finalize();

	// 毎フレーム呼ぶ: 再生済みVoiceの回収
	void Update();

	// 音声読み込み
	SoundData SoundLoadFile(const char* filename);

	// 音声データ解放
	void SoundUnload(SoundData* soundData);

	// 音声再生（従来互換）
	void SoundPlayWave(const SoundData& soundData);

	// ループ音声再生（従来互換）
	void SoundPlayWaveLoop(const SoundData& soundData);

	// 音量・ピッチ・ハンドル付き再生
	VoiceHandle PlayWave(const SoundData& soundData, float volume = 1.0f, float pitch = 1.0f, bool loop = false);

	// ハンドル単位の制御
	void StopVoice(VoiceHandle handle);
	void SetVoiceVolume(VoiceHandle handle, float volume);
	void SetVoicePitch(VoiceHandle handle, float pitch);
	bool IsVoicePlaying(VoiceHandle handle);

	// マスター音量設定（0.0f = 無音, 1.0f = 標準）
	void SetMasterVolume(float volume);
	float GetMasterVolume() const { return masterVolume_; }

	// エンジン層からゲーム側サウンドへ通知するための疎結合コールバック
	void SetUIMoveCallback(std::function<void()> cb) { uiMoveCallback_ = std::move(cb); }
	void SetUIClickCallback(std::function<void()> cb) { uiClickCallback_ = std::move(cb); }
	void SetHitImpactCallback(std::function<void()> cb) { hitImpactCallback_ = std::move(cb); }
	void SetExplosionCallback(std::function<void()> cb) { explosionCallback_ = std::move(cb); }
	void ClearSoundCallbacks();

	void NotifyUIMove() const { if (uiMoveCallback_) uiMoveCallback_(); }
	void NotifyUIClick() const { if (uiClickCallback_) uiClickCallback_(); }
	void NotifyHitImpact() const { if (hitImpactCallback_) hitImpactCallback_(); }
	void NotifyExplosion() const { if (explosionCallback_) explosionCallback_(); }

	// すべての再生中サウンドを停止
	void StopAllSounds();

private:
	IXAudio2* xAudio2_ = nullptr;
	static std::unique_ptr<AudioManager> sInstance_;

	IXAudio2MasteringVoice* masteringVoice_ = nullptr;
	float masterVolume_ = 0.0f;

	// 再生中のVoiceリスト
	std::list<std::unique_ptr<PlayingVoice>> playingVoices_;
	std::mutex voicesMutex_;
	VoiceHandle nextVoiceHandle_ = 1;

	std::function<void()> uiMoveCallback_;
	std::function<void()> uiClickCallback_;
	std::function<void()> hitImpactCallback_;
	std::function<void()> explosionCallback_;

	// 内部: SourceVoice を作成して再生する共通処理
	VoiceHandle PlayInternal(const SoundData& soundData, bool loop, float volume, float pitch);
};
} // namespace dawnEngine
