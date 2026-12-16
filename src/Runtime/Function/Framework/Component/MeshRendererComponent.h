#pragma once

#include "Core/Event/EventSystem.h"
#include "Core/Math/Math.h"
#include "Component.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderResource/Drawable.h"
#include "Function/Render/RenderResource/Material.h"
#include "Function/Render/RenderResource/Model.h"
#include "Function/Render/RenderResource/RenderStructs.h"
#include <cstdint>
#include <utility>
#include <vector>

enum MeshRendererMode
{
	RENDER_MODE_DEFAULT = 0,
	RENDER_MODE_CLUSTER,
	RENDER_MODE_VIRTUAL_MESH,

	RENDER_MODE_MAX,//
};

class MeshRendererComponent : public Component, public Drawable
{
public:
	MeshRendererComponent() = default;
	~MeshRendererComponent();

	virtual void OnInit() override;
	virtual void OnUpdate(float deltaTime) override;

	virtual std::string GetTypeName() override		{ return "Mesh Renderer Component"; }
	virtual ComponentType GetType() override	    { return MESH_RENDERER_COMPONENT; }

	void SetModel(ModelRef model); 					
	ModelRef GetModel()								{ return model; }

	void SetMaterial(MaterialRef material, uint32_t index = 0);
	void SetMaterials(std::vector<MaterialRef> materials, uint32_t firstIndex = 0);
	MaterialRef GetMaterial(uint32_t index);			

	virtual void CollectDrawBatch(std::vector<MeshBatch>& batches) override;
	virtual void CollectPrimitiveCullEntry(std::vector<PrimitiveCullEntry>& cullList, uint32_t& primitiveInstanceCount) override;
	virtual void CollectAccelerationStructureInstance(std::vector<RHIAccelerationStructureInstanceInfo>& instances, std::vector<RTRecordRow>& recordRows, std::vector<uint32_t>& instanceModelRows) override;

private:
	void InitResource();
	void UploadPrimitiveRows();     // 组件状态→GPU账本投影（A/B行回写+判决自查+nanite注册；世界域职责）
	int updateTicks = 0;	// ★12-14驻留门拆除后本成员死亡——字段留位待"统一判别条件"刀定去留
	ModelRef model;
    std::vector<MaterialRef> materials;     // Section数保持——刀B覆盖域平铺表数据源（勿随单行化缩！）
	PrimitiveRow componentRow = {};         // A行（本组件=N=1退化形态；12-09 A/B双层刀）
	PrimitiveInstanceRow instanceRow = {};           // B行（objectID所指）
	uint32_t primitiveInstanceID = 0xFFFFFFFFu;        // B行号/实例号（全shader域钥匙；0xFFFFFFFF=未分配哨兵）
	uint32_t primitiveID = 0xFFFFFFFFu;     // A行号（释放配对用）

	// 矩阵计算的用时很高，尽量缓存
	Mat4 prevModel = Mat4::Identity();      // 速度推导源（prevBaseTransform每帧以它覆盖）
	Mat4 currentModel = Mat4::Identity();   // ★刀B2'标量化（OBJECTS.model/RT实例transform来源）

	// naniteOverrideBase/naniteInstRowBase/naniteInstRowCount已随刀5退役（覆盖域平铺表/瞬态名单双死亡）

	MeshRendererMode renderMode;		//渲染模式

	int32_t materilalInspectMode = 1;		//材质检视模式
	int32_t materilalInspectIndex = 0;		//材质检视下标
};

