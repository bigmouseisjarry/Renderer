#pragma once

#include "Core/Math/Math.h"
#include "Core/Util/IndexAlloctor.h"
#include "Function/Render/RHI/RHI.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "RenderStructs.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

RHIBackendRef GlobalRHIBackend();   // TODO 避免模板类的循环引用


// 对顶点数据如何进行抽象? ////////////////////////////////////////////////////////////////////////////////////

// 如何组织顶点数据? 	顶点数据的通道数不应该固定，应该一个通道一个buffer:  
//      每个通道一个独立 buffer，绑定多个vertex stream       (SoA) 
//      一个 buffer 内交错存储所有通道，逐vertex 连续        (AoS)

// 顶点数据输入?  		
//      Vertex buffer                               (传统管线，通过 layout(location=N) in) 
//      Vertex buffer + Storage buffer(动画)        (静态顶点用 VB，动画数据用 SSBO)
//      Storage buffer(间接绘制)                    (完全不用 VB，顶点从 SSBO 读取)

// 动画到底该怎么计算?  
//      纹理                                  (把骨骼变换矩阵存到纹理，vertex shader 纹理采样)
//      Storage buffer                        (变换矩阵存 SSBO)
//      计算好放到Vertex buffer(光追?)        (CPU/GPU 先算好变形后的顶点，写入 VB)

// 同一个 mesh 在不同 pass 需要不同顶点输入,例如阴影pass(depth only pass)和G-buffer pass
// 1. 固定mesh pass的着色器,那么需要固定顶点输入:
//      每个 pass 有自己的 shader，shader固定顶点输入；顶点工厂提供多种输入流（如 阴影pass所需的position-only 和 G-buffer pass 所需的full）
//      UE 的方法：FVertexFactory 提供 FLocalVertexBuffer 的不同流
// 
// 2. 各个mesh pass允许override着色器,只固定输出,可以提供更灵活的绘制;
//      更复杂的着色器管理,合批等处理

// 为了兼容不同的顶点输入，有限的几个办法：
// 1. 每种布局写一个shader:
//      组合爆炸，不现实；
// 
// 2. 单个shader，使用变体来做区别
//      (UE抽象了permutation数组，Unity在ShaderLab里声明和处理，都需要管理多次编译)
// 
// 3. 固定顶点输入，通过buffer传参来告知各通道是否有效，包装一层函数来做顶点信息获取
//      (实测Vulkan验证层会报错不影响运行，可以用dynamic input state规避报错)
// 
// 4. 放弃顶点输入，全部走Storage buffer，甚至Index buffer也可以放弃

// 一个mesh也可能经virtual mesh的处理等,间接绘制使用完全不同的一套专用的路径?
// 存各个通道流的索引,只输入index buffer,那各个mesh pass的处理应该都可以固定下来

// 顶点数据的存储 ///////////////////////////////////////////////////////////////////////////////////////////////

// https://www.reddit.com/r/vulkan/comments/194uo6a/performance_difference_between_vertex_buffer_and/
// 在bindless，indirect，raytracing，meshshader之类新技术的视角下 Vertex buffer实在是鸡肋无比
// 缺点：renderdoc等无法调试，移动端不支持，在NV等有特定的顶点处理硬件的GPU上会有少量的性能损失
// 优点：SRV,UAV资源的访问读取太重要了；使用空的顶点输入也更有利于PSO的绘制合并做batch
// https://github.com/KhronosGroup/Vulkan-Docs/blob/main/proposals/VK_EXT_device_generated_commands.adoc#vk_ext_device_generated_commands
// ……再进一步的把管线状态信息设置等也像indirect draw一样支持到compute里，真正意义上的GPU-Driven？

// ///////////////////////////////////////////////////////////////////////////////////////////////////////////

// UE的处理可以参考Engine\Shaders\Private\LocalVertexBuffer.ush, FLocalVertexBuffer, FCableSceneProxy等文件
// https://www.cnblogs.com/timlly/p/15092257.html (8.2.4和8.2.5)
// UE使用了一个顶点工厂Vertex Factory来对顶点输入进行抽象,每一个cpp的顶点工厂对应一个ush着色器文件(include)
// 顶点工厂规定了一个顶点输入的基本规范,此外还有permutation来辅助着色器的定义(#define宏控制哪些输入流在着色器有效)
// 由primitive scene proxy负责: 创建顶点工厂对象-初始化顶点缓冲的内容-将顶点缓冲绑定给顶点工厂-每帧内,将顶点工厂和材质等信息打包成FMeshBatch(动态路径)交给FMeshElementCollector,进行后续绘制处理
// 每个shader有一个对应的cpp对象,此外permutation也抽象成了对象,保存变长的一组define设置
// 在渲染线程生成渲染指令时,会根据当前的渲染状态(例如顶点工厂的哪些输入有效)来填充permutation,从视图的ShaderMap中动态筛选着色器,
// 再生成渲染指令(UE RHI commandlist给的接口是绑定着色器,内部做pipeline的cache和动态生成,绑定)

// 最终的选择 ///////////////////////////////////////////////////////////////////////////////////////////////

// 全走bindless的storage buffer吧，放弃vertex input，反正写GPU-Driven和光追就完全用不上
// 此处VertexBuffer从功能上和UE的Vertex Factory应该大致相当？封装顶点输入流；设计的接口也支持每帧更新？
// 不过由于Vertex Factory有顶点输入，实际还和HLSL代码相关；此处的VertexBuffer用全bindless就不用管了

class VertexBuffer
{
public:
    VertexBuffer();
    ~VertexBuffer();

    void SetPosition(const std::vector<Vec3>& position);
    void SetNormal(const std::vector<Vec3>& normal);
    void SetTangent(const std::vector<Vec4>& tangent);
    void SetTexCoord(const std::vector<Vec2>& texCoord);
    void SetColor(const std::vector<Vec3>& color);
    void SetBoneIndex(const std::vector<IVec4>& boneIndex);
    void SetBoneWeight(const std::vector<Vec4>& boneWeight);

    RHIBufferRef positionBuffer;
    RHIBufferRef normalBuffer;
    RHIBufferRef tangentBuffer;
    RHIBufferRef texCoordBuffer;
    RHIBufferRef colorBuffer;
    RHIBufferRef boneIndexBuffer;
    RHIBufferRef boneWeightBuffer;

    uint32_t vertexID = 0;
    VertexInfo vertexInfo = {
        .positionID = 0,
        .normalID = 0,
        .texCoordID = 0,
        .colorID = 0,
        .boneIndexID = 0,
        .boneWeightID = 0
    };

    inline uint32_t VertexNum() { return vertexNum; }

private:
    void SetBufferData(void* data, uint32_t size, RHIBufferRef& buffer, uint32_t& id, uint32_t slot);

    // RHIBufferRef stagingBuffer;

    uint32_t vertexNum = 0;
};
using VertexBufferRef = std::shared_ptr<VertexBuffer> ;

class IndexBuffer
{
public:
    IndexBuffer() = default;
    ~IndexBuffer();

    void SetIndex(const std::vector<uint32_t>& index);

    RHIBufferRef buffer;

    uint32_t indexID = 0;

    inline uint32_t IndexNum()      { return indexNum; }
    inline uint32_t TriangleNum()   { return indexNum / 3; }
    
private:
    uint32_t indexNum = 0;
};
using IndexBufferRef = std::shared_ptr<IndexBuffer>;

template<typename Type>
class Buffer
{
public:
    Buffer(ResourceType type = RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_UNIFORM_BUFFER, MemoryUsage usage = MEMORY_USAGE_CPU_TO_GPU)
    {
        buffer = GlobalRHIBackend()->CreateBuffer({
            .size = sizeof(Type),
            .memoryUsage = usage,
            .type = type,      
            .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});
    }

    void SetData(const Type& data)
    {
        memcpy(buffer->Map(), &data, sizeof(Type));
    }

    void SetData(const void* data, uint32_t size, uint32_t offset = 0)
    {
        memcpy((uint8_t*)buffer->Map() + offset, data, size);
    }

    void GetData(Type* data)
    {
        memcpy(data, buffer->Map(), sizeof(Type));
    }

    void GetData(void* data, uint32_t size, uint32_t offset = 0)
    {
        memcpy(data, (uint8_t*)buffer->Map() + offset, size);
    }

    RHIBufferRef buffer;
};
template<typename Type>
using BufferRef = std::shared_ptr<Buffer<Type>>;

template<typename Type, size_t arraySize>
class ArrayBuffer
{
public:
    ArrayBuffer(ResourceType type = RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_UNIFORM_BUFFER | RESOURCE_TYPE_INDIRECT_BUFFER)
    : idAlloctor(arraySize)
    {
        buffer = GlobalRHIBackend()->CreateBuffer({
            .size = arraySize * sizeof(Type),
            .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
            .type = type,      
            .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});
    }

    void SetData(const Type& data, uint32_t index)
    {
        memcpy((Type*)buffer->Map() + index, &data, sizeof(Type));
    }

    void SetData(const std::vector<Type>& data, uint32_t index = 0)
    {
        memcpy((Type*)buffer->Map() + index, data.data(), data.size() * sizeof(Type));
    }

    void SetData(const Type* data, uint32_t index = 0, uint32_t size = 1)
    {
        memcpy((Type*)buffer->Map() + index, data, size * sizeof(Type));
    }

    uint32_t Allocate()                             { return idAlloctor.Allocate(); }
    IndexRange Allocate(uint32_t size)              { return idAlloctor.Allocate(size); }
    void Release(uint32_t index)                    { idAlloctor.Release(index); }
    void Release(IndexRange range)                  { idAlloctor.Release(range); }

    RHIBufferRef buffer;

private:
    IndexAlloctor idAlloctor;
};
template<typename Type, size_t arraySize>
using ArrayBufferRef = std::shared_ptr<ArrayBuffer<Type, arraySize>>;

// 运行期尺寸、可增长、CPU映射的T数组——Buffer<T>（单元素固定体）与ArrayBuffer<T,N>（编译期容量
// 槽位竞技场+IndexAlloctor）之外的第三类：容量=加载期决定，无槽位分配（记账/偏移归持有者，
// 本类只管容量与内容保留——最小面，不加Append/count防两处记账打架）。
// 类型/旗标/用法=构造期常量：Init定死首块，Reserve重建传参=现役buffer的GetInfo()改size
//（权威单源全字段随行——sharingMode/concurrent族等不会漂；RDGPool以GetInfo()为键重建资源同款哲学）。
// Reserve=工厂建新+Pow2圆整+保内容拷贝（既有下标全部保义）+旧引用归零——回收走RHIBackend::Tick
// 的refcount 6帧宽限（6>FIF=2在飞窗口），零新增机制。
template<typename Type>
class DynamicBuffer
{
public:
    DynamicBuffer() = default;      // null态起步（manager构造期RHI未必就绪）；真创建在持有者Init()

    void Init(ResourceType type, uint64_t initialCount = 1,
        uint32_t creationFlag = BUFFER_CREATION_PERSISTENT_MAP,
        MemoryUsage usage = MEMORY_USAGE_CPU_TO_GPU)
    {
        buffer = GlobalRHIBackend()->CreateBuffer({
            .size = initialCount * sizeof(Type),
            .memoryUsage = usage,
            .type = type,
            .creationFlag = creationFlag});
        capacity = initialCount;
    }

    // 元素粒度：count≤容量→no-op返回false；否则Pow2建新+memcpy旧容量+重施debug名，返回true=发生重建。
    // 前置=已Init（buffer非null）。true时一次性锁存的下游（如set1 b30回注族）需re-回注；
    // 逐帧重读getter的RDG contract自愈无需理会
    bool Reserve(uint64_t count)
    {
        assert(buffer != nullptr && "DynamicBuffer::Reserve before Init——持有者Init期必须先建stub"
                                  "（懒建族=原Grow函数null分支的领地，DynamicBuffer没有）");
        if(count <= capacity) return false;

        uint64_t newCapacity = capacity ? capacity : 1;
        while(newCapacity < count) newCapacity *= 2;

        RHIBufferInfo info = buffer->GetInfo();
        info.size = newCapacity * sizeof(Type);
        RHIBufferRef fresh = GlobalRHIBackend()->CreateBuffer(info);

        memcpy(fresh->Map(), buffer->Map(), size_t(capacity * sizeof(Type)));

        buffer = fresh;     // 旧引用归零→RHIBackend::Tick按6帧宽限回收
        capacity = newCapacity;

        if(!debugName.empty()) buffer->SetDebugName(debugName);
        return true;
    }

    Type* Data()                        { return (Type*)buffer->Map(); }
    void SetData(const Type* data, uint64_t count, uint64_t index = 0)
                                        { memcpy(Data() + index, data, size_t(count * sizeof(Type))); }
    RHIBufferRef GetBuffer() const      { return buffer; }
    uint64_t Capacity() const           { return capacity; }
    bool Valid() const                  { return buffer != nullptr; }
    void SetDebugName(const std::string& name)
    {
        debugName = name;
        if(buffer) buffer->SetDebugName(name);
    }

private:
    RHIBufferRef buffer;
    uint64_t capacity = 0;
    std::string debugName;
};
