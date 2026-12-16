#pragma once

#include "Core/Mesh/Mesh.h"

//其他可用的几何处理库包括CGAL，libigl等，之后再试吧
#include "meshoptimizer.h"

#include <vector>

class MeshOptimizor
{
public:

	//去除冗余顶点，并重新分配index索引
	//vertexLabels：可选逐顶点材质标签列（u32，与position同序）——进焊接键：
	//标签不同的同位顶点不焊→材质缝wedge化（meshopt视其为seam对，简化期成双坍缩永不并合=缝锁定）。
	//传入时随焊接一起remap+resize（调用方继续按下标持有）
	static bool RemapMesh(MeshRef mesh, std::vector<uint32_t>* vertexLabels = nullptr);

	//优化网格，包括顶点去重，缓存优化等
	static bool OptimizeMesh(MeshRef mesh);	

	//减面：
	//meshopt_simplifyWithUpdate=位置+属性quadric联立解、in-place写回（锁/缝顶点天然不参与解）；
	//ErrorAbsolute=世界单位线性误差（组间可比，树切割判据地基）。
	//属性AoS临时打包(normal3+uv2)→散回。返回值为线性世界单位误差——勿再开方（旧代码sqrt(error)=双重开方bug已除）
	//vertexLock：逐顶点flags数组（meshopt_SimplifyVertex_*）。配合lockBorder=false有两种用法：
	//①刀K硬锁（UE Cluster.cpp:6：组外边端点标Vertex_Lock——位置与属性都不写回
	//（simplifier.cpp:611-651 finalizeVertices对外部锁顶点跳过写回；旧LockBorder只保位置、属性照常重算
	//→相邻组属性分叉→下层焊接失败→缝逐层累积，；
	//②B''软边界：边界顶点标Priority（点quadric正则权1e-7→1.0=10^7倍位置弹簧，参与位置求解），
	//Kind_Border×Border坍缩合法（环可缩）——UE"LockPosition+LockPenalty=1e8"逃生门语义的两遍逼近。
	//lockBorder=true=旧LockBorder全边界硬锁（刀K后仅B''外的旧语义保留，主链不再用）；
	//extraOptions：透传附加meshopt_Simplify*选项（刀K主链=meshopt_SimplifyPermissive：放开"位置≥3属性片
	//→Kind_Locked不可动"的meshopt硬规则——UE简化器无此规则，平直着色/多缝网格靠它会整组锁死）
	static float SimplifyMeshUpdate(
		MeshRef mesh,
		size_t targetIndexCount,        // 目标索引数（UE语义：组简化到~单簇=CLUSTER_SIZE*3）
		float targetError,              // 世界单位误差上限（1e50=仅按数量驱动）
		const std::vector<unsigned char>* vertexLock = nullptr,   // 逐顶点flags（nullptr=不用）
		bool lockBorder = true,         // 旧LockBorder全边界硬锁（默认开；vertexLock模式必须false）
		unsigned int extraOptions = 0u);// 附加meshopt_Simplify*选项（Permissive等）

	static float SimplifyMeshSloppy(
		MeshRef mesh,
		float threshold,
		float targetError,
		std::vector<uint32_t>& newIndex);
};