#pragma once
#include <cstdint>
#include <d3d12.h>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <wrl/client.h>
#include "../../../external/imgui/imstb_truetype.h"
#include "../base/Math/MyMath.h"

using namespace MyMath;

namespace dawnEngine {

class DirectXCommon;

/// <summary>
/// グリフキャッシュの検索キー（コードポイント + 量子化サイズバケット）
/// </summary>
struct GlyphKey {
    char32_t codepoint = 0;
    uint16_t bucketSize = 0;
    bool operator==(const GlyphKey& other) const = default;
};

struct GlyphKeyHash {
    size_t operator()(const GlyphKey& k) const noexcept {
        return (static_cast<size_t>(k.codepoint) << 16) ^ static_cast<size_t>(k.bucketSize);
    }
};

/// <summary>
/// 動的グリフアトラス上の1文字分の情報
/// </summary>
struct GlyphInfo {
    uint16_t x0 = 0;
    uint16_t y0 = 0;
    uint16_t x1 = 0;
    uint16_t y1 = 0;
    float xoff = 0.0f;
    float yoff = 0.0f;
    float xadvance = 0.0f;
    uint32_t textureIndex = 0;
    bool hasBitmap = false;
    bool isMissing = false;
};

/// <summary>
/// 動的アトラス内の高さ別シェルフ領域
/// </summary>
struct AtlasShelf {
    uint32_t y = 0;
    uint32_t height = 0;
    uint32_t cursorX = 0;
};

/// <summary>
/// フォントが保持する1枚分の動的アトラスページ（2048x2048）
/// </summary>
struct AtlasPage {
    std::string textureName;
    uint32_t textureIndex = 0;
    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    D3D12_RESOURCE_STATES currentState = D3D12_RESOURCE_STATE_COPY_DEST;
    uint32_t width = 2048;
    uint32_t height = 2048;
    uint32_t nextShelfY = 0;
    std::vector<AtlasShelf> shelves;
};

/// <summary>
/// フォントの文字情報とオンデマンドラスタライズ用TTFデータを保持する構造体
/// </summary>
struct CharacterInfo {
    CharacterInfo() = default;
    CharacterInfo(const CharacterInfo&) = delete;
    CharacterInfo& operator=(const CharacterInfo&) = delete;

    std::unordered_map<GlyphKey, GlyphInfo, GlyphKeyHash> glyphs;
    std::vector<AtlasPage> pages;
    std::string fontName;
    std::string filePath;
    float size = 0.0f;
    float ascent = 0.0f;
    float descent = 0.0f;
    float lineGap = 0.0f;
    std::vector<unsigned char> ttfBuffer;
    stbtt_fontinfo fontInfo{};
    bool fontInfoValid = false;
};

/// <summary>
/// フォントロードリクエスト定義
/// </summary>
struct FontLoadRequest {
    std::string fontName;
    std::string filePath;
    float pixelHeight = 48.0f;
};

/// <summary>
/// ワーカースレッドで事前ラスタライズされた1グリフ分のデータ
/// </summary>
struct PrebakedGlyph {
    char32_t codepoint = 0;
    uint16_t bucketSize = 0;
    GlyphInfo glyph{};
    uint32_t paddedWidth = 0;
    uint32_t paddedHeight = 0;
    std::vector<uint32_t> paddedRgba;
};

/// <summary>
/// バックグラウンドラスタライズの中間結果
/// </summary>
struct FontRasterResult {
    std::string fontName;
    std::string filePath;
    float pixelHeight = 0.0f;
    float ascent = 0.0f;
    float descent = 0.0f;
    float lineGap = 0.0f;
    std::vector<unsigned char> ttfBuffer;
    std::vector<PrebakedGlyph> prebakedGlyphs;
    bool success = false;
};

/// <summary>
/// フォントの読み込み・動的グリフアトラス管理・GPU部分転送を行うクラス
/// </summary>
class FontManager {
public:
    /// <summary>
    /// シングルトンインスタンスの取得
    /// </summary>
    /// <returns>インスタンスポインタ</returns>
    static FontManager* GetInstance();

    /// <summary>
    /// 要求された描画サイズをネイティブ解像度バケットに量子化する
    /// </summary>
    static float QuantizeFontSize(float requestedSize);

    /// <summary>
    /// 初期化
    /// </summary>
    void Initialize();

    /// <summary>
    /// 終了処理
    /// </summary>
    void Finalize();

    /// <summary>
    /// フレーム毎更新
    /// </summary>
    void Update();

    /// <summary>
    /// フォントファイルを同期的に読み込む
    /// </summary>
    void LoadFont(const std::string& fontName, const std::string& filePath, float pixelHeight);

    /// <summary>
    /// フォントファイルをバックグラウンドスレッドで非同期に読み込む
    /// </summary>
    void LoadFontAsync(const std::string& fontName, const std::string& filePath, float pixelHeight);

    /// <summary>
    /// 複数フォントをCPU全コアで並列・非同期に一括ロード・基礎文字プリベイクする
    /// </summary>
    void LoadFontsParallel(const std::vector<FontLoadRequest>& requests);

    /// <summary>
    /// 指定フォントのロードが完了しているか判定
    /// </summary>
    bool IsFontLoaded(const std::string& fontName) const;

    /// <summary>
    /// 未完了の非同期フォントロードタスクの完了を待機
    /// </summary>
    void WaitForAllPendingFonts();

    /// <summary>
    /// 登録済みのフォント情報を取得する（ミュータブル）
    /// </summary>
    CharacterInfo* GetFont(const std::string& fontName);

    /// <summary>
    /// 登録済みのフォント文字情報を取得する
    /// </summary>
    const CharacterInfo* GetCharacterInfo(const std::string& fontName) const;

    /// <summary>
    /// 指定フォント・量子化サイズでのグリフを取得し、未キャッシュならオンデマンドで生成・転送予約する
    /// </summary>
    const GlyphInfo* GetOrCreateGlyph(CharacterInfo* font, char32_t codepoint, float bucketSize);

    /// <summary>
    /// 予約されている未転送グリフ矩形をコマンドリスト上で一括GPUアップロードする
    /// </summary>
    void FlushGlyphUploads(DirectXCommon* dxCommon);

    /// <summary>
    /// 任意のUTF-8文字列を事前にラスタライズしてキャッシュへ登録する
    /// </summary>
    void PrewarmText(const std::string& fontName, const std::string& utf8Text, float fontSize);

    /// <summary>
    /// 登録済みの全フォント名を取得する
    /// </summary>
    std::vector<std::string> GetFontNames() const;

private:
    struct PendingGlyphUpload {
        CharacterInfo* font = nullptr;
        size_t pageIndex = 0;
        uint32_t dstX = 0;
        uint32_t dstY = 0;
        uint32_t width = 0;
        uint32_t height = 0;
        std::vector<uint32_t> rgbaPixels;
    };

    FontManager() = default;
    ~FontManager() = default;
    FontManager(const FontManager&) = delete;
    FontManager& operator=(const FontManager&) = delete;

    static FontRasterResult RasterizeFontInternal(const std::string& fontName, const std::string& filePath, float pixelHeight);
    static void RasterizeSingleGlyph(
        const stbtt_fontinfo& fontInfo,
        int glyphIndex,
        float bucketSize,
        GlyphInfo& outGlyph,
        std::vector<uint32_t>& outPaddedRgba,
        uint32_t& outPaddedW,
        uint32_t& outPaddedH
    );

    void CommitFontResult(FontRasterResult&& res);
    bool AllocateNewAtlasPage(CharacterInfo& font, uint32_t minWidth = 2048, uint32_t minHeight = 2048);
    static bool TryAllocateSlot(AtlasPage& page, uint32_t allocW, uint32_t allocH, uint32_t& outX, uint32_t& outY);
    const GlyphInfo* PackAndQueueGlyph(
        CharacterInfo& font,
        char32_t codepoint,
        uint16_t bucketKey,
        GlyphInfo glyph,
        std::vector<uint32_t>&& paddedRgba,
        uint32_t paddedW,
        uint32_t paddedH
    );

    mutable std::mutex fontsMutex_;
    std::unordered_map<std::string, std::unique_ptr<CharacterInfo>> fonts_;
    std::vector<PendingGlyphUpload> pendingUploads_;

    // 非同期ロード中のフューチャータスクリスト
    std::vector<std::future<FontRasterResult>> pendingFontFutures_;
};
} // namespace dawnEngine
