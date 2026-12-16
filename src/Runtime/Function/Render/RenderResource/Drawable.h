#pragma once

#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderResource/RenderStructs.h"
// SC管理器include已随SC退役

class Drawable
{
public:
    virtual void CollectDrawBatch(std::vector<MeshBatch>& batches) = 0;

    // ★12-14 C层直连：参测primitive自报（与CollectDrawBatch同遍历双产出——RMM批反推/哈希去重/A行Map
    //   三冗余消灭；签名=家族风格"传容器自己填"）。契约=已注册即参测（over-report方向安全：零批组件
    //   多一个工作组，票据撞FFFF cell被traversal全跳）；未注册=不加容器（与"无批=无产出"同构）。
    //   primitiveInstanceCount累加=ΣnumInstances对账基线（与A行numInstances同源）
    virtual void CollectPrimitiveCullEntry(std::vector<PrimitiveCullEntry>& cullList, uint32_t& primitiveInstanceCount) {}

    // v2收集实例时同步收集RT记录行——摊平模型append自己的Section行段并把基行
    // （=append前的rows.size()）写进instance.shaderBindingTableOffset；cluster过渡态指向哨兵行0不append
    // 同步产出instanceModelRows旁表（实例i→薄顶盖回写表行号，
    //   0xFFFFFFFF=非薄顶盖实例）——GPU patch CS据此把回写地址覆写进实例引用字段
    virtual void CollectAccelerationStructureInstance(std::vector<RHIAccelerationStructureInstanceInfo>& instances, std::vector<RTRecordRow>& recordRows, std::vector<uint32_t>& instanceModelRows) {};

    // CollectSurfaceCacheTask已随SC退役

};