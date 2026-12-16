#include "ScriptComponent.h"
#include <memory>

void ScriptComponent::OnInit()
{
    Component::OnInit();
}

void ScriptComponent::OnUpdate(float deltaTime)
{
    InitComponentIfNeed();

    if(onUpdate)
        onUpdate(GetEntity(), deltaTime);
}
