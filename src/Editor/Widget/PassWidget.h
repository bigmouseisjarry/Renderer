#pragma once

// PassWidget=效果控件库（12-08裁定）：per-effect封装，供RenderPanelWidget等面板拼装。
// 与TimerWidget同范式（namespace+静态函数，无状态/每帧直写引擎对象）。
// ★与已退役的旧PassWidget（per-pass setting面板，git考古）同名不同物。

// ★12-14裁定：无档位传参轴（曾有的SIMPLE/COMPLEX两档=1分支1调用点且复杂档是占位壳——机制无载荷；
// 两档装不下per-effect真实差异）。要更全的面板=新写具名函数（名字即文档），不走传参分支。

namespace PassWidget
{
	void TAA();
	void PrimitiveCull();   // 剔除链回读显示（三兄弟：PrimitiveCull✓/EmitDraw✓/ClusterCull待落，无通用表机制）
	void EmitDraw();
}
