#pragma once

#include "Component.h"
#include "Core/Math/Math.h"
#include "Function/Render/RenderResource/Drawable.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderResource/Material.h"
#include "Function/Render/RenderResource/Model.h"
#include "Function/Render/RenderResource/RenderStructs.h"
#include "Function/Render/RenderSystem/RenderMeshManager.h"
#include <cstdint>
#include <string>
#include <vector>

// ISM等价物（12-09 A/B双层刀配套）：1组件=N实例——A行1行（公摊+区间地址票）+B行N行（逐实例变换）
//   对照UE：UInstancedStaticMeshComponent/PerInstanceSMData同构；world=local×组件基准（上传侧合成）
// v1范围：case A（非nanite）模型；逐实例DrawBatch展开；B行每帧全区间重推（脏位细化挂账）
//        nanite+ISM=后续刀（注册/名单发射按组件折叠的语义未定形）
class InstancedMeshComponent : public Component, public Drawable
{
public:
	void SetModel(ModelRef model);
	ModelRef GetModel() { return model; }

	void SetMaterial(MaterialRef material, uint32_t index = 0);
	MaterialRef GetMaterial(uint32_t index);

	uint32_t AddInstance(const Mat4& localTransform);       // 返回组件内实例下标
	void RemoveInstance(uint32_t index);                    // 尾交换删（实例序不稳定，调用方自持钥匙）
	void SetInstanceTransform(uint32_t index, const Mat4& localTransform);
	uint32_t GetInstanceCount() const                       { return (uint32_t)localTransforms.size(); }

	virtual void OnInit() override;
	virtual void OnUpdate(float deltaTime) override;
	~InstancedMeshComponent();
	virtual std::string GetTypeName() override              { return "Instanced Mesh Component"; }
	virtual ComponentType GetType() override                { return INSTANCED_MESH_COMPONENT; }

	virtual void CollectDrawBatch(std::vector<MeshBatch>& batches) override;
	virtual void CollectPrimitiveCullEntry(std::vector<PrimitiveCullEntry>& cullList, uint32_t& primitiveInstanceCount) override;
	virtual void CollectAccelerationStructureInstance(std::vector<RHIAccelerationStructureInstanceInfo>& instances, std::vector<RTRecordRow>& recordRows, std::vector<uint32_t>& instanceModelRows) override;

private:
	void InitResource();
	void RebuildGPURows();      // B区间全量重推（world=local×A.baseTransform合成；v1每帧全量，脏位细化挂账）
	void EnsureAllocated(uint32_t n);   // B区间连续性守卫：计数变化=重分配

	ModelRef model;
	std::vector<MaterialRef> materials;             // Section键表（镜像MRC约定：长度=Section数）
	std::vector<Mat4> localTransforms;              // 逐实例local（UE PerInstanceSMData同位）
	Mat4 prevBase = Mat4::Identity();               // 刀1：上帧基变换（速度源=A行.prevBase×local；prevWorlds向量退役）
	std::vector<Mat4> currentWorlds;                // 逐实例本帧world

	RenderMeshManager::PrimitiveAllocation allocation; // A行号+B区间票
	uint32_t primitiveInstanceBase = 0xFFFFFFFFu;            // B区间基址=首实例objectID（DrawBatch钥匙=primitiveInstanceBase+i）
	uint32_t lastAllocatedCount = 0;                // 区间分配时的计数（计数变化=重分配触发器）
	bool allocated = false;
	bool transformDirty = true;
};
