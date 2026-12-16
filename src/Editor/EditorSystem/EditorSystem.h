#pragma once

#include "Function/Framework/Entity/Entity.h"
#include <memory>
#include <vector>

// 三层布局（12-07层系定案）：
//   RENDER(L1)=渲染调试七段面板 / EDIT(L2)=实体组件编辑三窗（待接入）/ MOVE(L3)=移动提示（瞬态层）
// 层=窗口插槽清单（PanelWindow数组，数量任意各层自定）；层仲裁每帧一次：
//   移动输入激活→MOVE（瞬态，输入驱动）＞否则Tab选中的持久层（RENDER↔EDIT二值切换，MOVE不参与Tab）
// 同槽自适应：RENDER与MOVE共用槽名"TOY Render Panel [Tab]"（imgui同名=同状态槽——层切换滚动/位置/
// 自适应全保留，即用户验收的"原位转换"）。清单外窗口本帧不Begin=imgui侧自然关闭且状态保留。
// 清单归EditorSystem成员持有（12-07用户裁定：不散全局static）；widget侧=槽内容提供者（Build自含Begin/End）
enum class EditorLayer : int
{
    RENDER = 0,
    EDIT,
    MOVE,
    COUNT
};

struct PanelWindow
{
    const char* slot;       // imgui窗口名（=插槽；同名=同状态槽可跨层复用）
    void (*build)();        // 内容构建（widget侧自含Begin/End/flags/约束）
};

struct LayerForm
{
    const PanelWindow* windows;
    int                count;
};

class EditorSystem
{
public:
    EditorSystem() = default;
    ~EditorSystem() {};

    void Init();

    void UI();

    void SetSelectedEntity(std::shared_ptr<Entity> entity)  { selectedEntity = entity; }
    std::shared_ptr<Entity> GetSelectedEntity()             { return selectedEntity; }

private:
    bool MovementInputActive() const;   // 相机输入集任一按下（||组合，对齐CameraComponent.cpp:41-50键位）

    std::shared_ptr<Entity> selectedEntity;

    bool show = true;
    EditorLayer layer = EditorLayer::RENDER;   // Tab持久层（RENDER↔EDIT二值切换；MOVE=瞬态不参与Tab）

    // 层清单（成员持有——12-07用户裁定非全局static；Init组装，L2接入=editWindows加三行）
    std::vector<PanelWindow> renderWindows;
    std::vector<PanelWindow> editWindows;
    std::vector<PanelWindow> moveWindows;
    LayerForm layers[(int)EditorLayer::COUNT] = {};
};
