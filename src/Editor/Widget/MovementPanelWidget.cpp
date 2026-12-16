#include "MovementPanelWidget.h"
#include "TimerWidget.h"

#include "Function/Global/EngineContext.h"

#include <imgui.h>

// L3 移动层提示面板——槽名与L1一致（imgui同名同状态槽），层仲裁在EditorSystem。
// Begin/flags/约束与L1 Build保持一致=层切换时窗口行为无缝。
void MovementPanelWidget::Build()
{
	Extent2D extent = EngineContext::Render()->GetWindowsExtent();

	ImGui::SetNextWindowPos(ImVec2(5.0f, 5.0f));
	ImGui::SetNextWindowSize(ImVec2(0.0f, 0.0f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, (float)extent.height - 10.0f));
	ImGui::Begin("TOY Render Panel [Tab]", nullptr,
		ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize |
		ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

	TimerWidget::Build();

	ImGui::Text("Move - W/S/A/D");
	ImGui::Text("Up / Down - Space / Ctrl");
	ImGui::Text("Fast - Shift");
	ImGui::Text("Rotate - Hold Right Mouse Button");

	ImGui::End();
}
