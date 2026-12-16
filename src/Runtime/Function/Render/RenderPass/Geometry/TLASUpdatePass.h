#pragma once

#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderPass/RenderPass.h"

// TLAS更新pass：把每帧的TLAS构建/refit录进帧命令流（原RHI线程上独立提交+等待的UpdateTLAS收编进RDG，
// 每帧一次的流水线停顿消失，TLAS成为图的真实依赖节点——目标B多队列时自动获得跨队列同步点）。
//
// 
//   Execute内流 = ①BL build（IMPLICIT：驱动在池槽半区双sub-arena内自选子址+回写地址/尺寸表）
//              → ②屏障 AS→SHADER_READ → ③patch CS（回写地址覆写TLAS实例buffer引用字段）
//              → ④屏障 UAV→AS → ⑤TLAS build
//   两发屏障为规范要求（同队列提交序不保证内存可见性；实例数据首次变为流内GPU写）。
//   EXPLICIT同址二次重建=621.40产出废数据——十三幕"预烙悬空"
//   死因由GPU链回流正面修复（CPU零地址知识，UE同款）。
//
// 存储/实例/scratch buffer均为TLAS对象的持久成员，仅存储buffer以imported形式进图：
//   本pass Write（产出边）+ RT pass的Dependency（虚拟读边）→
//   拓扑排序保证本pass先于RT pass，屏障链自动生成为 [after] AS→UAV（等构建写）→ RT pass [before] UAV→SRV
//
// 注意：本pass必须在所有RT pass之前Build（PassType枚举序保证），RT pass经blackboard的
// "TLAS Storage"名字取依赖句柄
class TLASUpdatePass : public RenderPass
{
public:
    TLASUpdatePass() {};
	~TLASUpdatePass() {};

    virtual void Init() override;

    virtual void Build(RDGBuilder& builder) override final;

    virtual std::string GetName() override final { return "TLAS Update"; }

    virtual PassType GetType() override final { return TLAS_UPDATE_PASS; }

private:
    Shader computeShader;                   // 回写地址→实例引用字段patch CS
    RHIRootSignatureRef rootSignature;      // set0：b0=回写表 b1=实例→行旁表 b2=实例buffer + push constant
    RHIComputePipelineRef computePipeline;

    // ——RT切割两CS（12-05刀b：UE误差/遍历分CS结构，薄顶盖喂数生产者从traversal接任）——
    Shader cutErrorShader;                  // 每实例：分类+双投影+钳档→atomicMin进卡误差行（CalculateReferenceErrorCS直翻）
    RHIRootSignatureRef cutErrorRootSignature;   // set0(CAMERA)+set1(B账本池)+set2(实例表/误差行)+push
    RHIComputePipelineRef cutErrorPipeline;
    Shader cutShader;                       // 每卡：reference门DFS→REFS append（GeometryClusterCutTraversal直翻）
    RHIRootSignatureRef cutRootSignature;   // set2 only（门纯资产空间——零相机零变换）
    RHIComputePipelineRef cutPipeline;
};
