#pragma once

// L3 移动层提示面板——与L1(RenderPanelWidget)共享同一槽名（"TOY Render Panel [Tab]"），
// 层仲裁=EditorSystem（移动输入激活→L3上屏）。内容=统计块+四行移动方式提示
// （键位对齐CameraComponent.cpp:41-50：WASD平移/Space,Ctrl升降/Shift加速/RMB转向）
namespace MovementPanelWidget
{
	void Build();
}
