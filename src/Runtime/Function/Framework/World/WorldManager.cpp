#include "WorldManager.h"
#include "Function/Framework/Scene/Scene.h"
#include "Function/Global/EngineContext.h"
#include "Core/Event/AllEvents.h"
#include <memory>

void WorldManager::Init()
{
    activeScene = nullptr;      // 场景由入口代码创建（main.cpp InitScene族）——序列化场景加载已整体退役
}

void WorldManager::Tick(float deltaTime)
{
    ENGINE_TIME_SCOPE(WorldManager::Tick);
    EngineContext::Event()->Dispatch(std::make_shared<BeforeUpdateEvent>());
    if (activeScene)
    {
        EngineContext::Event()->Dispatch(std::make_shared<OnUpdateEvent>());
        activeScene->Tick(deltaTime);
    }
    EngineContext::Event()->Dispatch(std::make_shared<AfterUpdateEvent>());
}

std::shared_ptr<Scene> WorldManager::CreateNewScene(std::string name)
{
    std::shared_ptr<Scene> scene = std::make_shared<Scene>(name);
    scenes.push_back(scene);

    return scene;
}

std::shared_ptr<Scene> WorldManager::GetScene(std::string name)
{
    for(auto& scene : scenes)
    {
        if(scene->GetName().compare(name) == 0) return scene;
    }
    ENGINE_LOG_WARN("Can't find scene of name [%s]", name.c_str());
    return nullptr;
}

std::shared_ptr<Scene> WorldManager::SetActiveScene(std::string name)
{
    std::shared_ptr<Scene> scene = GetScene(name);
    if(scene) activeScene = scene;

    return scene;
}