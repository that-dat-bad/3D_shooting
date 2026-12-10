#include "IScene.h"
#include"Input.h"
#include <cstring>
using namespace dawnEngine;

SceneId IScene::sSceneId_ = SceneId::kTitle;

IScene::~IScene() = default;

bool IScene::IsKeyTriggered(BYTE keyNumber) {
	return Input::GetInstance()->TriggerKey(keyNumber);
}

bool IScene::IsKeyPressed(BYTE keyNumber) {
	return Input::GetInstance()->PushKey(keyNumber);
}

SceneId IScene::GetSceneID() const {
	return sSceneId_;
}

void IScene::SetSceneID(SceneId id) {
	sSceneId_ = id;
}

