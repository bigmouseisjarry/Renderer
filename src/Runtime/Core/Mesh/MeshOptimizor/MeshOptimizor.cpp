#include "MeshOptimizor.h"
#include "Core/Log/Log.h"
#include "Core/Math/Math.h"
#include <cstdint>
#include <vector>

bool MeshOptimizor::RemapMesh(MeshRef mesh, std::vector<uint32_t>* vertexLabels)
{
	if(!mesh || mesh->index.empty() || mesh->position.empty()) return false;	// 空网格守卫（缺index/position即无焊接意义，旧版直踩空数据）

	bool ret = false;
	uint32_t indexCount = mesh->index.size();
	uint32_t vertexCount = mesh->position.size();
	if(vertexLabels && vertexLabels->size() != vertexCount) return false;		// 标签列与顶点不同序=调用方错误，拒绝焊接

	//重映射，消除冗余顶点
	uint32_t newVertexCount;
	{
		//生成重映射表（meshoptimizer头文件契约：destination须容纳vertex_count个元素——
		//旧indexCount分配靠"引用齐全时V<=I"的pigeonhole侥幸掩护，源网格带未引用顶点即越界写）
		std::vector<uint32_t> remap(vertexCount);
		//newVertexCount = meshopt_generateVertexRemap(remap.data(), mesh->index.data(), indexCount, mesh->position.data(), vertexCount, sizeof(Vec3));

		std::vector<meshopt_Stream> streams(1);
		streams.back().data = mesh->position.data();
		streams.back().size = sizeof(Vec3);
		streams.back().stride = sizeof(Vec3);
		if(mesh->HasTexCoord())		// 同位置处的顶点可能存在不同UV和法线
		{
			streams.emplace_back();
			streams.back().data = mesh->texCoord.data();
			streams.back().size = sizeof(Vec2);
			streams.back().stride = sizeof(Vec2);
		}
		if(mesh->HasNormal())
		{
			streams.emplace_back();
			streams.back().data = mesh->normal.data();
			streams.back().size = sizeof(Vec3);
			streams.back().stride = sizeof(Vec3);
		}
		if(vertexLabels)	// 材质标签列：进键——标签不同的同位顶点不焊=材质缝wedge化
		{
			streams.emplace_back();
			streams.back().data = vertexLabels->data();
			streams.back().size = sizeof(uint32_t);
			streams.back().stride = sizeof(uint32_t);
		}
		newVertexCount = meshopt_generateVertexRemapMulti(remap.data(), mesh->index.data(), indexCount, vertexCount, streams.data(), streams.size());

		if (newVertexCount < vertexCount)
		{
			//LOG_DEBUG("OptimizeMesh: reduce vertex size from %d to %d \n", vertexCount, newVertexCount);
			ret = true;
		}

		//根据重映射表重新分配内存位置
		meshopt_remapIndexBuffer(mesh->index.data(), mesh->index.data(), indexCount, remap.data());
		if(mesh->HasPosition())     
        {
            meshopt_remapVertexBuffer(mesh->position.data(), mesh->position.data(), vertexCount, sizeof(Vec3), remap.data());
            mesh->position.resize(newVertexCount);
        }
        if(mesh->HasNormal())       
        {
            meshopt_remapVertexBuffer(mesh->normal.data(), mesh->normal.data(), vertexCount, sizeof(Vec3), remap.data());
            mesh->normal.resize(newVertexCount);
        }
        if(mesh->HasTangent()) 
        {
            meshopt_remapVertexBuffer(mesh->tangent.data(), mesh->tangent.data(), vertexCount, sizeof(Vec4), remap.data());
            mesh->tangent.resize(newVertexCount);
        }     
        if(mesh->HasTexCoord()) 
        {
            meshopt_remapVertexBuffer(mesh->texCoord.data(), mesh->texCoord.data(), vertexCount, sizeof(Vec2), remap.data());
            mesh->texCoord.resize(newVertexCount);
        }    
        if(mesh->HasColor())
        {
            meshopt_remapVertexBuffer(mesh->color.data(), mesh->color.data(), vertexCount, sizeof(Vec3), remap.data());
            mesh->color.resize(newVertexCount);
        }        
        if(mesh->HasBoneIndex()) 
        {
            meshopt_remapVertexBuffer(mesh->boneIndex.data(), mesh->boneIndex.data(), vertexCount, sizeof(IVec4), remap.data());
            mesh->boneIndex.resize(newVertexCount);
        }   
        if(mesh->HasBoneWeight())   
        {
            meshopt_remapVertexBuffer(mesh->boneWeight.data(), mesh->boneWeight.data(), vertexCount, sizeof(Vec4), remap.data());
            mesh->boneWeight.resize(newVertexCount);
        }	
        if(vertexLabels)     // 标签列随焊接remap（u32通道，meshopt_remapVertexBuffer按stride搬运）
        {
        	meshopt_remapVertexBuffer(vertexLabels->data(), vertexLabels->data(), vertexCount, sizeof(uint32_t), remap.data());
        	vertexLabels->resize(newVertexCount);
        }
	}

	return ret;
}

bool MeshOptimizor::OptimizeMesh(MeshRef mesh)
{
	bool ret = RemapMesh(mesh);
	uint32_t indexCount = mesh->index.size();
	uint32_t vertexCount = mesh->position.size();

	//优化顶点缓存
	meshopt_optimizeVertexCache(mesh->index.data(), mesh->index.data(), indexCount, vertexCount);

	//过度绘制优化
	meshopt_optimizeOverdraw(mesh->index.data(), mesh->index.data(), indexCount, (float*)&mesh->position[0], vertexCount, sizeof(Vec3), 1.05f);

	return ret;
}

float MeshOptimizor::SimplifyMeshUpdate(MeshRef mesh, size_t targetIndexCount, float targetError,
	const std::vector<unsigned char>* vertexLock, bool lockBorder, unsigned int extraOptions)
{
	if(mesh->index.empty() || mesh->position.empty()) return 0.f;

	// 属性AoS临时打包（WithUpdate逐顶点attributeCount个float连续；权重=属性间及对位置的相对优先级）
	const bool hasNormal = mesh->HasNormal();
	const bool hasTexCoord = mesh->HasTexCoord();
	const uint32_t attributeCount = (hasNormal ? 3u : 0u) + (hasTexCoord ? 2u : 0u);

	std::vector<float> attributes;
	std::vector<float> weights;
	if(attributeCount > 0)
	{
		attributes.resize(mesh->position.size() * attributeCount);
		weights.assign(attributeCount, 1.0f);
		for(uint32_t i = 0; i < mesh->position.size(); i++)
		{
			float* attr = attributes.data() + i * attributeCount;
			if(hasNormal)
			{
				attr[0] = mesh->normal[i](0); attr[1] = mesh->normal[i](1); attr[2] = mesh->normal[i](2);
				attr += 3;
			}
			if(hasTexCoord)
			{
				attr[0] = mesh->texCoord[i](0); attr[1] = mesh->texCoord[i](1);
			}
		}
	}

	float lodError = 0.f;
	size_t newIndexCount = meshopt_simplifyWithUpdate(
		mesh->index.data(),
		mesh->index.size(),
		(float*)&mesh->position[0],
		mesh->position.size(), sizeof(Vec3),
		attributeCount > 0 ? attributes.data() : nullptr,
		attributeCount * sizeof(float),
		attributeCount > 0 ? weights.data() : nullptr,
		attributeCount,
		vertexLock ? vertexLock->data() : nullptr,         // 软边界模式=Priority flags数组；否则LockBorder拓扑锁覆盖
		targetIndexCount,
		targetError,
		(lockBorder ? meshopt_SimplifyLockBorder : 0u) | meshopt_SimplifyErrorAbsolute | extraOptions,
		&lodError);

	mesh->index.resize(newIndexCount);

	// 属性散回（联立解的结果；零权重通道不更新——本函数全1.0全更新）
	if(attributeCount > 0)
	{
		for(uint32_t i = 0; i < mesh->position.size(); i++)
		{
			const float* attr = attributes.data() + i * attributeCount;
			if(hasNormal)
			{
				mesh->normal[i](0) = attr[0]; mesh->normal[i](1) = attr[1]; mesh->normal[i](2) = attr[2];
				attr += 3;
			}
			if(hasTexCoord)
			{
				mesh->texCoord[i](0) = attr[0]; mesh->texCoord[i](1) = attr[1];
			}
		}
	}

	return lodError;    // 线性、世界单位（meshopt内部已sqrt）
}

float MeshOptimizor::SimplifyMeshSloppy(
    MeshRef mesh,
    float threshold,
    float targetError,
    std::vector<uint32_t>& newIndex)
{
	//网格简化，完全不保边缘

	//float			threshold = 0.2f;
	//float			targetError = 1e-2f;
	size_t			targetIndexCount = size_t(mesh->index.size() * threshold);
	float			lodError = 0.f;
	uint32_t		newIndexCount;

	newIndex.resize(mesh->index.size());
	newIndexCount = meshopt_simplifySloppy(
		newIndex.data(),
		mesh->index.data(),
		mesh->index.size(),
		(float*)&mesh->position[0], 
		mesh->position.size(), sizeof(Vec3),
		targetIndexCount, targetError, &lodError);

	newIndex.resize(newIndexCount);

	//LOG_DEBUG("SimplifyMesh: try to reduce index size from %d to %d, target error %f\n", (uint32_t)mesh->index.size(), (uint32_t)targetIndexCount, targetError);
	//LOG_DEBUG("SimplifyMesh: result index count %d, result error %f\n", newIndexCount, lodError);

	return lodError;
}

//能聚类，但是考虑了缓存问题？聚的效果在斯坦福兔子上很差
/*
uint32_t* MeshOptimizor::ClusterMesh(Vertex* vertex, uint32_t& vertexCount, uint32_t* index, uint32_t& indexCount)
{
	uint32_t* newIndices = nullptr;
	uint32_t newIndexCount = 0;

	//cluster生成
	if (true)
	{
		const size_t max_vertices = 64;		//单cluster最多使用的顶点数目
		const size_t max_triangles = 124;	//单cluster最多形成的三角形数目， *3 为索引数
		const float cone_weight = 0.0f;

		size_t max_meshlets = meshopt_buildMeshletsBound(indexCount, max_vertices, max_triangles);
		std::vector<meshopt_Meshlet> meshlets(max_meshlets);
		std::vector<unsigned int> meshlet_vertices(max_meshlets * max_vertices);
		std::vector<unsigned char> meshlet_triangles(max_meshlets * max_triangles * 3);


		size_t meshlet_count = meshopt_buildMeshlets(
			meshlets.data(), meshlet_vertices.data(), meshlet_triangles.data(),
			index, indexCount,
			(float*)&vertex[0].pos, vertexCount, sizeof(Vertex),
			max_vertices, max_triangles, cone_weight);

		//size_t meshlet_count = meshopt_buildMeshletsScan(
		//	meshlets.data(), meshlet_vertices.data(), meshlet_triangles.data(),
		//	index, indexCount,
		//	vertexCount,
		//	max_vertices, max_triangles);

		const meshopt_Meshlet& last = meshlets[meshlet_count - 1];

		meshlet_vertices.resize(last.vertex_offset + last.vertexCount);
		meshlet_triangles.resize(last.triangle_offset + ((last.triangle_count * 3 + 3) & ~3));
		meshlets.resize(meshlet_count);


		//printf("meshlet_count: %d\n", meshlet_count);
		newIndexCount = meshlet_count * max_triangles * 3;
		newIndices = (uint32_t*)(malloc(newIndexCount * sizeof(uint32_t)));   //更换索引buffer存所有cluster


		int index_offset = 0;
		for (int i = 0; i < meshlet_count; i++)
		{
			const meshopt_Meshlet& mesh = meshlets[i];

			//printf("%d, %d, %d, %d\n", mesh.triangle_offset, mesh.triangle_count, mesh.vertex_offset, mesh.vertexCount);

			int triangle_offset = mesh.triangle_offset;
			int triangle_count = mesh.triangle_count;
			int vertexCount = mesh.vertexCount;
			int vertex_offset = mesh.vertex_offset;


			for (int j = 0; j < triangle_count; j++)
			{
				for (int k = 0; k < 3; k++)
				{
					unsigned char temp_triangle = meshlet_triangles[triangle_offset + j * 3 + k];
					unsigned int temp_index = meshlet_vertices[vertex_offset + temp_triangle];

					if (index_offset < newIndexCount) newIndices[index_offset++] = temp_index;
					else goto end;
				}
			}

			if (triangle_count < max_triangles)
			{
				unsigned char temp_triangle = meshlet_triangles[triangle_offset + triangle_count * 3 - 1];
				unsigned int temp_index = meshlet_vertices[vertex_offset + temp_triangle];

				for (int j = triangle_count; j < max_triangles; j++)
				{
					for (int k = 0; k < 3; k++)
					{
						if (index_offset < newIndexCount) newIndices[index_offset++] = temp_index;
						else goto end;
					}
				}
			}

		}

		//for (int i = 0; i < meshlet_triangles.size(); i++) printf("%d ", meshlet_triangles[i]);
		//printf("\n");
		//for (int i = 0; i < meshlet_vertices.size(); i++) printf("%d ", meshlet_vertices[i]);
		//printf("/////////////////////////////////////\n");
		//for (int i = 0; i < meshlet_count; i++)
		//{
		//	for (int j = 0; j < max_triangles; j++)
		//	{
		//		for (int k = 0; k < 3; k++)
		//		{
		//			printf("%d ", newIndices[i * max_triangles * 3 + j * 3+ k]);
		//		}
		//		printf("\n");
		//	}
		//	printf("/////////////////////////////////////\n");
		//}
	}

end:

	indexCount = newIndexCount;
	return newIndices;
}
*/


/*
static void merge(std::vector<meshopt_Meshlet>& meshlets, std::vector<uint32_t>& index, std::vector<meshopt_Bounds>& meshletBounds, std::vector<uint8_t>vertices, int stride)
{
	std::vector<uint32_t>newIndex;
	std::vector<meshopt_Meshlet>new_meshlets;
	std::vector<meshopt_Bounds>new_bound;
	std::vector<bool>is_merged(meshlets.size(), false);
	auto offset = 0;
	for (int cnt = 0; cnt + 1 < meshlets.size(); cnt = cnt + 2)
	{
		meshopt_Meshlet mt1, mt2;
		{
			//.....
				//find mt1,mt2
		}
		for (int i = 0; i < mt1.triangle_count * 3; i++)
		{
			newIndex.emplace_back(index[mt1.triangle_offset + i]);
		}
		for (int i = 0; i < mt2.triangle_count * 3; i++)
		{
			newIndex.emplace_back(index[mt2.triangle_offset + i]);
		}
		meshopt_Meshlet tmp;
		tmp.triangle_count = mt1.triangle_count + mt2.triangle_count;
		tmp.triangle_offset = offset;
		new_meshlets.emplace_back(tmp);
		offset = newIndex.size();
		//
		auto p = meshopt_computeClusterBounds(&newIndex[tmp.triangle_offset], tmp.triangle_count * 3, (float*)vertices.data(), vertices.size() / stride, stride);
		new_bound.emplace_back(p);
		//
	}
	//odd size
	if (meshlets.size() % 2 != 0)
	{
		meshopt_Meshlet last;
		for (int id = 0; id < is_merged.size(); id++)
		{
			if (is_merged[id] == false)
			{
				last = meshlets[id];
			}
		}
		for (int i = 0; i < last.triangle_count * 3; i++)
		{
			newIndex.emplace_back(index[last.triangle_offset + i]);
		}
		meshopt_Meshlet tmp;
		tmp.triangle_count = last.triangle_count;
		tmp.triangle_offset = offset;
		new_meshlets.emplace_back(tmp);
		offset = newIndex.size();
	}
	meshlets.assign(new_meshlets.begin(), new_meshlets.end());
	index.assign(newIndex.begin(), newIndex.end());
	//simplify meshlets
	for (int i = 0; i < meshlets.size(); i++)
	{
		auto& mt = meshlets[i];
		float targetError = 0.9;
		float lodError = 0.f;
		auto n = meshopt_simplify(&index[mt.triangle_offset], &index[mt.triangle_offset], mt.triangle_count * 3, (float*)vertices.data(), vertices.size() / stride, stride,
			6, targetError, 1, &lodError);
		mt.triangle_count = n / 3;
	}
	//recalculate the bounds
	for (int i = 0; i < meshlets.size(); i++)
	{
		auto tmp = meshlets[i];
		auto p = meshopt_computeClusterBounds(&newIndex[tmp.triangle_offset], tmp.triangle_count * 3, (float*)vertices.data(), vertices.size() / stride, stride);
		new_bound.emplace_back(p);
	}
	meshletBounds.assign(new_bound.begin(), new_bound.end());
}
*/