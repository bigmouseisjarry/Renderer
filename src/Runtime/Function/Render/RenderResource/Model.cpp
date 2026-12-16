
#include "Function/Render/RenderResource/Model.h"
#include "Core/Log/log.h"
#include "Core/Math/BoundingBox.h"
#include "Core/Math/Math.h"
#include "Core/Mesh/Mesh.h"
#include "Core/Mesh/TangentSpace.h"
#include "Core/Mesh/MeshOptimizor/MeshOptimizor.h"
#include "Function/Global/EngineContext.h"
#include "Function/Global/EngineThreadPool.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/Buffer.h"
#include "Function/Render/RenderResource/Texture.h"
#include "Material.h"
#include "RenderStructs.h"
#include "assimp/defs.h"
#include <cstdlib>
#include "assimp/types.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

Model::~Model()
{
    if (!EngineContext::Destroyed()) {
        // 分配点随generateCluster退役，begin恒0=死释放检查随之消灭
        if(processSetting.generateNanite)   EngineContext::Render()->GetNaniteManager()->UnregisterNanite(this);
    }
}

Model::Model(std::string path, ModelProcessSetting processSetting)
: path(path)
, processSetting(processSetting)
{
    LoadFromFile(path);

    // case A=buffer对+BLAS/nanite=页数据
}

bool Model::LoadFromFile(std::string path)
{
    //if (processSetting.generateVirtualMesh) processSetting.smoothNormal = true;  //对于生成虚拟几何体需要顶点去重，强制平滑法线

    uint32_t processSteps = aiProcess_Triangulate;  // | aiProcess_FixInfacingNormals;  // 对单面物体有BUG?
    if (processSetting.flipUV) processSteps |= aiProcess_FlipUVs;
    if (processSetting.smoothNormal) processSteps |= aiProcess_DropNormals | aiProcess_GenSmoothNormals;
    if (!processSetting.smoothNormal) processSteps |= aiProcess_JoinIdenticalVertices | aiProcess_GenNormals;  //不需要平滑法线就可以合并重复顶点了，

    Assimp::Importer import;
    const aiScene* scene = import.ReadFile(EngineContext::File()->Absolute(path), processSteps);
    if (!scene || scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE || !scene->mRootNode)
    {
        ENGINE_LOG_INFO("Assimp load error : {}", import.GetErrorString());
        return false;
    }

    std::vector<aiMesh*> processMeshes = {};
    //submeshes.resize(processMeshes.size());
    submeshes.clear();
    ProcessNode(scene->mRootNode, scene, processMeshes, aiMatrix4x4());
    
    materials.resize(processMeshes.size());       // v2：loadMaterials踢掉——模型材质恒加载（Section边界权威源）

    //并行加载各个子mesh
    for(int i = 0; i < processMeshes.size(); i++)
    {
        aiMesh* mesh = processMeshes[i];
        // ENGINE_LOG_INFO("[{}/{}] Start processing mesh [{}]. ", i, processMeshes.size(), mesh->mName.C_Str());   // scene->mNumMeshes ?

        ProcessMesh(mesh, scene, i);

        // TODO 并行加载
        // EngineContext::ThreadPool()->AddQueuedWork([mesh, scene, i, this](){
        //     ProcessMesh(mesh, scene, i);
        // });
    }  
    // EngineContext::ThreadPool()->WaitAllIdle();
    // 不再需要了
    textureMap.clear();

    // 统计信息
    totalIndex = 0;
    totalVertex = 0;
    for(auto& submesh : submeshes)
    {
        totalIndex += submesh.mesh->index.size();
        totalVertex += submesh.mesh->position.size();
    }
    // v2摊平：烘焙/焊接/按材质合并/切线重算，产出Section表
    Flatten();

    // Nanite半边：摊平产物按Section重建submesh+逐Section虚拟网格（多LOD簇+组；统计在函数内产出）
    // case A半边：GPU资源构建（模型级buffer对+经典BLAS）
    if(processSetting.generateNanite) BuildNaniteFromSections();
    else                              BuildCaseAGPUResources();

    return true;
}

void Model::ProcessNode(aiNode* node, const aiScene* scene, std::vector<aiMesh*>& processMeshes, aiMatrix4x4 mat)
{
    aiMatrix4x4 newMat = mat * node->mTransformation;
    Mat4 newTransform = ProcessTransform(newMat);

    // 处理节点所有的网格（如果有的话）
    for (uint32_t i = 0; i < node->mNumMeshes; i++)
    {
        aiMesh* mesh = scene->mMeshes[node->mMeshes[i]];
        
        processMeshes.push_back(mesh);
        submeshes.emplace_back();       // aiNode下面的每一个aiMesh
        submeshes.back().transform = newTransform;
    }
    // 接下来对它的子节点重复这一过程
    for (uint32_t i = 0; i < node->mNumChildren; i++)
    {
        ProcessNode(node->mChildren[i], scene, processMeshes, newMat);
    }
}

// 摊平合并：节点变换烘焙进顶点→按材质分组拼接三角形（Section连续）→
// 全模型焊接（位相同顶点去重，键=position+normal+texCoord，硬边/UV缝天然不焊）→
// 合并网格上全量mikktspace切线重算（邻接来自焊接后的最终索引）→ 模型级bounds。
// 产物：flattenedMesh + sections；case A自此不再消费submesh.transform/submesh.mesh
void Model::Flatten()
{
    sections.clear();

    // 0. 材质分组（保持首现顺序，Section序稳定）——模型材质指针为唯一分组键（v2裁定：loadMaterials踢掉，恒加载，Section边界权威）
    std::vector<std::vector<uint32_t>> groups;              // 组 -> submesh下标列表
    std::vector<MaterialRef> groupMaterialRef;              // 组 -> 材质资产（sectionMaterials用）
    
    {
        std::unordered_map<Material*, uint32_t> groupIndexOf;   // 材质 -> 组的下标
        for(uint32_t i = 0; i < submeshes.size(); i++)
        {
            MaterialRef matRef = i < materials.size() ? materials[i] : nullptr;
            Material* mat = matRef.get();
            auto it = groupIndexOf.find(mat);
            if(it == groupIndexOf.end())
            {
                groupIndexOf[mat] = (uint32_t)groups.size();
                groups.push_back({});
                groupMaterialRef.push_back(matRef);
            }
            groups[groupIndexOf[mat]].push_back(i);
        }
    }

    // 1. 通道存在性：缺失通道由Merge并集补齐自管；tangentSpace开启时切线在合并后统一重算——
    //    重算需要normal+texCoord齐备（骨骼通道不搬运，与cluster路径同款约束）
    const bool regenTangent = processSetting.tangentSpace;
    if(regenTangent)
    {
        bool hasNormal = false, hasTexCoord = false;
        for(auto& submesh : submeshes)
        {
            hasNormal   |= submesh.mesh->HasNormal();
            hasTexCoord |= submesh.mesh->HasTexCoord();
        }
        if(!hasNormal || !hasTexCoord)
            ENGINE_LOG_INFO("Try to regenerate tangent space on flattened mesh but missing normal/texCoord!");
    }

    flattenedMesh = std::make_shared<Mesh>();   // MeshRef化：每次摊平换新实例，Build直传+就地焊接（旧clear块随值成员退役）
    Mesh& out = *flattenedMesh;
    out.name = "Flattened";

    // v2拼接期逐顶点Section标签（组内顶点只被本组三角引用——组=材质分组，标签唯一良定义；
    // 焊接键含此列=材质缝两侧同位顶点不焊，缝wedge化）
    std::vector<uint32_t> vertexSections;
    vertexSections.reserve(out.position.size());

    // 2. 逐组烘焙+拼接：三角按组连续（Section区间天然连续）；顶点按组序追加，焊接在后面统一做
    for(uint32_t g = 0; g < groups.size(); g++)
    {
        const uint32_t firstIndex = (uint32_t)out.index.size();
        uint32_t triangleCount = 0;

        for(uint32_t subIndex : groups[g])
        {
            const SubmeshData& submesh = submeshes[subIndex];

            // transform×齐次 + normalMatrix方向烘焙
            //   + 缺席通道默认补齐 + 裸追加不压缩（weld由RemapMesh统一做）——MergeOptions四旋钮承载
            MergeOptions opts;
            opts.applyTRS = true;
            opts.transform = submesh.transform;
            opts.fillMissingChannels = true;
            opts.dedupVertices = false;     // 裸追加：顶点按源序全量搬运，与下方逐顶点Section标签同数对齐
                                            //   （默认true=按引用压缩会让标签数≠顶点数→RemapMesh拒焊；压缩统一交给焊接做）
            out.Merge(*submesh.mesh, opts);

            vertexSections.insert(vertexSections.end(), submesh.mesh->position.size(), g);
            triangleCount += submesh.mesh->TriangleNum();
        }

        SectionData section = {};
        section.firstIndex = firstIndex;
        section.triangleCount = triangleCount;
        section.materialID = groupMaterialRef[g] ? groupMaterialRef[g]->GetMaterialID() : 0;
        section.firstSubmesh = groups[g].empty() ? 0 : groups[g][0];
        sections.push_back(section);
        sectionMaterials.push_back(groupMaterialRef[g]);
    }
    // 3. 焊接：全模型位相同顶点去重（assimp smoothNormal路径跳过了JoinIdenticalVertices，此处补上）
    //    MeshOptimizor::RemapMesh = meshopt_generateVertexRemapMulti：streams=pos+uv+normal位级相等，与旧手写32B键同语义
    //    （color/tangent不进键：tangent随后mikktspace重算；color不参与=新旧两版一致的既定语义）
    //    顶点序换索引首用序、三角序不变→Section窗口(firstIndex/triangleCount)原样有效；未引用顶点顺带剔除
    //    v2标签列进键——材质缝两侧同位顶点不焊（缝wedge化，cluster层简化守恒的地基）
    //    （MeshRef化后就地remap：RemapMesh本就原地操作*mesh不保留所有权，旧"move进堆→remap→move回"中转全退役）
    MeshOptimizor::RemapMesh(flattenedMesh, &vertexSections);

    // 3.5 切线通道存在性（旧内联循环hasTangent=!regenTangent规则保留）：不重算切线时通道恒存在——
    //     Merge的并集补齐只在"有源持有"时建通道，全缺形态在此补默认(1,0,0,1)（重算形态由第4步assign建立）
    if(!regenTangent && out.HasPosition() && !out.HasTangent())
        out.tangent.assign(out.position.size(), Vec4(1.0f, 0.0f, 0.0f, 1.0f));

    // v2逐三角Section账本（Section窗口扫描——组连续+三角序不变=窗口权威；步2整模型直切的簇标签源）
    // 唯一读者=BuildNaniteFromSections，case A不再构建
    if(processSetting.generateNanite)
    {
        flattenedTriangleSections.assign(out.index.size() / 3, 0);
        for(uint32_t i = 0; i < sections.size(); i++)
            for(uint32_t t = sections[i].firstIndex / 3; t < sections[i].firstIndex / 3 + sections[i].triangleCount; t++)
                flattenedTriangleSections[t] = i;
    }

    // 4. 切线重算：合并网格上全量mikktspace（一次TangentSpace().Generate；手性fSign由mikktspace产出，mTangents w=1硬编码债就此清偿）
    if(regenTangent && out.HasPosition() && out.HasNormal() && out.HasTexCoord() && !out.index.empty())
    {
        out.tangent.assign(out.position.size(), Vec4(1.0f, 0.0f, 0.0f, 1.0f));
        TangentSpace tangentCalculator = TangentSpace();
        tangentCalculator.Generate(&out);
    }

    // 5. 模型级bounds（摊平后scale已烘进顶点，localScale恒1）
    if(!out.position.empty())
    {
        out.aabb = AxisAlignedBox(out.position[0], Vec3::Zero());
        for(auto& p : out.position) out.aabb.Merge(p);
        out.sphere = BoundingSphere(out.aabb);
        out.box = BoundingBox(out.aabb);
    }

    // —— 临时探针（TOY_SECTION_DIAG=1；量完即撤；12-06 稀疏桶案资产侧问题）：Section(=aiMesh×
    //   材质组窗口，FBX 最细存活单元)粒度空间局部性度量——回答"资产结构能否当 CLAS 顶层播种" ——
    //   sah          = Σsection盒表面积/并集盒表面积   （section 间重叠/散布）
    //   boxDiag/model= section盒对角/模型对角           （局部性主判据：健康≈百分之几，散罐≈0.3+）
    //   empty        = section盒表面积/Σ三角形面积      （盒内空隙度，与 MipDiag 同口径可对照）
    if(std::getenv("TOY_SECTION_DIAG") && std::getenv("TOY_SECTION_DIAG")[0] == '1' && !out.position.empty())
    {
        const float modelDiag = (out.box.maxBound - out.box.minBound).norm();
        std::vector<float> diagFrac, empty;
        float sumBoxSA = 0, worstEmpty = 0;
        uint32_t worstSec = 0, big30 = 0, big50 = 0;
        Vec3 uMin = Vec3::Constant(3.402823466e+38F), uMax = Vec3::Constant(-3.402823466e+38F);
        for(uint32_t s = 0; s < sections.size(); s++)
        {
            const uint32_t idxBegin = sections[s].firstIndex;
            const uint32_t idxEnd = idxBegin + sections[s].triangleCount * 3;
            Vec3 sMin = Vec3::Constant(3.402823466e+38F), sMax = Vec3::Constant(-3.402823466e+38F);
            float triArea = 0;
            for(uint32_t i = idxBegin; i + 2 < idxEnd && i + 2 < out.index.size(); i += 3)
            {
                const Vec3& p0 = out.position[out.index[i + 0]];
                const Vec3& p1 = out.position[out.index[i + 1]];
                const Vec3& p2 = out.position[out.index[i + 2]];
                sMin = sMin.cwiseMin(p0).cwiseMin(p1).cwiseMin(p2);
                sMax = sMax.cwiseMax(p0).cwiseMax(p1).cwiseMax(p2);
                triArea += 0.5f * ((p1 - p0).cross(p2 - p0)).norm();
            }
            const Vec3 ext = sMax - sMin;
            const float boxSA = 2.0f * (ext.x()*ext.y() + ext.y()*ext.z() + ext.z()*ext.x());
            uMin = uMin.cwiseMin(sMin); uMax = uMax.cwiseMax(sMax);
            sumBoxSA += boxSA;
            const float frac = ext.norm() / std::max(modelDiag, 1e-9f);
            diagFrac.push_back(frac);
            if(frac > 0.3f) big30++;
            if(frac > 0.5f) big50++;
            const float e = boxSA / std::max(triArea, 1e-9f);
            empty.push_back(e);
            if(e > worstEmpty) { worstEmpty = e; worstSec = s; }
        }
        const Vec3 ue = uMax - uMin;
        const float unionSA = 2.0f * (ue.x()*ue.y() + ue.y()*ue.z() + ue.z()*ue.x());
        auto pct = [](std::vector<float>& v, float q) -> float {
            if(v.empty()) return 0.0f;
            std::sort(v.begin(), v.end());
            return v[(size_t)std::min((size_t)(q * (v.size() - 1)), v.size() - 1)];
        };
        LOG_DEBUG("[NaniteSectionDiag] model tris=%u sections=%u modelDiag=%.3f\n",
            (uint32_t)(out.index.size() / 3), (uint32_t)sections.size(), modelDiag);
        LOG_DEBUG("[NaniteSectionDiag] sah=%.2f | boxDiag/model p50=%.3f p90=%.3f | >30%%: %u >50%%: %u | empty p50=%.1f p90=%.1f | worst sec=%u (mat=%u) empty=%.1f\n",
            sumBoxSA / std::max(unionSA, 1e-9f),
            pct(diagFrac, 0.5f), pct(diagFrac, 0.9f), big30, big50,
            pct(empty, 0.5f), pct(empty, 0.9f),
            worstSec, sections[worstSec].materialID, worstEmpty);
    }

    totalIndex = out.index.size();
    totalVertex = out.position.size();

    // 阶段扫尾：源submesh网格通道已由上方Merge消费完毕，双路径无后续通道读者——
    // 通道释放（Mesh壳+name/bounds/bone字段保留：case A的MRC bounds走FlattenedMesh、资产面板读name/bone（AssetWidget已删，需时git考古）、
    // legacy cluster死分支的Submesh(i).mesh->sphere臂靠壳保持安全）
    for(auto& submesh : submeshes)
        if(submesh.mesh)
            submesh.mesh->ClearVertexChannels();
    materials.clear();  // ★载入段分组键输入用毕即死（Section域权威=sectionMaterials/组件材质表；序列化bind同批删
}

// v2刀2-2a-step0→2-3步2演化史：摊平产物按Section重建submesh+逐Section虚拟网格（2a-step0）→
// v2**整模型单类直切（UE原形）**——Section只是材质域（逐三角账本/页票据/覆盖域平铺表
// 的组件键），不再是切割/分区边界；★husk重建已删；
// 单次VirtualMesh::Build（输入=flattenedMesh全局+全账本）→单棵模型级fanout4树（多根森林）。
void Model::BuildNaniteFromSections()
{
    // per-Section行/材质表键双双Section化后husk零消费——
    //   submeshes保持Flatten输出的源网格记录（编辑器资产面板展示用，通道已在Flatten尾ClearVertexChannels瘦身）
    // 正名刀后Model::materials（载入序per-submesh数组）
    //   在Flatten后零读者（GetMaterial已退役；Section域权威=sectionMaterials/组件材质表）——喂死成员的余温。
    //   ⚠️成员本体保留：materials是Flatten分组键输入，不可删clear

    // 整模型单类直切：一次Build（输入=摊平全网格+逐三角账本；簇可跨材质，材质缝wedge锁定）
    // clusterGroups=Build期transient产物，树建完即弃
    std::vector<MeshClusterGroup> clusterGroups;
    {
        naniteVirtualMesh = std::make_shared<VirtualMesh>();
        naniteVirtualMesh->Build(flattenedMesh, clusterGroups, &flattenedTriangleSections);     // Build只读（簇mesh自紧凑化拷贝）；MeshRef化直传，wholeMesh全量拷贝退役
    }

    // 统计
    totalClusterCnt = (uint32_t)naniteVirtualMesh->clusters.size();
    totalClusterMaxMip = 0;
    for(auto& clusterGroup : clusterGroups)
        totalClusterMaxMip = std::max(totalClusterMaxMip, clusterGroup.mipLevel);
    ENGINE_LOG_INFO("Nanite build (flatten front-end, whole-model cut). sections: {}, total clusters: {}, max miplevel: {}",
        (uint32_t)submeshes.size(), totalClusterCnt, totalClusterMaxMip);

    // v2页打包——全模型簇粗→细线性序贪心装箱（混层住页，128KB/258上限）
    {
        // 收集序：簇向量=按mipLevel升序连续分块（Build自底向上：ClusterTriangles先推全lod0块，
        // 父簇逐层尾追加MeshCluster.cpp BuildParentClusters）——倒序按块扫即得粗→细线性序，
        // 层内保持原簇序=局部性（与stable_sort降序逐位同，免OrderEntry）
        std::vector<const MeshCluster*> clusters;
        clusters.reserve(totalClusterCnt);
        naniteClusterRefs.reserve(totalClusterCnt);
        uint32_t levelEnd = (uint32_t)naniteVirtualMesh->clusters.size();
        while(levelEnd > 0)
        {
            const uint32_t level = naniteVirtualMesh->clusters[levelEnd - 1]->mipLevel;
            uint32_t levelBegin = levelEnd;
            while(levelBegin > 0 && naniteVirtualMesh->clusters[levelBegin - 1]->mipLevel == level) levelBegin--;
            for(uint32_t c = levelBegin; c < levelEnd; c++)
            {
                clusters.push_back(naniteVirtualMesh->clusters[c].get());
                naniteClusterRefs.push_back({c, {}});
            }
            levelEnd = levelBegin;
        }

        std::vector<NaniteClusterPageAssignment> assignments;
        BuildNanitePages(clusters, nanitePages, assignments);
        for(uint32_t i = 0; i < assignments.size(); i++) naniteClusterRefs[i].where = assignments[i];

        // CPU检测台：逐簇解包比对（位置/索引逐位+元数据+票据对账账本）+页填充dump与汇总统计（函数内LOG_DEBUG）
        VerifyNanitePages(clusters, nanitePages, assignments);

        // 统一收容（RenderNaniteManager：GPU上传+全局页号——树叶引用打包用全局页号，先取基号）
        const uint32_t pageBase = EngineContext::Render()->GetNaniteManager()->UploadNanitePages(this, nanitePages);

        // v2层级树——**模型级单树单次构建**（fanout4多根森林；逐section建树退役）
        std::vector<uint32_t> wherePacked(naniteVirtualMesh->clusters.size(), 0xFFFFFFFFu);
        for(auto& ref : naniteClusterRefs)
            wherePacked[ref.clusterIndex] = ((pageBase + ref.where.pageIndex) << 16) | ref.where.clusterInPage;

        BuildNaniteHierarchy(naniteVirtualMesh->clusters, clusterGroups, wherePacked, naniteHierarchy);
        VerifyNaniteHierarchy(naniteVirtualMesh->clusters, clusterGroups, wherePacked,
            naniteHierarchy.nodes, naniteHierarchy.attachedRefs,
            naniteHierarchy.roots.data(), (uint32_t)naniteHierarchy.roots.size());      // 统计行已收编函数尾部

        EngineContext::Render()->GetNaniteManager()->UploadNaniteHierarchy(this,
            naniteHierarchy.nodes, naniteHierarchy.attachedRefs, naniteHierarchy.roots);

        // clasp自建（页数据装配descs+u32索引物化+NV批量build一体构造）——
        //   装配读nanitePages CPU体（下方阶段扫尾整表释放），且须在页上传（vertexSource直引GPU页buffer）之后；
        //   随后manager帧域注册（全局表段/carve/cblas/喂数扩容）
        BuildClusterAccelerationStructurePool();
        EngineContext::Render()->GetRayTraceManager()->RegisterNaniteRTAsset(this);

        // per-cluster CPU mesh副本释放——build链（简化/密封/页打包/页验尸/树/树验尸）
        //   全部消费在上方完成；GPU侧=页buffer（CLAS BDA直引页内地址零物化），下游零读者（grep实证：
        //   cluster->mesh消费者=Model.cpp tempMesh合并[随过渡BLAS退役删除]+MeshCluster构建期内部）
        for(auto& cluster : naniteVirtualMesh->clusters)
            cluster->mesh = nullptr;
    }

    // 阶段扫尾：本阶段消费完且无后续读者的数据就地释放——
    // ③flattenedMesh通道（读者只剩case A上传路径；bounds=Mesh字段原地活，FlattenedMesh()访问器零改动）
    // ⑤flattenedTriangleSections（唯一读者=上方Build；case A已由Flatten侧generateNanite门不建）
    // ①nanitePages CPU体（最后读者=上方UploadNanitePages/UploadHierarchy模拟器/BuildNaniteCLAS，grep实证；
    //   整表释放含Finalize暂存段=
    flattenedMesh->ClearVertexChannels();
    std::vector<uint32_t>().swap(flattenedTriangleSections);
    std::vector<NanitePage>().swap(nanitePages);

    // naniteVirtualMesh整体释放——build链（簇构建/页打包/树/两verify/CLAS/模拟器）全消费在上方完成；
    //   运行时读者=OBJECTS行bounds（MRC刀B2改读FlattenedMesh）→零读者（grep实证）
    naniteVirtualMesh = nullptr;
}

// case A（非nanite）GPU资源构建独立函数——模型级buffer对+经典BLAS
// （nanite=页数据+薄顶盖IMPLICIT，几何资源住所两态互斥：要么buffer对要么页数据）。LoadFromFile尾部调用
// 
void Model::BuildCaseAGPUResources()
{
    // 路由门在调用点（LoadFromFile尾部：!generateNanite才调）——函数体纯case A构建

    vertexBuffer = std::make_shared<VertexBuffer>();
    vertexBuffer->SetPosition(flattenedMesh->position);
    vertexBuffer->SetNormal(flattenedMesh->normal);
    vertexBuffer->SetTangent(flattenedMesh->tangent);
    vertexBuffer->SetTexCoord(flattenedMesh->texCoord);
    vertexBuffer->SetColor(flattenedMesh->color);
    indexBuffer = std::make_shared<IndexBuffer>();
    indexBuffer->SetIndex(flattenedMesh->index);
    
#if ENABLE_RAY_TRACING
    // v2每模型一个BLAS、每Section一个geometry窗口（共享单buffer对，IB窗口切片）
    RHIBottomLevelAccelerationStructureInfo blasInfo = {};
    blasInfo.vertexBuffer = vertexBuffer->positionBuffer;
    blasInfo.indexBuffer = indexBuffer->buffer;
    blasInfo.vertexStride = sizeof(Vec3);
    blasInfo.vertexOffset = 0;
    blasInfo.vertexCount = vertexBuffer->positionBuffer->GetInfo().size / blasInfo.vertexStride;    // position字节数/步长=真实顶点数
    for(auto& section : sections)
        blasInfo.geometrySlices.push_back({ section.triangleCount, uint32_t(section.firstIndex * sizeof(uint32_t)) });

    blas = EngineContext::RHI()->CreateBottomLevelAccelerationStructure(blasInfo);
#endif

    // 阶段扫尾：flattenedMesh通道已上传进buffer对+BLAS（几何真身只住GPU）——
    // 通道就地释放；bounds=Mesh字段原地活（MRC case A分支读FlattenedMesh().sphere/box零感知）
    flattenedMesh->ClearVertexChannels();
}

// clasp自建（原RenderRayTraceManager::BuildNaniteCLAS前半段的资产域搬迁——
// 装配读的是Model私有页数据，落回Model消掉"manager隔访问器掏私有嵌套"的错位）。帧域后半段
// （全局表段/carve/cblas/喂数扩容）在manager::RegisterNaniteRTAsset。
// nanitePages CPU体释放前+全局页buffer上传后
void Model::BuildClusterAccelerationStructurePool()
{
    auto naniteManager = EngineContext::Render()->GetNaniteManager();
    const uint32_t pageBase = naniteManager->GetModelPageBase(this);
    if(pageBase == 0xFFFFFFFFu)
    {
        ENGINE_LOG_WARN("[CLAS] model not registered in nanite manager, skip");
        return;
    }

    // UE从不直接喂u16（其页索引变宽打包→StreamOut物化32bit再build，
    //   NaniteClusterRayTracing.usf:5——驱动16bit路径疑似缺测试
    //  （1-tri钳30ms vs 全tri 625ms：成本随CLAS内tri数爆炸）。页u16真实域展开为u32入per-model暂存buffer
    //   （Σ真实tri×12B≈4.3MB全场景），位置仍页直引（UE同为物化但值等价）
    std::vector<RHIClusterBuildDescNV> descs;
    descs.reserve(naniteClusterRefs.size());
    std::vector<uint32_t> stagingIndices;
    std::vector<uint64_t> clusterIndexOffsets;              // 逐簇u32暂存字节偏移
    uint64_t stagingCursor = 0;
    for(uint32_t i = 0; i < naniteClusterRefs.size(); i++)
    {
        const NaniteClusterPageRef& ref = naniteClusterRefs[i];
        const NanitePage& page = nanitePages[ref.where.pageIndex];
        const NanitePageHeader& header = *reinterpret_cast<const NanitePageHeader*>(page.bytes.data());
        const NaniteClusterAddress& row = page.addresses[ref.where.clusterInPage];

        // 页u16真实域→u32展开（ghost凑位不进build=triangleCountReal前缀）
        const uint8_t* u16Base = page.bytes.data() + header.indicesOffset + (size_t)row.indexOffset * 2;
        clusterIndexOffsets.push_back(stagingCursor);
        for(uint32_t t = 0; t < row.triangleCountReal * 3; t++)
        {
            const uint16_t lo = u16Base[t * 2];
            const uint16_t hi = u16Base[t * 2 + 1];
            stagingIndices.push_back(uint32_t(lo) | (uint32_t(hi) << 8));    // 页字节=小端u16对（原写法hi<<16=索引值全错，u32实验被污染无效）
        }
        stagingCursor += (uint64_t)row.triangleCountReal * 3 * 4;

        const uint64_t pageByteBase = (uint64_t)(pageBase + ref.where.pageIndex) * NANITE_PAGE_SIZE;
        RHIClusterBuildDescNV d = {};
        d.vertexByteOffset = pageByteBase + header.positionsOffset + (uint64_t)row.positionOffset * 12;   // f32×3连续（页直引）
        d.indexByteOffset = 0;      // 暂存上传后回填
        d.triangleCount = row.triangleCountReal;
        d.vertexCount = row.vertexCount;
        d.clusterID = ((pageBase + ref.where.pageIndex) << 16) | ref.where.clusterInPage;
        descs.push_back(d);
    }
    if(descs.empty()) return;    // 零几何无CLAS（注册侧同守卫）

    // per-model索引暂存（永久资产，保活进clasp资源）
    RHIBufferRef indexStaging = EngineContext::RHI()->CreateBuffer({
        .size = stagingCursor ? stagingCursor : 4,
        .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
        .type = RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING,    // build input要BUILD_INPUT_READ_ONLY（RT类型一枚携带）
        .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});
    indexStaging->SetDebugName("CLASIdxStaging_" + std::to_string(stagingCursor / 1024) + "KB");   // 刀E命名后置API
    memcpy(indexStaging->Map(), stagingIndices.data(), stagingIndices.size() * 4);
    for(uint32_t i = 0; i < descs.size(); i++)
        descs[i].indexByteOffset = clusterIndexOffsets[i];

    RHIClusterAccelerationStructureInfoNV buildInfoNV = {};
    buildInfoNV.vertexSourceBuffer = naniteManager->GetGlobalPageBuffer();
    buildInfoNV.indexSourceBuffer = indexStaging;
    buildInfoNV.descs = std::move(descs);
    clasp = EngineContext::RHI()->CreateClusterAccelerationStructuresNV(buildInfoNV);   // 建造一体构造（EXPLICIT，immediate submit）
}

Mat4 Model::ProcessTransform(aiMatrix4x4 mat)
{
    Mat4 newMat;
    newMat(0, 0) = mat.a1;
    newMat(0, 1) = mat.a2;
    newMat(0, 2) = mat.a3;
    newMat(0, 3) = mat.a4;
    newMat(1, 0) = mat.b1;
    newMat(1, 1) = mat.b2;
    newMat(1, 2) = mat.b3;
    newMat(1, 3) = mat.b4;
    newMat(2, 0) = mat.c1;
    newMat(2, 1) = mat.c2;
    newMat(2, 2) = mat.c3;
    newMat(2, 3) = mat.c4;
    newMat(3, 0) = mat.d1;
    newMat(3, 1) = mat.d2;
    newMat(3, 2) = mat.d3;
    newMat(3, 3) = mat.d4;
    //newMat.transposeInPlace();

    return newMat;
}

void Model::ProcessMesh(aiMesh* mesh, const aiScene* scene, int index)
{
    std::shared_ptr<Mesh> submesh = std::make_shared<Mesh>();

    // 处理顶点位置
    submesh->position = std::vector<Vec3>(mesh->mNumVertices);
    for (uint32_t i = 0; i < mesh->mNumVertices; i++)
    {         
        submesh->position[i](0) = mesh->mVertices[i].x;
        submesh->position[i](1) = mesh->mVertices[i].y;
        submesh->position[i](2) = mesh->mVertices[i].z;       
    }

    // 处理顶点法线
    if (mesh->mNormals) 
    {
        submesh->normal = std::vector<Vec3>(mesh->mNumVertices);
        for (uint32_t i = 0; i < mesh->mNumVertices; i++)
        {  
            submesh->normal[i](0) = mesh->mNormals[i].x;
            submesh->normal[i](1) = mesh->mNormals[i].y;
            submesh->normal[i](2) = mesh->mNormals[i].z;
        }
    }

    // 处理顶点颜色
    if (mesh->mColors[0])
    {
        submesh->color = std::vector<Vec3>(mesh->mNumVertices);
        for (uint32_t i = 0; i < mesh->mNumVertices; i++)
        {  
            submesh->color[i](0) = mesh->mColors[0][i].r;
            submesh->color[i](1) = mesh->mColors[0][i].g;
            submesh->color[i](2) = mesh->mColors[0][i].b;
        }
    }
        
    // 处理顶点纹理坐标
    if (mesh->mTextureCoords[0])
    {
        submesh->texCoord = std::vector<Vec2>(mesh->mNumVertices);
        for (uint32_t i = 0; i < mesh->mNumVertices; i++)
        {  
            submesh->texCoord[i](0) = mesh->mTextureCoords[0][i].x;
            submesh->texCoord[i](1) = mesh->mTextureCoords[0][i].y;   
        }
    }
    // if (mesh->mTextureCoords[1])
    // {
    //     submesh->texCoord = std::vector<Vec2>(mesh->mNumVertices);
    //     for (uint32_t i = 0; i < mesh->mNumVertices; i++)
    //     {  
    //         submesh->texCoord[i](0) = mesh->mTextureCoords[1][i].x;
    //         submesh->texCoord[i](1) = mesh->mTextureCoords[1][i].y;    
    //     }
    // }

    // 处理索引,已经三角面化了就全当3处理了
    submesh->index = std::vector<uint32_t>(mesh->mNumFaces * 3);

    int tempCnt = 0;
    for (uint32_t i = 0; i < mesh->mNumFaces; i++)
    {
        aiFace face = mesh->mFaces[i];
        // 每一个面只可以是三角形
        assert(face.mNumIndices == 3);
        for (uint32_t j = 0; j < face.mNumIndices; j++)
        {
            submesh->index[j + tempCnt] = face.mIndices[j];
        }
        tempCnt += face.mNumIndices;
    }

    // 处理顶点切线
    if (mesh->mTangents)
    {
        submesh->tangent = std::vector<Vec4>(mesh->mNumVertices);
        for (uint32_t i = 0; i < mesh->mNumVertices; i++)
        {  
            submesh->tangent[i](0) = mesh->mTangents[i].x;
            submesh->tangent[i](1) = mesh->mTangents[i].y;
            submesh->tangent[i](2) = mesh->mTangents[i].z;
            submesh->tangent[i](3) = 1.0f;  //最后一位为符号(手性)
        }
    }
    else if (processSetting.tangentSpace)   
    {
        if (submesh->position.size() == 0 ||
            submesh->normal.size() == 0 ||
            submesh->texCoord.size() == 0 ||
            submesh->index.size() == 0)      // 必须要有这些数据才能生成
        {
            ENGINE_LOG_INFO("Try to generate tangent space but missing necesscary datas!");
        }
        else 
        {
            submesh->tangent = std::vector<Vec4>(mesh->mNumVertices);

            TangentSpace tangentCalculator = TangentSpace();
            tangentCalculator.Generate(submesh.get());  // 需要先把上面的信息准备完成
        }     
    }

    // 处理材质（v2：loadMaterials踢掉——恒加载，Section边界权威源）
    if (mesh->mMaterialIndex >= 0)
    {
        aiMaterial* aiMaterial = scene->mMaterials[mesh->mMaterialIndex];

        if(materials[index] == nullptr) // 首次创建；后续通过序列化创建时会绑定第一次创建的材质
        {
            materials[index] = std::make_shared<Material>();
            std::shared_ptr<Texture> diffuse = LoadMaterialTexture(aiMaterial, aiTextureType_DIFFUSE);
            std::shared_ptr<Texture> normal = LoadMaterialTexture(aiMaterial, aiTextureType_NORMALS);
            std::shared_ptr<Texture> specular = LoadMaterialTexture(aiMaterial, aiTextureType_SPECULAR);

            materials[index]->SetDiffuse(diffuse);
            materials[index]->SetNormal(normal);
            //materials[index]->SetSpecular(specular);

            // ARM的获取不稳健
            materials[index]->SetARM(specular); // ? TODO

            // aiColor4D color4;
            // Vec4 vec4;
            // aiMaterial->Get(AI_MATKEY_COLOR_DIFFUSE, color4);
            // vec4 = Vec4(color4.r, color4.g, color4.b, color4.a);
            // if(!color4.IsBlack()) materials[index]->SetDiffuse(vec4);
            // ENGINE_LOG_INFO("AI_MATKEY_COLOR_DIFFUSE [{} {} {} {}]", color4.r, color4.g, color4.b, color4.a);

            // aiShadingMode mode = aiShadingMode_Flat;
            // aiMaterial->Get(AI_MATKEY_SHADING_MODEL, mode);
            // ENGINE_LOG_INFO("AI_MATKEY_SHADING_MODEL [{}]", (int)mode);

            // ENGINE_LOG_INFO("AI_MATKEY_METALLIC_FACTOR [{}]", data);
            // aiMaterial->mProperties[0]->mKey.C_Str();


            // for(int i = 0; i < aiMaterial->mNumProperties; i++)
            // {
            //     ENGINE_LOG_INFO("[{}]", aiMaterial->mProperties[i]->mKey.C_Str());
            // }



            // TODO 并行加载
            // materials[index] = std::make_shared<Material>();
            // EngineContext::ThreadPool()->AddQueuedWork([this, index, aiMaterial](){
            //     std::shared_ptr<Texture> diffuse = LoadMaterialTexture(aiMaterial, aiTextureType_DIFFUSE);
            //     materials[index]->SetDiffuse(diffuse);
            // }, ENGINE_THREAD_TYPE_RHI);
            // EngineContext::ThreadPool()->AddQueuedWork([this, index, aiMaterial](){
            //     std::shared_ptr<Texture> normal = LoadMaterialTexture(aiMaterial, aiTextureType_NORMALS);
            //     materials[index]->SetNormal(normal);
            // }, ENGINE_THREAD_TYPE_RHI);
            // EngineContext::ThreadPool()->AddQueuedWork([this, index, aiMaterial](){
            //     std::shared_ptr<Texture> specular = LoadMaterialTexture(aiMaterial, aiTextureType_SPECULAR);
            //     materials[index]->SetSpecular(specular);
            // }, ENGINE_THREAD_TYPE_RHI);
        }
    }

    // 处理骨骼
    if (mesh->HasBones())   ExtractBoneWeights(submesh.get(), mesh, scene);

    // 处理包围盒
    submesh->aabb = AxisAlignedBox(submesh->position[0], Vec3::Zero());
    for (uint32_t i = 0; i < mesh->mNumVertices; i++)   submesh->aabb.Merge(submesh->position[i]);
    submesh->sphere = BoundingSphere(submesh->aabb);
    submesh->box = BoundingBox(submesh->aabb);

    // 处理mesh名称
    submesh->name = std::string(mesh->mName.C_Str());

    // 顶点缓存优化
    // MeshOptimizor::OptimizeMesh(submesh);

    // 添加到mesh asset
    // sourceMaterialIndex已终删
    submeshes[index].mesh = submesh;

    // v2cluster/虚拟网格构建自此迁出（摊平=万能前端）——统一在LoadFromFile尾部的
    // Flatten()+BuildNaniteFromSections()按Section粒度构建（烘焙/焊接/切线已就绪后的几何才是切簇输入）
}

void Model::ExtractBoneWeights(Mesh* submesh, aiMesh* mesh, const aiScene* scene)
{
    submesh->boneIndex = std::vector<IVec4>(mesh->mNumVertices);
    submesh->boneWeight = std::vector<Vec4>(mesh->mNumVertices);

    // 将骨骼相关信息初始化
    for(int i = 0; i < mesh->mNumVertices; i++)
    {
        for (int j = 0; j < 4; j++)
        {
            submesh->boneIndex[i](j) = -1;
            submesh->boneWeight[i](j) = 0.0f;
        }
    }

    // 遍历骨骼
    for (uint32_t index = 0; index < mesh->mNumBones; ++index)
    {
        int boneIndex = -1;
        std::string boneName = mesh->mBones[index]->mName.C_Str();

        bool find = false;
        for(int i = 0; i < submesh->bone.size(); i++)
        {
            if(submesh->bone[i].name.compare(boneName) == 0)
            {
                boneIndex = submesh->bone[i].index;
                find = true;
                break;
            }
        }
        if (!find)
        {
            BoneInfo newBoneInfo;
            newBoneInfo.index = (int)submesh->bone.size();
            newBoneInfo.name = boneName;
            for (int i = 0; i < 4; i++)
            {
                for (int j = 0; j < 4; j++)
                {
                    newBoneInfo.offset(i, j) = mesh->mBones[index]->mOffsetMatrix[i][j];
                }
            }
            newBoneInfo.offset.transposeInPlace();  // 要做一个转置？
            newBoneInfo.name = std::string(boneName);
            submesh->bone.push_back(newBoneInfo);

            boneIndex = newBoneInfo.index;
        }

        auto weights = mesh->mBones[index]->mWeights;
        int numWeights = mesh->mBones[index]->mNumWeights;

        // 处理和该骨骼相关的顶点
        for (int weightIndex = 0; weightIndex < numWeights; ++weightIndex)
        {
            int vertexId = weights[weightIndex].mVertexId;
            float weight = weights[weightIndex].mWeight;

            for (int i = 0; i < 4; ++i)
            {
                if(submesh->boneIndex[vertexId](i) < 0)
                {
                    submesh->boneIndex[vertexId](i) = boneIndex;
                    submesh->boneWeight[vertexId](i) = weight;
                    break;
                }
            }
        }
    }
}

std::shared_ptr<Texture> Model::LoadMaterialTexture(aiMaterial* mat, aiTextureType type)
{
    for (unsigned int i = 0; i < mat->GetTextureCount(type); i++)   //可以有很多个，只用了一个
    {
        aiString str;
        mat->GetTexture(type, i, &str);

        std::string texturePath = EngineContext::File()->RemoveFilename(path).append("/").append(str.C_Str());

        if(processSetting.forcePngTexture)
            texturePath = EngineContext::File()->ReplaceExtension(texturePath, "png");

        auto iter = textureMap.find(texturePath);   // 先从缓存中找
        if(iter != textureMap.end())    return iter->second;
        else
        {
            ENGINE_LOG_INFO("Loading texture [{}]...", texturePath);
            std::shared_ptr<Texture> texture = std::make_shared<Texture>(texturePath);
            textureMap[texturePath] = texture;
            return texture;
        }
    }
    return nullptr;
}