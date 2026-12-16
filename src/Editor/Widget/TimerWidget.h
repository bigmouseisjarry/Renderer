#pragma once

// L1/L3 共用的帧统计块（12-07层系定案：统计块归TimerWidget，RenderPanelWidget::DrawStats退役）
// 数据=自采样帧间隔（steady_clock，Build调用节拍=渲染线程真实帧cadence）+指数平滑；
// 展示=FPS行（阈值着色 绿/黄/红，NRD :1190-1194同款）+原始帧时间滚动曲线（plot overlay同文案）
class TimerWidget
{
public:
    static void Build();    // 统计块绘制（L1 RenderPanelWidget与L3 MovementPanelWidget共用）
};
