#include "InfoUI.h"
#include <cstdio>
#include <cmath>
using namespace dawnEngine;

void InfoUI::SetupTextElement(UIText& textElem, const std::string& initialText) {
	textElem.Initialize(InfoUIDefaults::kFontName, initialText, InfoUIDefaults::kFontSize);
	textElem.SetAnchorPoint({ 0.0f, 0.0f });
	textElem.SetColor(InfoUIDefaults::kTextColor);
	// 会話UIと完全同一の2層ソフトドロップシャドウを適用
	textElem.SetDualDropShadow(
		true,
		InfoUIDefaults::kInnerShadowOffset,
		InfoUIDefaults::kInnerShadowColor,
		InfoUIDefaults::kOuterShadowOffset,
		InfoUIDefaults::kOuterShadowColor
	);
}

void InfoUI::Initialize(SpriteCommon* spriteCommon) {
	spriteCommon_ = spriteCommon;
	isVisible_ = true;

	// 既存の文字UIクラス UIText を初期化し、会話UI風2層ソフトドロップシャドウを流用設定
	SetupTextElement(labelThrottle_, "出力");
	SetupTextElement(valThrottle_, "0 %");

	SetupTextElement(labelSpeed_, "速度");
	SetupTextElement(valSpeed_, "0 km/h");

	SetupTextElement(labelAlt_, "海抜高度");
	SetupTextElement(valAlt_, "0 m");

	SetupTextElement(labelRalt_, "対地高度");
	SetupTextElement(valRalt_, "0 m");

	SetupTextElement(labelAmmo_, "機関砲");
	SetupTextElement(valAmmo_, "0");

	SetupTextElement(labelMissile_, "ミサイル");
	SetupTextElement(valMissile_, "0 / 0");

	SetupTextElement(labelFlap_, "フラップ");
	SetupTextElement(valFlap_, "収納");

	SetupTextElement(labelAirBrake_, "ブレーキ");
	SetupTextElement(valAirBrake_, "収納");

	SetupTextElement(labelGear_, "ギア");
	SetupTextElement(valGear_, "収納");

	SetupTextElement(labelAoALimiter_, "姿勢制御");
	SetupTextElement(valAoALimiter_, "FBW");

	SetupTextElement(labelDragChute_, "シュート");
	SetupTextElement(valDragChute_, "待機");
}

void InfoUI::SetVisible(bool visible) {
	isVisible_ = visible;
	labelThrottle_.SetVisible(visible);
	valThrottle_.SetVisible(visible);
	labelSpeed_.SetVisible(visible);
	valSpeed_.SetVisible(visible);
	labelAlt_.SetVisible(visible);
	valAlt_.SetVisible(visible);
	labelRalt_.SetVisible(visible);
	valRalt_.SetVisible(visible);
	labelAmmo_.SetVisible(visible);
	valAmmo_.SetVisible(visible);
	labelMissile_.SetVisible(visible);
	valMissile_.SetVisible(visible);
	labelFlap_.SetVisible(visible);
	valFlap_.SetVisible(visible);
	labelAirBrake_.SetVisible(visible);
	valAirBrake_.SetVisible(visible);
	labelGear_.SetVisible(visible);
	valGear_.SetVisible(visible);
	labelAoALimiter_.SetVisible(visible);
	valAoALimiter_.SetVisible(visible);
	labelDragChute_.SetVisible(visible);
	valDragChute_.SetVisible(visible);
}

void InfoUI::Update(float dt, const FlightInfoUIData& data) {
	(void)dt;
	data_ = data;

	if (!isVisible_ || data_.alpha <= 0.001f) {
		return;
	}

	const float screenH = data_.screenHeight > 0.0f ? data_.screenHeight : InfoUIDefaults::kReferenceScreenHeight;
	const float scale = std::clamp(
		screenH / InfoUIDefaults::kReferenceScreenHeight,
		InfoUIDefaults::kMinResolutionScale,
		InfoUIDefaults::kMaxResolutionScale);

	const float baseX = InfoUIDefaults::kMarginLeft * scale;
	float currentY = InfoUIDefaults::kMarginTop * scale;
	const float fontSize = InfoUIDefaults::kFontSize * scale;
	const float lineSpacing = InfoUIDefaults::kLineSpacing * scale;
	const float valueOffsetX = InfoUIDefaults::kValueColumnOffset * scale;
	const float valueX = baseX + valueOffsetX;

	const float currentAlpha = std::clamp(data_.alpha, 0.0f, 1.0f);
	Vector4 baseTextColor = InfoUIDefaults::kTextColor;
	baseTextColor.w *= currentAlpha;

	// -------------------------------------------------------------
	// 1. エンジン出力
	// -------------------------------------------------------------
	{
		const int throttlePct = static_cast<int>(std::round(data_.throttle * InfoUIDefaults::kThrottlePercentScale));
		const bool isWep = data_.isWepActive || (data_.throttle > data_.normalThrottleLimit + 0.005f);

		Vector4 valCol = isWep ? InfoUIDefaults::kWepColor : baseTextColor;
		valCol.w *= currentAlpha;

		char valBuf[32];
		if (isWep) {
			std::snprintf(valBuf, sizeof(valBuf), "WEP %d %%", throttlePct);
		} else {
			std::snprintf(valBuf, sizeof(valBuf), "%d %%", (std::max)(0, throttlePct));
		}

		labelThrottle_.SetPosition({ baseX, currentY });
		labelThrottle_.SetFontSize(fontSize);
		labelThrottle_.SetColor(baseTextColor);

		valThrottle_.SetText(valBuf);
		valThrottle_.SetPosition({ valueX, currentY });
		valThrottle_.SetFontSize(fontSize);
		valThrottle_.SetColor(valCol);

		currentY += lineSpacing;
	}

	// -------------------------------------------------------------
	// 2. 速度
	// -------------------------------------------------------------
	{
		const int speedKmh = static_cast<int>(std::round(data_.speed * InfoUIDefaults::kMpsToKmh));
		char valBuf[32];
		std::snprintf(valBuf, sizeof(valBuf), "%d km/h", (std::max)(0, speedKmh));

		labelSpeed_.SetPosition({ baseX, currentY });
		labelSpeed_.SetFontSize(fontSize);
		labelSpeed_.SetColor(baseTextColor);

		valSpeed_.SetText(valBuf);
		valSpeed_.SetPosition({ valueX, currentY });
		valSpeed_.SetFontSize(fontSize);
		valSpeed_.SetColor(baseTextColor);

		currentY += lineSpacing;
	}

	// -------------------------------------------------------------
	// 3. 絶対高度
	// -------------------------------------------------------------
	{
		const int altM = static_cast<int>(std::round(data_.absoluteAltitude));
		char valBuf[32];
		std::snprintf(valBuf, sizeof(valBuf), "%d m", altM);

		labelAlt_.SetPosition({ baseX, currentY });
		labelAlt_.SetFontSize(fontSize);
		labelAlt_.SetColor(baseTextColor);

		valAlt_.SetText(valBuf);
		valAlt_.SetPosition({ valueX, currentY });
		valAlt_.SetFontSize(fontSize);
		valAlt_.SetColor(baseTextColor);

		currentY += lineSpacing;
	}

	// -------------------------------------------------------------
	// 4. 相対高度
	// -------------------------------------------------------------
	{
		const int raltM = static_cast<int>(std::round((std::max)(0.0f, data_.relativeAltitude)));
		char valBuf[48];
		if (!data_.isOnGround && !data_.isBellyOnGround && raltM < 500 && std::fabs(data_.verticalSpeedMps) > 0.4f) {
			std::snprintf(valBuf, sizeof(valBuf), "%d m (%+.1f m/s)", raltM, data_.verticalSpeedMps);
		} else {
			std::snprintf(valBuf, sizeof(valBuf), "%d m", raltM);
		}

		labelRalt_.SetPosition({ baseX, currentY });
		labelRalt_.SetFontSize(fontSize);
		labelRalt_.SetColor(baseTextColor);

		valRalt_.SetText(valBuf);
		valRalt_.SetPosition({ valueX, currentY });
		valRalt_.SetFontSize(fontSize);
		valRalt_.SetColor(baseTextColor);

		currentY += lineSpacing;
	}

	// -------------------------------------------------------------
	// 5. 弾数 - WT画像準拠で空行セクションギャップを挿入
	// -------------------------------------------------------------
	currentY += InfoUIDefaults::kSectionGap * scale;
	const Vector4 activeWeaponCol = { 0.62f, 1.00f, 0.74f, 1.00f * currentAlpha };
	const Vector4 inactiveWeaponCol = { 0.72f, 0.76f, 0.80f, 0.82f * currentAlpha };
	{
		const int currentAmmo = (std::max)(0, data_.currentAmmo);
		const bool isLowAmmo = (data_.maxAmmo > 0 &&
			static_cast<float>(currentAmmo) / static_cast<float>(data_.maxAmmo) <= InfoUIDefaults::kLowAmmoThresholdRatio);

		Vector4 gunLabelCol = !data_.isMissileSelected ? activeWeaponCol : inactiveWeaponCol;
		Vector4 ammoCol = isLowAmmo ? InfoUIDefaults::kLowAmmoColor : gunLabelCol;
		ammoCol.w = isLowAmmo ? currentAlpha : gunLabelCol.w;

		char valBuf[32];
		std::snprintf(valBuf, sizeof(valBuf), "%d", currentAmmo);

		labelAmmo_.SetText(!data_.isMissileSelected ? "> 機関砲" : "  機関砲");
		labelAmmo_.SetPosition({ baseX, currentY });
		labelAmmo_.SetFontSize(fontSize);
		labelAmmo_.SetColor(gunLabelCol);

		valAmmo_.SetText(valBuf);
		valAmmo_.SetPosition({ valueX, currentY });
		valAmmo_.SetFontSize(fontSize);
		valAmmo_.SetColor(ammoCol);

		currentY += lineSpacing;
	}

	// -------------------------------------------------------------
	// 6. ミサイル残弾
	// -------------------------------------------------------------
	{
		const int currentMsl = (std::max)(0, data_.currentMissiles);
		const int maxMsl = (std::max)(0, data_.maxMissiles);
		const bool isMslEmpty = (currentMsl <= 0);
		const bool isMslLocked = (data_.isMissileSelected && data_.missileSeekerState == 4);

		Vector4 mslLabelCol = data_.isMissileSelected ? activeWeaponCol : inactiveWeaponCol;
		if (isMslLocked) {
			mslLabelCol = { 1.00f, 0.30f, 0.25f, 1.00f * currentAlpha };
		}
		Vector4 mslValCol = isMslEmpty ? InfoUIDefaults::kLowAmmoColor : mslLabelCol;
		if (isMslEmpty) {
			mslValCol.w *= currentAlpha;
		}

		char valBuf[32];
		std::snprintf(valBuf, sizeof(valBuf), "%d / %d", currentMsl, maxMsl);

		labelMissile_.SetText(data_.isMissileSelected ? "> ミサイル" : "  ミサイル");
		labelMissile_.SetPosition({ baseX, currentY });
		labelMissile_.SetFontSize(fontSize);
		labelMissile_.SetColor(mslLabelCol);

		valMissile_.SetText(valBuf);
		valMissile_.SetPosition({ valueX, currentY });
		valMissile_.SetFontSize(fontSize);
		valMissile_.SetColor(mslValCol);

		currentY += lineSpacing;
	}

	// -------------------------------------------------------------
	// 7. 空力デバイスとランディングギア
	// -------------------------------------------------------------
	currentY += InfoUIDefaults::kSectionGap * scale;
	const Vector4 activeDeviceCol = { 0.55f, 0.90f, 1.00f, 1.00f * currentAlpha };
	const Vector4 warningDeviceCol = { 1.00f, 0.35f, 0.35f, 1.00f * currentAlpha };
	{
		const char* flapText = "収納";
		Vector4 flapCol = baseTextColor;
		if (data_.flapDamaged) {
			flapText = "破損";
			flapCol = warningDeviceCol;
		} else if (data_.flapOverspeed) {
			flapText = "速度超過";
			flapCol = warningDeviceCol;
		} else {
			switch (data_.flapMode) {
			case 1: flapText = "戦闘"; flapCol = activeDeviceCol; break;
			case 2: flapText = "離陸"; flapCol = activeDeviceCol; break;
			case 3: flapText = "着陸"; flapCol = activeDeviceCol; break;
			default: flapText = "収納"; break;
			}
		}

		labelFlap_.SetPosition({ baseX, currentY });
		labelFlap_.SetFontSize(fontSize);
		labelFlap_.SetColor(baseTextColor);

		valFlap_.SetText(flapText);
		valFlap_.SetPosition({ valueX, currentY });
		valFlap_.SetFontSize(fontSize);
		valFlap_.SetColor(flapCol);

		currentY += lineSpacing;
	}
	{
		const bool brakeDeployed = data_.airBrakeActive || data_.airBrakePosition > 0.05f;
		const char* brakeText = brakeDeployed ? "展開" : "収納";
		Vector4 brakeCol = brakeDeployed ? activeDeviceCol : baseTextColor;

		labelAirBrake_.SetPosition({ baseX, currentY });
		labelAirBrake_.SetFontSize(fontSize);
		labelAirBrake_.SetColor(baseTextColor);

		valAirBrake_.SetText(brakeText);
		valAirBrake_.SetPosition({ valueX, currentY });
		valAirBrake_.SetFontSize(fontSize);
		valAirBrake_.SetColor(brakeCol);

		currentY += lineSpacing;
	}
	{
		const char* gearText = "収納";
		Vector4 gearCol = baseTextColor;
		const int brokenCount =
			(data_.gearLegBroken[0] ? 1 : 0) +
			(data_.gearLegBroken[1] ? 1 : 0) +
			(data_.gearLegBroken[2] ? 1 : 0);
		if (data_.isBellyOnGround) {
			gearText = data_.gearDamaged ? "胴体接地 (破損)" : "胴体接地";
			gearCol = warningDeviceCol;
		} else if (data_.gearDamaged || brokenCount >= 3) {
			if (brokenCount > 0 && brokenCount < 3) {
				gearText = "一部破損";
			} else {
				gearText = "破損";
			}
			gearCol = warningDeviceCol;
		} else if (data_.gearOverspeed) {
			gearText = "速度超過";
			gearCol = warningDeviceCol;
		} else if (data_.isOnGround) {
			gearText = data_.isWheelBrakeActive ? "接地 ブレーキ" : "接地";
			gearCol = activeWeaponCol;
		} else if (data_.gearPosition >= 0.95f) {
			gearText = "展開";
			gearCol = activeDeviceCol;
		} else if (data_.gearDesired || data_.gearPosition > 0.05f) {
			gearText = data_.gearDesired ? "展開中" : "収納中";
			gearCol = activeDeviceCol;
		}

		labelGear_.SetPosition({ baseX, currentY });
		labelGear_.SetFontSize(fontSize);
		labelGear_.SetColor(baseTextColor);

		valGear_.SetText(gearText);
		valGear_.SetPosition({ valueX, currentY });
		valGear_.SetFontSize(fontSize);
		valGear_.SetColor(gearCol);

		currentY += lineSpacing;
	}
	{
		const char* chuteText = "待機";
		Vector4 chuteCol = baseTextColor;
		if (data_.dragChuteState == 1) {
			chuteText = "展開中";
			chuteCol = activeDeviceCol;
		} else if (data_.dragChuteState == 2) {
			chuteText = "展開";
			chuteCol = activeWeaponCol;
		} else if (data_.dragChuteState == 3) {
			chuteText = "切離済";
			chuteCol = { 0.72f, 0.76f, 0.80f, 0.80f * currentAlpha };
		}

		labelDragChute_.SetPosition({ baseX, currentY });
		labelDragChute_.SetFontSize(fontSize);
		labelDragChute_.SetColor(baseTextColor);

		valDragChute_.SetText(chuteText);
		valDragChute_.SetPosition({ valueX, currentY });
		valDragChute_.SetFontSize(fontSize);
		valDragChute_.SetColor(chuteCol);

		currentY += lineSpacing;
	}
	{
		const char* limText = "FBW";
		Vector4 limCol = baseTextColor;
		if (!data_.aoaLimiterEnabled) {
			limText = "解除";
			limCol = InfoUIDefaults::kWepColor;
			limCol.w *= currentAlpha;
		} else if (data_.aoaLimiterActive) {
			limText = "FBW 制限中";
			limCol = activeDeviceCol;
		}

		labelAoALimiter_.SetPosition({ baseX, currentY });
		labelAoALimiter_.SetFontSize(fontSize);
		labelAoALimiter_.SetColor(baseTextColor);

		valAoALimiter_.SetText(limText);
		valAoALimiter_.SetPosition({ valueX, currentY });
		valAoALimiter_.SetFontSize(fontSize);
		valAoALimiter_.SetColor(limCol);
	}

	// 全 UIText の更新処理
	labelThrottle_.Update();
	valThrottle_.Update();
	labelSpeed_.Update();
	valSpeed_.Update();
	labelAlt_.Update();
	valAlt_.Update();
	labelRalt_.Update();
	valRalt_.Update();
	labelAmmo_.Update();
	valAmmo_.Update();
	labelMissile_.Update();
	valMissile_.Update();
	labelFlap_.Update();
	valFlap_.Update();
	labelAirBrake_.Update();
	valAirBrake_.Update();
	labelGear_.Update();
	valGear_.Update();
	labelDragChute_.Update();
	valDragChute_.Update();
	labelAoALimiter_.Update();
	valAoALimiter_.Update();
}

void InfoUI::Draw() {
	if (!isVisible_ || data_.alpha <= 0.001f) {
		return;
	}

	// 既存の文字UIクラスの描画処理を一括呼び出し
	labelThrottle_.Draw();
	valThrottle_.Draw();

	labelSpeed_.Draw();
	valSpeed_.Draw();

	labelAlt_.Draw();
	valAlt_.Draw();

	labelRalt_.Draw();
	valRalt_.Draw();

	labelAmmo_.Draw();
	valAmmo_.Draw();

	labelMissile_.Draw();
	valMissile_.Draw();

	labelFlap_.Draw();
	valFlap_.Draw();

	labelAirBrake_.Draw();
	valAirBrake_.Draw();

	labelGear_.Draw();
	valGear_.Draw();

	labelDragChute_.Draw();
	valDragChute_.Draw();

	labelAoALimiter_.Draw();
	valAoALimiter_.Draw();
}
