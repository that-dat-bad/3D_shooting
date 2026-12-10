#include "FontManager.h"

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "../../../external/imgui/imstb_truetype.h"

#include "../System/DirectXCommon.h"
#include "../System/TextureManager.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace dawnEngine {

namespace {
constexpr uint32_t kDefaultAtlasSize = 2048;
constexpr uint32_t kMaxShelfHeightWaste = 12;
constexpr float kSizeBuckets[] = { 10.0f, 12.0f, 14.0f, 16.0f, 20.0f, 24.0f, 32.0f, 48.0f, 64.0f, 96.0f, 128.0f };

size_t AlignUp(size_t value, size_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

char32_t DecodeUtf8Step(const std::string& text, size_t& i) {
    unsigned char c = static_cast<unsigned char>(text[i]);
    if (c <= 0x7F) {
        i += 1;
        return static_cast<char32_t>(c);
    }
    if ((c & 0xE0) == 0xC0) {
        if (i + 1 >= text.length()) { i = text.length(); return 0; }
        char32_t cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3F);
        i += 2;
        return cp;
    }
    if ((c & 0xF0) == 0xE0) {
        if (i + 2 >= text.length()) { i = text.length(); return 0; }
        char32_t cp = ((c & 0x0F) << 12) | ((static_cast<unsigned char>(text[i + 1]) & 0x3F) << 6) | (static_cast<unsigned char>(text[i + 2]) & 0x3F);
        i += 3;
        return cp;
    }
    if ((c & 0xF8) == 0xF0) {
        if (i + 3 >= text.length()) { i = text.length(); return 0; }
        char32_t cp = ((c & 0x07) << 18) | ((static_cast<unsigned char>(text[i + 1]) & 0x3F) << 12) | ((static_cast<unsigned char>(text[i + 2]) & 0x3F) << 6) | (static_cast<unsigned char>(text[i + 3]) & 0x3F);
        i += 4;
        return cp;
    }
    i += 1;
    return 0;
}
} // namespace

FontManager* FontManager::GetInstance() {
    static FontManager instance;
    return &instance;
}

float FontManager::QuantizeFontSize(float requestedSize) {
    for (float b : kSizeBuckets) {
        if (requestedSize <= b + 0.01f) {
            return b;
        }
    }
    return 128.0f;
}

void FontManager::Initialize() {
}

void FontManager::Finalize() {
    WaitForAllPendingFonts();
    std::lock_guard<std::mutex> lock(fontsMutex_);
    pendingUploads_.clear();
    fonts_.clear();
}

void FontManager::Update() {
    if (pendingFontFutures_.empty()) { return; }

    for (auto it = pendingFontFutures_.begin(); it != pendingFontFutures_.end(); ) {
        if (it->wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
            FontRasterResult res = it->get();
            if (res.success) {
                CommitFontResult(std::move(res));
            }
            it = pendingFontFutures_.erase(it);
        } else {
            ++it;
        }
    }
}

void FontManager::RasterizeSingleGlyph(
    const stbtt_fontinfo& fontInfo,
    int glyphIndex,
    float bucketSize,
    GlyphInfo& outGlyph,
    std::vector<uint32_t>& outPaddedRgba,
    uint32_t& outPaddedW,
    uint32_t& outPaddedH) {

    const float scale = stbtt_ScaleForPixelHeight(&fontInfo, bucketSize);

    int advance = 0;
    int lsb = 0;
    stbtt_GetGlyphHMetrics(&fontInfo, glyphIndex, &advance, &lsb);

    int ix0 = 0, iy0 = 0, ix1 = 0, iy1 = 0;
    stbtt_GetGlyphBitmapBox(&fontInfo, glyphIndex, scale, scale, &ix0, &iy0, &ix1, &iy1);

    outGlyph.xadvance = scale * static_cast<float>(advance);
    outGlyph.xoff = static_cast<float>(ix0);
    outGlyph.yoff = static_cast<float>(iy0);
    outGlyph.isMissing = false;

    const int w = ix1 - ix0;
    const int h = iy1 - iy0;
    if (w <= 0 || h <= 0) {
        outGlyph.hasBitmap = false;
        outPaddedW = 0;
        outPaddedH = 0;
        outPaddedRgba.clear();
        return;
    }

    std::vector<unsigned char> alphaBuf(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    stbtt_MakeGlyphBitmap(&fontInfo, alphaBuf.data(), w, h, w, scale, scale, glyphIndex);

    // 周囲1pxの透明白 (0x00FFFFFF) パディングを付与してバイリニア補間時の黒縁・隣接文字にじみを防ぐ
    outPaddedW = static_cast<uint32_t>(w + 2);
    outPaddedH = static_cast<uint32_t>(h + 2);
    outPaddedRgba.assign(static_cast<size_t>(outPaddedW) * static_cast<size_t>(outPaddedH), 0x00FFFFFFu);

    for (int y = 0; y < h; ++y) {
        const unsigned char* srcRow = &alphaBuf[static_cast<size_t>(y) * static_cast<size_t>(w)];
        uint32_t* dstRow = &outPaddedRgba[static_cast<size_t>(y + 1) * static_cast<size_t>(outPaddedW) + 1];
        for (int x = 0; x < w; ++x) {
            dstRow[x] = (static_cast<uint32_t>(srcRow[x]) << 24) | 0x00FFFFFFu;
        }
    }

    outGlyph.hasBitmap = true;
}

FontRasterResult FontManager::RasterizeFontInternal(const std::string& fontName, const std::string& filePath, float pixelHeight) {
    FontRasterResult result;
    result.fontName = fontName;
    result.filePath = filePath;
    result.pixelHeight = pixelHeight;
    result.success = false;

    std::ifstream file(filePath, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return result;
    }
    std::streamsize size = file.tellg();
    if (size <= 0) {
        return result;
    }
    file.seekg(0, std::ios::beg);
    result.ttfBuffer.resize(static_cast<size_t>(size));
    if (!file.read(reinterpret_cast<char*>(result.ttfBuffer.data()), size)) {
        result.ttfBuffer.clear();
        return result;
    }

    stbtt_fontinfo fontInfo{};
    int fontOffset = stbtt_GetFontOffsetForIndex(result.ttfBuffer.data(), 0);
    if (fontOffset < 0 || !stbtt_InitFont(&fontInfo, result.ttfBuffer.data(), fontOffset)) {
        result.ttfBuffer.clear();
        return result;
    }

    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&fontInfo, &ascent, &descent, &lineGap);
    float vScale = stbtt_ScaleForPixelHeight(&fontInfo, pixelHeight);
    result.ascent = static_cast<float>(ascent) * vScale;
    result.descent = static_cast<float>(descent) * vScale;
    result.lineGap = static_cast<float>(lineGap) * vScale;

    // 起動時に多用される基礎文字のみ軽量プリベイク（漢字・特殊記号は描画時オンデマンド生成）
    std::vector<float> asciiBuckets = { 12.0f, 16.0f, QuantizeFontSize(pixelHeight) };
    std::sort(asciiBuckets.begin(), asciiBuckets.end());
    asciiBuckets.erase(std::unique(asciiBuckets.begin(), asciiBuckets.end()), asciiBuckets.end());

    result.prebakedGlyphs.reserve(95 * asciiBuckets.size() + 256);

    for (float bucket : asciiBuckets) {
        const uint16_t bucketKey = static_cast<uint16_t>(bucket);
        for (int cp = 32; cp <= 126; ++cp) {
            int glyphIndex = stbtt_FindGlyphIndex(&fontInfo, cp);
            if (glyphIndex == 0) { continue; }
            PrebakedGlyph item{};
            item.codepoint = static_cast<char32_t>(cp);
            item.bucketSize = bucketKey;
            RasterizeSingleGlyph(fontInfo, glyphIndex, bucket, item.glyph, item.paddedRgba, item.paddedWidth, item.paddedHeight);
            result.prebakedGlyphs.push_back(std::move(item));
        }
    }

    auto prebakeRange = [&](int startCp, int endCp, float bucket) {
        const uint16_t bucketKey = static_cast<uint16_t>(bucket);
        for (int cp = startCp; cp <= endCp; ++cp) {
            int glyphIndex = stbtt_FindGlyphIndex(&fontInfo, cp);
            if (glyphIndex == 0) { continue; }
            PrebakedGlyph item{};
            item.codepoint = static_cast<char32_t>(cp);
            item.bucketSize = bucketKey;
            RasterizeSingleGlyph(fontInfo, glyphIndex, bucket, item.glyph, item.paddedRgba, item.paddedWidth, item.paddedHeight);
            result.prebakedGlyphs.push_back(std::move(item));
        }
    };

    // 日本語フォントのみひらがな・カタカナ・句読点を16pxでプリベイク（非対応フォントでは即スキップ）
    prebakeRange(0x3000, 0x303F, 16.0f);
    prebakeRange(0x3040, 0x309F, 16.0f);
    prebakeRange(0x30A0, 0x30FF, 16.0f);

    result.success = true;
    return result;
}

bool FontManager::AllocateNewAtlasPage(CharacterInfo& font, uint32_t minWidth, uint32_t minHeight) {
    const uint32_t pageW = (std::max)(kDefaultAtlasSize, minWidth);
    const uint32_t pageH = (std::max)(kDefaultAtlasSize, minHeight);

    AtlasPage page;
    page.width = pageW;
    page.height = pageH;
    page.textureName = font.fontName + "_Atlas_" + std::to_string(font.pages.size());
    page.currentState = D3D12_RESOURCE_STATE_COPY_DEST;
    page.textureIndex = TextureManager::GetInstance()->CreateDynamicTexture(
        page.textureName,
        pageW,
        pageH,
        DXGI_FORMAT_R8G8B8A8_UNORM,
        D3D12_RESOURCE_STATE_COPY_DEST
    );
    page.resource = TextureManager::GetInstance()->GetResource(page.textureName);

    font.pages.push_back(std::move(page));
    return true;
}

bool FontManager::TryAllocateSlot(AtlasPage& page, uint32_t allocW, uint32_t allocH, uint32_t& outX, uint32_t& outY) {
    if (allocW > page.width || allocH > page.height) {
        return false;
    }

    int bestShelfIdx = -1;
    uint32_t bestWaste = UINT32_MAX;

    for (size_t i = 0; i < page.shelves.size(); ++i) {
        const AtlasShelf& shelf = page.shelves[i];
        if (shelf.height >= allocH && (shelf.height - allocH) <= kMaxShelfHeightWaste) {
            if (shelf.cursorX + allocW <= page.width) {
                uint32_t waste = shelf.height - allocH;
                if (waste < bestWaste) {
                    bestWaste = waste;
                    bestShelfIdx = static_cast<int>(i);
                    if (waste == 0) { break; }
                }
            }
        }
    }

    if (bestShelfIdx >= 0) {
        AtlasShelf& shelf = page.shelves[static_cast<size_t>(bestShelfIdx)];
        outX = shelf.cursorX;
        outY = shelf.y;
        shelf.cursorX += allocW;
        return true;
    }

    if (page.nextShelfY + allocH <= page.height) {
        AtlasShelf newShelf{};
        newShelf.y = page.nextShelfY;
        newShelf.height = allocH;
        newShelf.cursorX = allocW;
        outX = 0;
        outY = newShelf.y;
        page.nextShelfY += allocH;
        page.shelves.push_back(newShelf);
        return true;
    }

    return false;
}

const GlyphInfo* FontManager::PackAndQueueGlyph(
    CharacterInfo& font,
    char32_t codepoint,
    uint16_t bucketKey,
    GlyphInfo glyph,
    std::vector<uint32_t>&& paddedRgba,
    uint32_t paddedW,
    uint32_t paddedH) {

    const GlyphKey key{ codepoint, bucketKey };
    if (!glyph.hasBitmap) {
        auto [it, _] = font.glyphs.insert_or_assign(key, glyph);
        return &it->second;
    }

    uint32_t slotX = 0;
    uint32_t slotY = 0;
    size_t targetPageIndex = 0;
    bool allocated = false;

    for (size_t i = 0; i < font.pages.size(); ++i) {
        if (TryAllocateSlot(font.pages[i], paddedW, paddedH, slotX, slotY)) {
            targetPageIndex = i;
            allocated = true;
            break;
        }
    }

    if (!allocated) {
        AllocateNewAtlasPage(font, paddedW, paddedH);
        targetPageIndex = font.pages.size() - 1;
        bool ok = TryAllocateSlot(font.pages[targetPageIndex], paddedW, paddedH, slotX, slotY);
        assert(ok && "Failed to allocate glyph slot on fresh atlas page");
        if (!ok) {
            glyph.hasBitmap = false;
            glyph.isMissing = true;
            auto [it, _] = font.glyphs.insert_or_assign(key, glyph);
            return &it->second;
        }
    }

    // UV座標は1pxパディングを除いた実グリフ矩形を指す
    glyph.textureIndex = font.pages[targetPageIndex].textureIndex;
    glyph.x0 = static_cast<uint16_t>(slotX + 1);
    glyph.y0 = static_cast<uint16_t>(slotY + 1);
    glyph.x1 = static_cast<uint16_t>(slotX + paddedW - 1);
    glyph.y1 = static_cast<uint16_t>(slotY + paddedH - 1);

    PendingGlyphUpload upload{};
    upload.font = &font;
    upload.pageIndex = targetPageIndex;
    upload.dstX = slotX;
    upload.dstY = slotY;
    upload.width = paddedW;
    upload.height = paddedH;
    upload.rgbaPixels = std::move(paddedRgba);
    pendingUploads_.push_back(std::move(upload));

    auto [it, _] = font.glyphs.insert_or_assign(key, glyph);
    return &it->second;
}

void FontManager::CommitFontResult(FontRasterResult&& res) {
    auto info = std::make_unique<CharacterInfo>();
    info->fontName = std::move(res.fontName);
    info->filePath = std::move(res.filePath);
    info->size = res.pixelHeight;
    info->ascent = res.ascent;
    info->descent = res.descent;
    info->lineGap = res.lineGap;
    info->ttfBuffer = std::move(res.ttfBuffer);

    int fontOffset = stbtt_GetFontOffsetForIndex(info->ttfBuffer.data(), 0);
    if (fontOffset >= 0 && stbtt_InitFont(&info->fontInfo, info->ttfBuffer.data(), fontOffset)) {
        info->fontInfoValid = true;
    }

    AllocateNewAtlasPage(*info);

    for (auto& item : res.prebakedGlyphs) {
        PackAndQueueGlyph(
            *info,
            item.codepoint,
            item.bucketSize,
            item.glyph,
            std::move(item.paddedRgba),
            item.paddedWidth,
            item.paddedHeight
        );
    }

    std::lock_guard<std::mutex> lock(fontsMutex_);
    fonts_[info->fontName] = std::move(info);
}

void FontManager::LoadFont(const std::string& fontName, const std::string& filePath, float pixelHeight) {
    {
        std::lock_guard<std::mutex> lock(fontsMutex_);
        if (fonts_.contains(fontName)) { return; }
    }

    FontRasterResult res = RasterizeFontInternal(fontName, filePath, pixelHeight);
    if (res.success) {
        CommitFontResult(std::move(res));
    }
}

void FontManager::LoadFontAsync(const std::string& fontName, const std::string& filePath, float pixelHeight) {
    {
        std::lock_guard<std::mutex> lock(fontsMutex_);
        if (fonts_.contains(fontName)) { return; }
    }

    pendingFontFutures_.push_back(
        std::async(std::launch::async, &FontManager::RasterizeFontInternal, fontName, filePath, pixelHeight)
    );
}

void FontManager::LoadFontsParallel(const std::vector<FontLoadRequest>& requests) {
    std::vector<std::future<FontRasterResult>> futures;
    futures.reserve(requests.size());

    for (const auto& req : requests) {
        {
            std::lock_guard<std::mutex> lock(fontsMutex_);
            if (fonts_.contains(req.fontName)) { continue; }
        }
        futures.push_back(
            std::async(std::launch::async, &FontManager::RasterizeFontInternal, req.fontName, req.filePath, req.pixelHeight)
        );
    }

    for (auto& fut : futures) {
        FontRasterResult res = fut.get();
        if (res.success) {
            CommitFontResult(std::move(res));
        }
    }
}

bool FontManager::IsFontLoaded(const std::string& fontName) const {
    std::lock_guard<std::mutex> lock(fontsMutex_);
    return fonts_.contains(fontName);
}

void FontManager::WaitForAllPendingFonts() {
    for (auto& fut : pendingFontFutures_) {
        if (fut.valid()) {
            FontRasterResult res = fut.get();
            if (res.success) {
                CommitFontResult(std::move(res));
            }
        }
    }
    pendingFontFutures_.clear();
}

CharacterInfo* FontManager::GetFont(const std::string& fontName) {
    std::lock_guard<std::mutex> lock(fontsMutex_);
    auto it = fonts_.find(fontName);
    if (it != fonts_.end()) {
        return it->second.get();
    }
    if (!fonts_.empty()) {
        return fonts_.begin()->second.get();
    }
    return nullptr;
}

const CharacterInfo* FontManager::GetCharacterInfo(const std::string& fontName) const {
    std::lock_guard<std::mutex> lock(fontsMutex_);
    auto it = fonts_.find(fontName);
    if (it != fonts_.end()) {
        return it->second.get();
    }
    if (!fonts_.empty()) {
        return fonts_.begin()->second.get();
    }
    return nullptr;
}

const GlyphInfo* FontManager::GetOrCreateGlyph(CharacterInfo* font, char32_t codepoint, float bucketSize) {
    if (!font) { return nullptr; }

    const float quantized = QuantizeFontSize(bucketSize);
    const uint16_t bucketKey = static_cast<uint16_t>(quantized);
    const GlyphKey key{ codepoint, bucketKey };

    auto existing = font->glyphs.find(key);
    if (existing != font->glyphs.end()) {
        return &existing->second;
    }

    // 制御文字は描画不要かつ再検索不要としてキャッシュ
    if (codepoint < 0x20) {
        GlyphInfo ctrl{};
        ctrl.isMissing = true;
        auto [it, _] = font->glyphs.insert_or_assign(key, ctrl);
        return &it->second;
    }

    int glyphIndex = font->fontInfoValid ? stbtt_FindGlyphIndex(&font->fontInfo, static_cast<int>(codepoint)) : 0;
    const stbtt_fontinfo* sourceFontInfo = &font->fontInfo;

    // 指定フォントに未収録の文字（例: Consolas に日本語が混在した場合など）は他のロード済み日本語フォントへ自動フォールバック
    if (glyphIndex == 0) {
        static const char* kFallbackOrder[] = { "HackGen", "TitleJp", "Roboto", "HackGenRegular", "HackGenConsole" };
        for (const char* fallbackName : kFallbackOrder) {
            auto fbIt = fonts_.find(fallbackName);
            if (fbIt != fonts_.end() && fbIt->second.get() != font && fbIt->second->fontInfoValid) {
                int candidate = stbtt_FindGlyphIndex(&fbIt->second->fontInfo, static_cast<int>(codepoint));
                if (candidate != 0) {
                    glyphIndex = candidate;
                    sourceFontInfo = &fbIt->second->fontInfo;
                    break;
                }
            }
        }
        if (glyphIndex == 0) {
            for (const auto& [_, other] : fonts_) {
                if (other.get() != font && other->fontInfoValid) {
                    int candidate = stbtt_FindGlyphIndex(&other->fontInfo, static_cast<int>(codepoint));
                    if (candidate != 0) {
                        glyphIndex = candidate;
                        sourceFontInfo = &other->fontInfo;
                        break;
                    }
                }
            }
        }
    }

    if (glyphIndex == 0) {
        GlyphInfo missing{};
        missing.isMissing = true;
        auto [it, _] = font->glyphs.insert_or_assign(key, missing);
        return &it->second;
    }

    GlyphInfo newGlyph{};
    std::vector<uint32_t> paddedRgba;
    uint32_t paddedW = 0;
    uint32_t paddedH = 0;
    RasterizeSingleGlyph(*sourceFontInfo, glyphIndex, quantized, newGlyph, paddedRgba, paddedW, paddedH);

    return PackAndQueueGlyph(*font, codepoint, bucketKey, newGlyph, std::move(paddedRgba), paddedW, paddedH);
}

void FontManager::FlushGlyphUploads(DirectXCommon* dxCommon) {
    if (!dxCommon || pendingUploads_.empty()) {
        return;
    }

    ID3D12GraphicsCommandList* commandList = dxCommon->GetCommandList();
    if (!commandList) {
        return;
    }

    struct UploadPlacement {
        size_t offset = 0;
        UINT rowPitch = 0;
    };

    std::vector<UploadPlacement> placements(pendingUploads_.size());
    size_t totalUploadBytes = 0;

    for (size_t i = 0; i < pendingUploads_.size(); ++i) {
        const PendingGlyphUpload& up = pendingUploads_[i];
        const UINT rowPitch = static_cast<UINT>(AlignUp(static_cast<size_t>(up.width) * sizeof(uint32_t), D3D12_TEXTURE_DATA_PITCH_ALIGNMENT));
        const size_t offset = AlignUp(totalUploadBytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
        placements[i].offset = offset;
        placements[i].rowPitch = rowPitch;
        totalUploadBytes = offset + static_cast<size_t>(rowPitch) * static_cast<size_t>(up.height);
    }

    if (totalUploadBytes == 0) {
        pendingUploads_.clear();
        return;
    }

    Microsoft::WRL::ComPtr<ID3D12Resource> uploadBuffer = dxCommon->CreateBufferResource(totalUploadBytes);
    uint8_t* mappedPtr = nullptr;
    HRESULT hr = uploadBuffer->Map(0, nullptr, reinterpret_cast<void**>(&mappedPtr));
    assert(SUCCEEDED(hr));
    if (FAILED(hr) || !mappedPtr) {
        return;
    }

    for (size_t i = 0; i < pendingUploads_.size(); ++i) {
        const PendingGlyphUpload& up = pendingUploads_[i];
        const UploadPlacement& pl = placements[i];
        const size_t srcRowBytes = static_cast<size_t>(up.width) * sizeof(uint32_t);
        for (uint32_t y = 0; y < up.height; ++y) {
            std::memcpy(
                mappedPtr + pl.offset + static_cast<size_t>(y) * pl.rowPitch,
                &up.rgbaPixels[static_cast<size_t>(y) * up.width],
                srcRowBytes
            );
        }
    }
    uploadBuffer->Unmap(0, nullptr);

    // 影響する全アトラスページを重複なしで収集
    std::vector<std::pair<CharacterInfo*, size_t>> touchedPages;
    touchedPages.reserve(8);
    for (const PendingGlyphUpload& up : pendingUploads_) {
        std::pair<CharacterInfo*, size_t> key{ up.font, up.pageIndex };
        if (std::find(touchedPages.begin(), touchedPages.end(), key) == touchedPages.end()) {
            touchedPages.push_back(key);
        }
    }

    std::vector<D3D12_RESOURCE_BARRIER> preBarriers;
    preBarriers.reserve(touchedPages.size());
    for (const auto& [font, pageIdx] : touchedPages) {
        AtlasPage& page = font->pages[pageIdx];
        if (page.currentState != D3D12_RESOURCE_STATE_COPY_DEST) {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = page.resource.Get();
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = page.currentState;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
            preBarriers.push_back(barrier);
            page.currentState = D3D12_RESOURCE_STATE_COPY_DEST;
        }
    }
    if (!preBarriers.empty()) {
        commandList->ResourceBarrier(static_cast<UINT>(preBarriers.size()), preBarriers.data());
    }

    for (size_t i = 0; i < pendingUploads_.size(); ++i) {
        const PendingGlyphUpload& up = pendingUploads_[i];
        const UploadPlacement& pl = placements[i];
        AtlasPage& page = up.font->pages[up.pageIndex];

        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = page.resource.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.SubresourceIndex = 0;

        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = uploadBuffer.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint.Offset = pl.offset;
        src.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        src.PlacedFootprint.Footprint.Width = up.width;
        src.PlacedFootprint.Footprint.Height = up.height;
        src.PlacedFootprint.Footprint.Depth = 1;
        src.PlacedFootprint.Footprint.RowPitch = pl.rowPitch;

        commandList->CopyTextureRegion(&dst, up.dstX, up.dstY, 0, &src, nullptr);
    }

    std::vector<D3D12_RESOURCE_BARRIER> postBarriers;
    postBarriers.reserve(touchedPages.size());
    for (const auto& [font, pageIdx] : touchedPages) {
        AtlasPage& page = font->pages[pageIdx];
        if (page.currentState != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = page.resource.Get();
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = page.currentState;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            postBarriers.push_back(barrier);
            page.currentState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        }
    }
    if (!postBarriers.empty()) {
        commandList->ResourceBarrier(static_cast<UINT>(postBarriers.size()), postBarriers.data());
    }

    dxCommon->DeferReleaseForCurrentFrame(std::move(uploadBuffer));
    pendingUploads_.clear();
}

void FontManager::PrewarmText(const std::string& fontName, const std::string& utf8Text, float fontSize) {
    CharacterInfo* font = GetFont(fontName);
    if (!font || fontSize <= 0.0f) { return; }

    const float bucket = QuantizeFontSize(fontSize);
    for (size_t i = 0; i < utf8Text.length(); ) {
        char32_t cp = DecodeUtf8Step(utf8Text, i);
        if (cp != 0) {
            GetOrCreateGlyph(font, cp, bucket);
        }
    }
}

std::vector<std::string> FontManager::GetFontNames() const {
    std::lock_guard<std::mutex> lock(fontsMutex_);
    std::vector<std::string> names;
    names.reserve(fonts_.size());
    for (const auto& [name, _] : fonts_) {
        names.push_back(name);
    }
    return names;
}
} // namespace dawnEngine
