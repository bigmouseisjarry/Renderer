#include "EditorSystem.h"
#include "Function/Global/EngineContext.h"
#include "Platform/Input/InputSystem.h"
#include "Widget/RenderPanelWidget.h"
#include "Widget/MovementPanelWidget.h"

#include <imgui.h>

// 12-08裁定：旧七widget（Hierarchy/Inspector/Gizmo/Asset/Component/Pass/RDGGraph）整体删除，
// L2/调试UI回归时git考古找回；editWindows清单框架保留（L2=往Init()清单加行即可）

void EditorSystem::Init()
{
    // 层清单组装（槽内容提供者=各widget的Build；窗口数量各层自定）
    renderWindows = { { "TOY Render Panel [Tab]", &RenderPanelWidget::Build } };
    moveWindows   = { { "TOY Render Panel [Tab]", &MovementPanelWidget::Build } };   // 同槽名=同imgui状态槽（原位转换）
    // editWindows = { { "Hierarchy", &HierarchyWidget::Build },
    //                 { "Inspector", &InspectorWidget::Build },
    //                 { "Gizmo", &GizmoWidget::Build } };                           // L2接入点

    layers[(int)EditorLayer::RENDER] = { renderWindows.data(), (int)renderWindows.size() };
    layers[(int)EditorLayer::EDIT]   = { editWindows.data(),   (int)editWindows.size() };
    layers[(int)EditorLayer::MOVE]   = { moveWindows.data(),   (int)moveWindows.size() };
}

// 相机输入集任一按下=移动层激活（键位对齐CameraComponent.cpp:41-50：
// WASD平移/Space,Ctrl升降/Shift加速/RMB转向）
bool EditorSystem::MovementInputActive() const
{
    std::shared_ptr<InputSystem> input = EngineContext::Input();
    return    input->IsKeyDown(SDL_SCANCODE_W)
           || input->IsKeyDown(SDL_SCANCODE_A)
           || input->IsKeyDown(SDL_SCANCODE_S)
           || input->IsKeyDown(SDL_SCANCODE_D)
           || input->IsKeyDown(SDL_SCANCODE_SPACE)
           || input->IsKeyDown(SDL_SCANCODE_LCTRL)
           || input->IsKeyDown(SDL_SCANCODE_LSHIFT)
           || input->IsKeyDown(SDL_BUTTON_RIGHT);
}

void EditorSystem::UI()
{
    // Tab=持久层二值切换（RENDER↔EDIT；MOVE=瞬态层不参与Tab循环）。守卫=输入框打字时不切
    // （imgui里Tab还是焦点移动键，双重语义打架）。Q=本层显隐（旧习惯保留）。
    ImGuiIO& io = ImGui::GetIO();
    if(!io.WantTextInput && EngineContext::Input()->IsKeyPressed(SDL_SCANCODE_TAB))
        layer = (layer == EditorLayer::EDIT) ? EditorLayer::RENDER : EditorLayer::EDIT;
    if(EngineContext::Input()->IsKeyPressed(SDL_SCANCODE_Q))
        show = !show;

    if(!show) return;

    // 层仲裁：移动输入激活→MOVE瞬态层压制Tab持久层；清单外窗口本帧不Begin=imgui侧自然关闭
    EditorLayer effective = MovementInputActive() ? EditorLayer::MOVE : layer;

    const LayerForm& form = layers[(int)effective];
    for (int i = 0; i < form.count; i++)
        form.windows[i].build();
}
