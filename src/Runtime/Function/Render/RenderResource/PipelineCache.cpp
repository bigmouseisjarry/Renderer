#include "PipelineCache.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHIStructs.h"

#include "Function/Global/EngineContext.h"

GraphicsPipelineCache::CachedPipeline GraphicsPipelineCache::Allocate(const RHIGraphicsPipelineInfo& info)
{
    GraphicsPipelineCache::CachedPipeline ret;

    auto iter = cachedPipelines.find(info);
    if (iter != cachedPipelines.end()) {
        // SPDLOG_INFO("RHIGraphicsPipeline found in cache, creating new.\n current cachedPipelines size {}", cachedPipelines.size());
        return iter->second;
    }
    
    if(!IsValid(info))
    {
        // 判废原因由IsValid内部按分支WARN（null组件/顶点输入/接口错配/附件通道）——此处不再重复
        return { nullptr };
    }

    ret = {
        .pipeline = EngineContext::RHI()->CreateGraphicsPipeline(info)
    };
    cachedPipelines[info] = ret;
    SPDLOG_INFO("RHIGraphicsPipeline not found in cache, creating new.\n current cachedPipelines size {}", cachedPipelines.size());
    
    return ret;
}

bool GraphicsPipelineCache::IsValid(RHIGraphicsPipelineInfo info)
{
    if(!info.vertexShader || !info.fragmentShader || !info.rootSignature)
    {
        ENGINE_LOG_WARN("[PipelineCache] null component: vs={} fs={} rs={}",
            info.vertexShader != nullptr, info.fragmentShader != nullptr, info.rootSignature != nullptr);
        return false;
    }

    for(auto& input : info.vertexShader->GetReflectInfo().inputVariables)
    {
        if(input != FORMAT_UKNOWN)    // 目前使用的管线里全部bindless，所以顶点输入一定为空
        {
            ENGINE_LOG_WARN("[PipelineCache] vertex input not empty (bindless-only expected): format={}", (uint32_t)input);
            return false;
        }
    }
    if(info.geometryShader)
    {
        if(info.vertexShader->GetReflectInfo().outputVariables != info.geometryShader->GetReflectInfo().inputVariables)
        {
            ENGINE_LOG_WARN("[PipelineCache] VS/GS interface mismatch");
            return false;
        }
        if(info.geometryShader->GetReflectInfo().outputVariables != info.fragmentShader->GetReflectInfo().inputVariables)
        {
            ENGINE_LOG_WARN("[PipelineCache] GS/FS interface mismatch");
            return false;
        }
    }
    else
    {
        if(info.vertexShader->GetReflectInfo().outputVariables != info.fragmentShader->GetReflectInfo().inputVariables)
        {
            const auto& vo = info.vertexShader->GetReflectInfo().outputVariables;
            const auto& fi = info.fragmentShader->GetReflectInfo().inputVariables;
            std::string vsList, fsList;
            for(auto& f : vo) vsList += std::to_string((uint32_t)f) + " ";
            for(auto& f : fi) fsList += std::to_string((uint32_t)f) + " ";
            ENGINE_LOG_WARN("[PipelineCache] VS/FS interface mismatch: vs[{}] vs fs[{}]",
                vsList, fsList);
            return false;
        }
    }
    for(uint32_t i = 0; i < std::min(info.colorAttachmentFormats.size(), info.fragmentShader->GetReflectInfo().outputVariables.size()); i++)
    {
        // v2反射按稀疏接口表枚举（未写的location=UKNOWN占位）——只校验**已写**槽位的通道数
        // （vis管线只写附件7/材质管线只写0-6=稀疏接口合法形态；旧稠密假设误杀：attachments@7对UKNOWN判mismatch）
        const RHIFormat fragOut = info.fragmentShader->GetReflectInfo().outputVariables[i];
        if(fragOut != FORMAT_UKNOWN && FormatChanelCounts(info.colorAttachmentFormats[i]) != FormatChanelCounts(fragOut))
        {
            ENGINE_LOG_WARN("[PipelineCache] attachment channel mismatch @{}: format({}) vs fragOut({})",
                i, (uint32_t)info.colorAttachmentFormats[i], (uint32_t)fragOut);
            return false;    // 输出通道数一致
        }
    }

    // TODO 描述符等信息的检测
    return true;
} 