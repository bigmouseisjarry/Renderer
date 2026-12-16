#pragma once

#include "Core/Math/BoundingBox.h"
#include "Core/Math/Math.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>


typedef struct BoneInfo
{
    std::string name;       //骨骼名称
    int index;              //骨骼索引
    Mat4 offset;            //骨骼的局部空间偏移矩阵
} BoneInfo;

// 四旋钮正交，任意组合皆合法mesh操作——
//   useVertexSubset+vertexIndices：顶点子集抽取（只发子集内三角形的index；false=全量三角形）
//   applyTRS+transform：顶点烘焙（position=transform×齐次；normal/tangent=逆transpose方向矩阵）
//   fillMissingChannels：源缺而目标有的通道按默认值补齐（normal(0,0,1)/uv(0,0)/color(1,1,1)/tangent(1,0,0,1)）；
//     false=通道错配assert（现行行为）；true=缺席通道补默认值
//   dedupVertices：true=仅被引用顶点压缩重编号入目标（indexMap去重）；false=全量源顶点裸追加（base+源下标）
// 默认值{全false+Identity+去重} = 旧无参合并行为逐位一致
struct MergeOptions
{
    bool useVertexSubset = false;               // true=只处理vertexIndices清单内的三角形
    std::vector<uint32_t> vertexIndices;        // 顶点索引清单（值域=other.index；语义=顶点号非submesh号）

    bool applyTRS = false;                      // 是否烘焙变换
    Mat4 transform = Mat4::Identity();          // 顶点=transform×齐次；法线/切线=逆transpose方向矩阵

    bool fillMissingChannels = false;           // false=通道错配时assert（现行行为）；true=缺席通道补默认值

    bool dedupVertices = true;                  // true=仅被引用顶点压缩重编号入目标；false=全量裸追加（base+源下标）
};

class Cluster;

class Mesh
{
public:
    Mesh() = default;
    // 隐式拷贝/移动构造被抑制，全库Mesh拷贝都汇到这里。
    //   默认空options=全量合并拷贝（等价旧"空子集回退other.index"语义）；子集抽取=显式传MergeOptions
    Mesh(const Mesh& mesh, const MergeOptions& options = {});
    ~Mesh() {};

    void Merge(const Mesh& other, const MergeOptions& options = {});

    // 阶段扫尾用：顶点数据通道整体释放（swap空向量=保证归还内存），元数据字段
    // （name/aabb/sphere/box/bone）原地保留——bounds读者（FlattenedMesh()/Submesh(i).mesh->sphere）零感知
    void ClearVertexChannels();

    inline bool HasPosition() const   { return position.size(); }
    inline bool HasNormal() const     { return normal.size(); }
    inline bool HasTangent() const    { return tangent.size(); }
    inline bool HasTexCoord() const   { return texCoord.size(); }
    inline bool HasColor() const      { return color.size(); }
    inline bool HasBoneIndex() const  { return boneIndex.size(); }
    inline bool HasBoneWeight() const { return boneWeight.size(); }

    std::string name;
    AxisAlignedBox aabb;
    BoundingSphere sphere;
    BoundingBox box;

    std::vector<Vec3> position;
    std::vector<Vec3> normal;
    std::vector<Vec4> tangent;
    std::vector<Vec2> texCoord;
    std::vector<Vec3> color;
    std::vector<IVec4> boneIndex;
    std::vector<Vec4> boneWeight;

    std::vector<uint32_t> index;

    std::vector<BoneInfo> bone;

    inline uint32_t TriangleNum() { return index.size() / 3; }    //mesh所有的都是独立三角面
};
typedef std::shared_ptr<Mesh> MeshRef;

