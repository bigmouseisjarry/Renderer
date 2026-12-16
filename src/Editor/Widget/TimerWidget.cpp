#include "TimerWidget.h"

#include "Function/Global/EngineContext.h"

#include <chrono>
#include <cstdio>
#include <imgui.h>

// FPS阈值着色（12-07风格定案：RGB预pow2.2解码域，与UI_*宏同域——linear写入+present encode后
// 屏显≈原值。阈值对齐NRD :1190-1194：<59.5绿 / <29.5黄 / 其余红）
static const ImVec4 kFpsGreen  = ImVec4(0.2176f, 0.7931f, 0.0f, 1.0f);   // (0.5, 0.9, 0)^2.2
static const ImVec4 kFpsYellow = ImVec4(1.0f, 0.7931f, 0.0f, 1.0f);      // (1.0, 0.9, 0.0)^2.2
static const ImVec4 kFpsRed    = ImVec4(1.0f, 0.0063f, 0.0f, 1.0f);      // (1.0, 0.1, 0.0)^2.2

void TimerWidget::Build()
{
    // 自采样帧间隔（本函数节拍=编辑UI pass每帧一次=渲染线程真实帧cadence）
    static auto last = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float, std::milli>(now - last).count();
    last = now;
    if (dt <= 0.0f || dt > 1000.0f)
        dt = 16.7f;   // 首帧/断点暂停的超大间隔不进统计

    // 指数平滑（NRD GetVerySmoothedFrameTime同思路：慢跟随，~20帧窗口）
    static float smoothed = 16.7f;
    smoothed += (dt - smoothed) * 0.05f;

    // 原始帧时间滚动环形缓冲（NRD m_FrameTimes同款：原始dt入环，plot范围=平滑值×[0.5,1.5]）
    static float frameTimes[100] = {};
    static int head = 0;
    frameTimes[head] = dt;
    head = (head + 1) % 100;

    float fps = 1000.0f / smoothed;
    ImVec4 color = (fps < 29.5f) ? kFpsRed : (fps < 59.5f) ? kFpsYellow : kFpsGreen;

    int height = EngineContext::Render()->GetWindowsExtent().height;
    char overlay[128];
    snprintf(overlay, sizeof(overlay), "%.1f FPS (%.2f ms) @ %up", fps, smoothed, height);

    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PlotLines("##FrameTimePlot", frameTimes, 100, head, overlay, smoothed * 0.5f, smoothed * 1.5f, ImVec2(0.0f, 70.0f));
    ImGui::PopStyleColor();
}
