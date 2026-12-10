#include "AudioManager.h"
#include <cassert>
#include <string>
#include <vector>

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <filesystem>
#include <cstdio>

#pragma comment(lib, "xaudio2.lib")
#pragma comment(lib, "Mf.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "Mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")

using namespace Microsoft::WRL;

#include "../base/StringUtility.h" 

namespace dawnEngine {

std::unique_ptr<AudioManager> AudioManager::sInstance_ = nullptr;

// ============================
// ============================
void VoiceCallback::OnStreamEnd() {
	// Voiceの破棄はメインスレッドのUpdateで行う
	if (sourceVoice) {
		sourceVoice->Stop();
	}
}

// ============================
// ============================
AudioManager* AudioManager::GetInstance() {
	if (sInstance_ == nullptr) { sInstance_ = std::make_unique<AudioManager>(); }
	return sInstance_.get();
}

void AudioManager::Initialize() {
	HRESULT result;

	result = MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);
	assert(SUCCEEDED(result));

	result = XAudio2Create(&xAudio2_, 0, XAUDIO2_DEFAULT_PROCESSOR);
	assert(SUCCEEDED(result));

	result = xAudio2_->CreateMasteringVoice(&masteringVoice_);
	assert(SUCCEEDED(result));
	masteringVoice_->SetVolume(masterVolume_);
}

void AudioManager::SetMasterVolume(float volume) {
	masterVolume_ = std::clamp(volume, 0.0f, 4.0f);
	if (masteringVoice_) {
		masteringVoice_->SetVolume(masterVolume_);
	}
}

void AudioManager::Finalize() {
	ClearSoundCallbacks();
	// すべての再生中 Voice を停止・破棄
	StopAllSounds();

	if (masteringVoice_) {
		masteringVoice_->DestroyVoice();
		masteringVoice_ = nullptr;
	}
	if (xAudio2_) {
		xAudio2_->Release();
		xAudio2_ = nullptr;
	}
	MFShutdown();
}

void AudioManager::Update() {
	std::lock_guard<std::mutex> lock(voicesMutex_);

	// 再生が完了した Voice を回収・破棄
	auto it = playingVoices_.begin();
	while (it != playingVoices_.end()) {
		auto& pv = *it;

		XAUDIO2_VOICE_STATE state{};
		pv->sourceVoice->GetState(&state);

		if (state.BuffersQueued == 0) {
			// 再生完了 → DestroyVoice してリストから削除
			pv->sourceVoice->DestroyVoice();
			pv->sourceVoice = nullptr;
			it = playingVoices_.erase(it);
		} else {
			++it;
		}
	}
}

SoundData AudioManager::SoundLoadFile(const char* filename) {
	HRESULT result;
	SoundData soundData = {};

	if (!filename || filename[0] == '\0') {
		return soundData;
	}

	// 1. ファイルパス解決
	std::filesystem::path resolvedPath = filename;
	if (!std::filesystem::exists(resolvedPath)) {
		// カレントディレクトリが output フォルダの場合などの探索候補
		std::vector<std::filesystem::path> candidates = {
			std::filesystem::path("../../25B_GE_CG") / filename,
			std::filesystem::path("../25B_GE_CG") / filename,
			std::filesystem::path("..") / filename,
			std::filesystem::path("../..") / filename,
			std::filesystem::current_path() / filename
		};
		for (const auto& cand : candidates) {
			if (std::filesystem::exists(cand)) {
				resolvedPath = cand;
				break;
			}
		}
	}

	if (!std::filesystem::exists(resolvedPath)) {
		char warnBuf[512];
		snprintf(warnBuf, sizeof(warnBuf), "[AudioManager] WARNING: Audio file not found: %s\n", filename);
		OutputDebugStringA(warnBuf);
		return soundData;
	}

	// Windowsの完全修飾絶対パスに正規化
	std::wstring filePathW = std::filesystem::absolute(resolvedPath).wstring();

	// 2. SourceReader作成
	ComPtr<IMFSourceReader> pReader;
	result = MFCreateSourceReaderFromURL(filePathW.c_str(), nullptr, &pReader);
	if (FAILED(result) || !pReader) {
		char errBuf[512];
		snprintf(errBuf, sizeof(errBuf), "[AudioManager] ERROR: MFCreateSourceReaderFromURL failed (0x%08X): %ls\n", static_cast<unsigned int>(result), filePathW.c_str());
		OutputDebugStringA(errBuf);
		return soundData;
	}

	// 3. メディアタイプ設定
	ComPtr<IMFMediaType> pPCMType;
	result = MFCreateMediaType(&pPCMType);
	if (FAILED(result) || !pPCMType) {
		return soundData;
	}
	pPCMType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
	pPCMType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);

	result = pReader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, pPCMType.Get());
	if (FAILED(result)) {
		return soundData;
	}

	// 4. WaveFormat取得
	ComPtr<IMFMediaType> pOutType;
	result = pReader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &pOutType);
	if (FAILED(result) || !pOutType) {
		return soundData;
	}

	WAVEFORMATEX* waveFormat = nullptr;
	result = MFCreateWaveFormatExFromMFMediaType(pOutType.Get(), &waveFormat, nullptr);
	if (FAILED(result) || !waveFormat) {
		return soundData;
	}

	// 構造体にフォーマット情報をコピー
	soundData.wfex = *waveFormat;
	CoTaskMemFree(waveFormat);

	// 5. PCM波形データの取得
	while (true) {
		ComPtr<IMFSample> pSample;
		DWORD streamIndex = 0, flags = 0;
		LONGLONG llTimeStamp = 0;

		result = pReader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &streamIndex, &flags, &llTimeStamp, &pSample);
		if (FAILED(result)) { break; }

		// ストリームの末尾に達したら抜ける
		if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { break; }

		if (pSample) {
			ComPtr<IMFMediaBuffer> pBuffer;
			if (SUCCEEDED(pSample->ConvertToContiguousBuffer(&pBuffer)) && pBuffer) {
				BYTE* pData = nullptr;
				DWORD maxLength = 0, currentLength = 0;
				if (SUCCEEDED(pBuffer->Lock(&pData, &maxLength, &currentLength)) && pData) {
					soundData.buffer.insert(soundData.buffer.end(), pData, pData + currentLength);
					pBuffer->Unlock();
				}
			}
		}
	}

	return soundData;
}

void AudioManager::SoundUnload(SoundData* soundData) {
	soundData->buffer.clear();
	soundData->wfex = {};
}

void AudioManager::SoundPlayWave(const SoundData& soundData) {
	PlayInternal(soundData, false, 1.0f, 1.0f);
}

void AudioManager::SoundPlayWaveLoop(const SoundData& soundData) {
	PlayInternal(soundData, true, 1.0f, 1.0f);
}

VoiceHandle AudioManager::PlayWave(const SoundData& soundData, float volume, float pitch, bool loop) {
	return PlayInternal(soundData, loop, volume, pitch);
}

void AudioManager::StopVoice(VoiceHandle handle) {
	if (handle == 0) {
		return;
	}
	std::lock_guard<std::mutex> lock(voicesMutex_);
	for (auto it = playingVoices_.begin(); it != playingVoices_.end(); ++it) {
		if ((*it)->handle == handle) {
			if ((*it)->sourceVoice) {
				if ((*it)->callback) {
					(*it)->callback->sourceVoice = nullptr;
				}
				(*it)->sourceVoice->Stop();
				(*it)->sourceVoice->FlushSourceBuffers();
				(*it)->sourceVoice->DestroyVoice();
				(*it)->sourceVoice = nullptr;
			}
			playingVoices_.erase(it);
			return;
		}
	}
}

void AudioManager::SetVoiceVolume(VoiceHandle handle, float volume) {
	if (handle == 0) {
		return;
	}
	const float clamped = std::clamp(volume, 0.0f, 2.0f);
	std::lock_guard<std::mutex> lock(voicesMutex_);
	for (const auto& pv : playingVoices_) {
		if (pv->handle == handle && pv->sourceVoice) {
			pv->sourceVoice->SetVolume(clamped);
			return;
		}
	}
}

void AudioManager::SetVoicePitch(VoiceHandle handle, float pitch) {
	if (handle == 0) {
		return;
	}
	const float clamped = std::clamp(pitch, 0.25f, 2.5f);
	std::lock_guard<std::mutex> lock(voicesMutex_);
	for (const auto& pv : playingVoices_) {
		if (pv->handle == handle && pv->sourceVoice) {
			pv->sourceVoice->SetFrequencyRatio(clamped);
			return;
		}
	}
}

bool AudioManager::IsVoicePlaying(VoiceHandle handle) {
	if (handle == 0) {
		return false;
	}
	std::lock_guard<std::mutex> lock(voicesMutex_);
	for (const auto& pv : playingVoices_) {
		if (pv->handle == handle && pv->sourceVoice) {
			XAUDIO2_VOICE_STATE state{};
			pv->sourceVoice->GetState(&state);
			return state.BuffersQueued > 0;
		}
	}
	return false;
}

void AudioManager::ClearSoundCallbacks() {
	uiMoveCallback_ = nullptr;
	uiClickCallback_ = nullptr;
	hitImpactCallback_ = nullptr;
	explosionCallback_ = nullptr;
}

VoiceHandle AudioManager::PlayInternal(const SoundData& soundData, bool loop, float volume, float pitch) {
	if (!xAudio2_ || soundData.buffer.empty() || soundData.wfex.nChannels == 0) {
		return 0;
	}

	HRESULT result;

	// コールバックオブジェクトを作成
	auto callback = std::make_unique<VoiceCallback>();

	IXAudio2SourceVoice* pSourceVoice = nullptr;
	result = xAudio2_->CreateSourceVoice(&pSourceVoice, &soundData.wfex, 0,
		2.5f, callback.get());
	if (FAILED(result) || !pSourceVoice) {
		return 0;
	}

	// コールバックに SourceVoice を登録
	callback->sourceVoice = pSourceVoice;

	// 音量・ピッチを初期設定
	pSourceVoice->SetVolume(std::clamp(volume, 0.0f, 2.0f));
	pSourceVoice->SetFrequencyRatio(std::clamp(pitch, 0.25f, 2.5f));

	// バッファの設定
	XAUDIO2_BUFFER buf{};
	buf.pAudioData = soundData.buffer.data();
	buf.AudioBytes = static_cast<UINT32>(soundData.buffer.size());
	buf.Flags = XAUDIO2_END_OF_STREAM;

	if (loop) {
		buf.LoopCount = XAUDIO2_LOOP_INFINITE;
	}

	result = pSourceVoice->SubmitSourceBuffer(&buf);
	if (FAILED(result)) {
		pSourceVoice->DestroyVoice();
		return 0;
	}

	result = pSourceVoice->Start();
	if (FAILED(result)) {
		pSourceVoice->DestroyVoice();
		return 0;
	}

	// 再生中リストに追加
	std::lock_guard<std::mutex> lock(voicesMutex_);
	VoiceHandle assignedHandle = nextVoiceHandle_++;
	if (nextVoiceHandle_ == 0) {
		nextVoiceHandle_ = 1;
	}

	auto playingVoice = std::make_unique<PlayingVoice>();
	playingVoice->handle = assignedHandle;
	playingVoice->sourceVoice = pSourceVoice;
	playingVoice->callback = std::move(callback);
	playingVoices_.push_back(std::move(playingVoice));

	return assignedHandle;
}

void AudioManager::StopAllSounds() {
	std::lock_guard<std::mutex> lock(voicesMutex_);

	for (auto& pv : playingVoices_) {
		if (pv->sourceVoice) {
			pv->sourceVoice->Stop();
			pv->sourceVoice->DestroyVoice();
			pv->sourceVoice = nullptr;
		}
	}
	playingVoices_.clear();
}
} // namespace dawnEngine
