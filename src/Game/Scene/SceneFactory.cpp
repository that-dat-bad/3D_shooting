#include "SceneFactory.h"
#include "TitleScene.h"
#include "StageScene.h"
#include "ClearScene.h"
#include "GameOverScene.h"
#ifdef USE_IMGUI
#include "DebugScene.h"
#include "MissionEditorScene.h"
#include "EffectEditorScene.h"
#include "AircraftEditorScene.h"
#endif
using namespace dawnEngine;

std::unique_ptr<IScene> SceneFactory::CreateScene(SceneId sceneID) {
	std::unique_ptr<IScene> newScene = nullptr;

	switch (sceneID) {
	case SceneId::kTitle:
		newScene = std::make_unique<TitleScene>();
		break;
	case SceneId::kStage:
		newScene = std::make_unique<StageScene>();
		break;
	case SceneId::kClear:
		newScene = std::make_unique<ClearScene>();
		break;
	case SceneId::kGameOver:
		newScene = std::make_unique<GameOverScene>();
		break;
#ifdef USE_IMGUI
	case SceneId::kDebug:
		newScene = std::make_unique<DebugScene>();
		break;
	case SceneId::kMissionEditor:
		newScene = std::make_unique<MissionEditorScene>();
		break;
	case SceneId::kEffectEditor:
		newScene = std::make_unique<EffectEditorScene>();
		break;
	case SceneId::kAircraftEditor:
		newScene = std::make_unique<AircraftEditorScene>();
		break;
#endif
	default:
		break;
	}

	return newScene;
}
