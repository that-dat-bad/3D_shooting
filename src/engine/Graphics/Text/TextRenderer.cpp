#include "TextRenderer.h"
#include "FontManager.h"
#include "../Sprite/SpriteCommon.h"
#include "../../Game/System/BenchmarkConfig.h"
#include <chrono>
#include <cmath>

namespace dawnEngine {

namespace {
char32_t DecodeNextUtf8(const std::string& text, size_t& i) {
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

TextRenderer* TextRenderer::GetInstance() {
    static TextRenderer instance;
    return &instance;
}

void TextRenderer::Initialize(SpriteCommon* spriteCommon) {
    spriteCommon_ = spriteCommon;
    usedSpriteCount_ = 0;
}

void TextRenderer::Finalize() {
    spritePool_.clear();
}

void TextRenderer::PrewarmPool(size_t count) {
    if (!spriteCommon_) { return; }
#if BENCHMARK_DISABLE_PREWARM
    Benchmark::Log("[Benchmark:TextRenderer] PrewarmPool DISABLED -> Skipping pre-allocation. (Dynamic allocations will occur during rendering)");
    return;
#else
    auto start = std::chrono::high_resolution_clock::now();
    size_t prevCount = spritePool_.size();
    while (spritePool_.size() < count) {
        auto sprite = std::make_unique<Sprite>();
        sprite->Initialize(spriteCommon_, "");
        spritePool_.push_back(std::move(sprite));
    }
    auto end = std::chrono::high_resolution_clock::now();
    double timeMs = std::chrono::duration<double, std::milli>(end - start).count();
    char buf[256];
    sprintf_s(buf, "[Benchmark:TextRenderer] PrewarmPool ENABLED -> Pre-allocated %zu sprites (total %zu) in %.2f ms (Zero-Allocation ready)", count > prevCount ? count - prevCount : size_t(0), spritePool_.size(), timeMs);
    Benchmark::Log(buf);
#endif
}

Sprite* TextRenderer::GetNextSprite() {
    if (usedSpriteCount_ >= spritePool_.size()) {
        auto start = std::chrono::high_resolution_clock::now();
        auto sprite = std::make_unique<Sprite>();
        sprite->Initialize(spriteCommon_, "");
        spritePool_.push_back(std::move(sprite));
        auto end = std::chrono::high_resolution_clock::now();

        dynamicAllocCount_++;
        dynamicAllocTimeMs_ += std::chrono::duration<double, std::milli>(end - start).count();
    }
    return spritePool_[usedSpriteCount_++].get();
}

Vector2 TextRenderer::CalculateTextSize(const std::string& fontName, const std::string& text, float size) {
    if (size <= 0.0f) { return {0.0f, 0.0f}; }

    FontManager* fontManager = FontManager::GetInstance();
    CharacterInfo* info = fontManager->GetFont(fontName);
    if (!info) { return {0.0f, 0.0f}; }

    const float bucketSize = FontManager::QuantizeFontSize(size);
    const float glyphScale = size / bucketSize;
    const float vScale = (info->size > 0.0f) ? (size / info->size) : 1.0f;
    float totalWidth = 0.0f;

    for (size_t i = 0; i < text.length(); ) {
        char32_t codepoint = DecodeNextUtf8(text, i);
        if (codepoint == 0) { continue; }

        const GlyphInfo* glyph = fontManager->GetOrCreateGlyph(info, codepoint, bucketSize);
        if (glyph && !glyph->isMissing) {
            totalWidth += glyph->xadvance * glyphScale;
        } else {
            totalWidth += (codepoint > 0x7F) ? size : (size * 0.5f);
        }
    }
    float fontHeight = (info->ascent - info->descent) * vScale;
    if (fontHeight <= 0.0f) { fontHeight = size; }
    return {totalWidth, fontHeight};
}

void TextRenderer::Print(const std::string& fontName, const std::string& text, float x, float y, float size, const Vector4& color, const Vector2& anchorPoint) {
    if (size <= 0.001f || text.empty()) { return; }

    FontManager* fontManager = FontManager::GetInstance();
    CharacterInfo* info = fontManager->GetFont(fontName);
    if (!info) { return; }

    const float bucketSize = FontManager::QuantizeFontSize(size);
    const float glyphScale = size / bucketSize;
    const float vScale = (info->size > 0.0f) ? (size / info->size) : 1.0f;

    // anchorPoint.x が 0.0f の場合はテキスト幅の事前計算をスキップして高速化
    float startX = x;
    if (std::abs(anchorPoint.x) > 0.0001f) {
        Vector2 textSize = CalculateTextSize(fontName, text, size);
        startX = x - textSize.x * anchorPoint.x;
    }

    // アンカーに応じたベースライン位置の計算
    float scaledAscent = info->ascent * vScale;
    float scaledDescent = info->descent * vScale;
    float startY = y + scaledAscent * (1.0f - anchorPoint.y) + scaledDescent * anchorPoint.y;

    for (size_t i = 0; i < text.length(); ) {
        char32_t codepoint = DecodeNextUtf8(text, i);
        if (codepoint == 0) { continue; }

        const GlyphInfo* glyph = fontManager->GetOrCreateGlyph(info, codepoint, bucketSize);
        if (glyph && !glyph->isMissing) {
            if (glyph->hasBitmap) {
                const float glyphW = static_cast<float>(glyph->x1 - glyph->x0);
                const float glyphH = static_cast<float>(glyph->y1 - glyph->y0);

                const float xpos = std::round(startX + glyph->xoff * glyphScale);
                const float ypos = std::round(startY + glyph->yoff * glyphScale);
                const bool isNative = std::abs(glyphScale - 1.0f) < 0.001f;
                const float width = isNative ? glyphW : (glyphW * glyphScale);
                const float height = isNative ? glyphH : (glyphH * glyphScale);

                Sprite* sprite = GetNextSprite();
                sprite->SetTextureIndex(glyph->textureIndex);

                // テクスチャのピクセル座標指定
                sprite->SetTextureLeftTop({static_cast<float>(glyph->x0), static_cast<float>(glyph->y0)});
                sprite->SetTextureSize({glyphW, glyphH});

                // 描画サイズと位置
                sprite->SetSize({width, height});
                sprite->SetPosition({xpos, ypos});
                sprite->SetAnchorPoint({0.0f, 0.0f}); // 左上基準
                sprite->SetColor(color);

                sprite->Update();
            }

            // 次の文字へ進める
            startX += glyph->xadvance * glyphScale;
        } else {
            // 未登録文字または特殊スペース時の文字送りフォールバック
            float adv = (codepoint > 0x7F) ? size : (size * 0.5f);
            startX += adv;
        }
    }
}

void TextRenderer::Flush() {
    if (flushedSpriteCount_ < usedSpriteCount_) {
        if (spriteCommon_) {
            FontManager::GetInstance()->FlushGlyphUploads(spriteCommon_->GetDirectXCommon());
        }
        for (uint32_t i = flushedSpriteCount_; i < usedSpriteCount_; ++i) {
            spritePool_[i]->Draw();
        }
        flushedSpriteCount_ = usedSpriteCount_;
    }
}

void TextRenderer::Draw() {
    Flush();

    // ベンチマークログ出力
    if (dynamicAllocCount_ > 0) {
        char buf[256];
        sprintf_s(buf, "[Benchmark:TextRenderer] Dynamic Allocations: %u sprites (Hitch / D3D12 Spike: %.2f ms)", dynamicAllocCount_, dynamicAllocTimeMs_);
        Benchmark::Log(buf);
        dynamicAllocCount_ = 0;
        dynamicAllocTimeMs_ = 0.0;
    }

    usedSpriteCount_ = 0; // 次のフレーム用にリセット
    flushedSpriteCount_ = 0;
}
} // namespace dawnEngine
