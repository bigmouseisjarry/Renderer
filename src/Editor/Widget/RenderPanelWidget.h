#pragma once

// L1 渲染层主面板——NRD-Sample 式单面板布局：
//   左上贴边(5,5)+自适应尺寸+NoSavedSettings/NoResize，背景=默认dark（与NRD-Sample一致）
// 槽位模型（12-07层系定案）：本widget=插槽内容提供者，Build自含Begin/End/flags/约束；
//   槽名"TOY Render Panel [Tab]"被L1(本widget)与L3(MovementPanelWidget)共享——imgui同名
//   同状态槽，层切换=换Build，滚动/位置/自适应全保留（EditorSystem仲裁，见其h层表）
namespace RenderPanelWidget
{
	void Build();              // L1内容：顶部统计块(TimerWidget)+七段分区
}
