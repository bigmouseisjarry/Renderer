#include "GizmoPass.h"
#include "Core/Math/Math.h"
#include "Function/Global/Definations.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RDG/RDGHandle.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include "Function/Render/RenderPass/ClipmapPass.h"
#include <cmath>
#include <cstdint>
#include <memory>

void GizmoPass::Init()
{
    auto backend = EngineContext::RHI();

    computeShader       = Shader(EngineContext::File()->ShaderPath() + "gizmo/init_gizmo.comp.spv", SHADER_FREQUENCY_COMPUTE);
    vertexShader[0]     = Shader(EngineContext::File()->ShaderPath() + "gizmo/cube.vert.spv", SHADER_FREQUENCY_VERTEX);
    vertexShader[1]     = Shader(EngineContext::File()->ShaderPath() + "gizmo/sphere.vert.spv", SHADER_FREQUENCY_VERTEX);
    vertexShader[2]     = Shader(EngineContext::File()->ShaderPath() + "gizmo/point.vert.spv", SHADER_FREQUENCY_VERTEX);
    geometryShader[0]   = Shader(EngineContext::File()->ShaderPath() + "gizmo/line.geom.spv", SHADER_FREQUENCY_GEOMETRY);
    geometryShader[1]   = Shader(EngineContext::File()->ShaderPath() + "gizmo/billboard.geom.spv", SHADER_FREQUENCY_GEOMETRY);
    fragmentShader[0]   = Shader(EngineContext::File()->ShaderPath() + "gizmo/wire.frag.spv", SHADER_FREQUENCY_FRAGMENT);
    fragmentShader[1]   = Shader(EngineContext::File()->ShaderPath() + "gizmo/texture.frag.spv", SHADER_FREQUENCY_FRAGMENT);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo());     
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    {
        RHIComputePipelineInfo pipelineInfo     = {};
        pipelineInfo.rootSignature              = rootSignature;
        pipelineInfo.computeShader              = computeShader.shader;
        computePipeline   = backend->CreateComputePipeline(pipelineInfo);
    }


    RHIGraphicsPipelineInfo pipelineInfo    = {};
    pipelineInfo.fragmentShader             = fragmentShader[0].shader;
    pipelineInfo.primitiveType              = PRIMITIVE_TYPE_TRIANGLE_LIST;
    pipelineInfo.rasterizerState            = { FILL_MODE_WIREFRAME, CULL_MODE_NONE, DEPTH_CLIP, 0.0f, 0.0f };                    
    pipelineInfo.depthStencilState          = { COMPARE_FUNCTION_LESS_EQUAL, true, true };
    pipelineInfo.rootSignature              = rootSignature;
    pipelineInfo.blendState.renderTargets[0].enable = false;
    // pipelineInfo.blendState.renderTargets[0] = { BLEND_OP_ADD, BLEND_FACTOR_SRC_ALPHA, BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
    //                                             BLEND_OP_ADD, BLEND_FACTOR_SRC_ALPHA, BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
    //                                             COLOR_MASK_RGBA, true};
    // ★12-15 VUID刀：08910名字陷阱——"Final LDR Color"物理=R16G16B16A16（12-07手术16F线性域，
    // LDR语义靠present_encode恢复），声明侧须跟物理格式非名字语义
    pipelineInfo.colorAttachmentFormats[0]      = EngineContext::Render()->GetHdrColorFormat();                                            
    pipelineInfo.depthStencilAttachmentFormat   = EngineContext::Render()->GetDepthFormat();
    pipelineInfo.vertexInputState.vertexElements.push_back({
        .streamIndex = 0,
        .attributeIndex = 0, 
        .format = FORMAT_R32G32B32_SFLOAT,
        .offset = 0,
        .stride = 3 * sizeof(float),
        .useInstanceIndex = false,
    });

    // box
    pipelineInfo.vertexShader               = vertexShader[0].shader;
    graphicsPipeline[0] = EngineContext::RHI()->CreateGraphicsPipeline(pipelineInfo);

    // sphere
    pipelineInfo.vertexShader               = vertexShader[1].shader;
    graphicsPipeline[1] = EngineContext::RHI()->CreateGraphicsPipeline(pipelineInfo);   

    // line
    pipelineInfo.vertexShader               = vertexShader[2].shader;
    pipelineInfo.geometryShader             = geometryShader[0].shader;
    pipelineInfo.primitiveType              = PRIMITIVE_TYPE_POINT_LIST;
    pipelineInfo.vertexInputState.vertexElements.clear();
    graphicsPipeline[2] = EngineContext::RHI()->CreateGraphicsPipeline(pipelineInfo);  

    // billboard
    pipelineInfo.vertexShader               = vertexShader[2].shader;
    pipelineInfo.geometryShader             = geometryShader[1].shader;
    pipelineInfo.fragmentShader             = fragmentShader[1].shader;
    pipelineInfo.primitiveType              = PRIMITIVE_TYPE_POINT_LIST;
    pipelineInfo.vertexInputState.vertexElements.clear();
    pipelineInfo.rasterizerState            = { FILL_MODE_SOLID, CULL_MODE_NONE, DEPTH_CLIP, 0.0f, 0.0f };  
    graphicsPipeline[3] = EngineContext::RHI()->CreateGraphicsPipeline(pipelineInfo);  

    ModelProcessSetting processSetting =  {
        .smoothNormal = false,
        .flipUV = false,
        .loadMaterials = false,
        .tangentSpace = false,
        .generateBVH = false,
        
        .generateNanite = false,
    };

    cubeWire = std::make_shared<Model>("Asset/BuildIn/Model/Basic/cube_wire.obj", processSetting);
    command[0] = {
        .indexCount = cubeWire->GetIndexBuffer()->IndexNum(),     // v2默认路径摊平为per-Model buffer对，取模型级
        .instanceCount = 0,
        .firstIndex = 0,
        .vertexOffset = 0,
        .firstInstance = 0
    };

    sphereWire = std::make_shared<Model>("Asset/BuildIn/Model/Basic/sphere_wire.obj", processSetting);
    command[1] = {
        .indexCount = sphereWire->GetIndexBuffer()->IndexNum(),   // v2同上
        .instanceCount = 0,
        .firstIndex = 0,
        .vertexOffset = 0,
        .firstInstance = 0
    };

    command[2] = {
        .indexCount = 1,
        .instanceCount = 0,
        .firstIndex = 0,
        .vertexOffset = 0,
        .firstInstance = 0
    };

    command[3] = {
        .indexCount = 1,
        .instanceCount = 0,
        .firstIndex = 0,
        .vertexOffset = 0,
        .firstInstance = 0
    };
}   

void GizmoPass::Build(RDGBuilder& builder) 
{
    EngineContext::RenderResource()->SetGizmoDataCommand(&command[0], 4);  // 每帧执行前先把buffer清空

    if(IsEnabled())
    {
        RDGTextureHandle outColor = builder.GetTexture("Final LDR Color");
        RDGTextureHandle depth = builder.GetTexture("Depth");

        // buffer稳态=INDIRECT：末位触碰者是pass1绘制的ReadIndirect（pass1读边需求侧转换）
        RDGBufferHandle dataBuffer = builder.GetOrCreateBuffer("Gizmo Data")  
            .Import(EngineContext::RenderResource()->GetGizmoDataBuffer(), RESOURCE_STATE_INDIRECT_ARGUMENT)
            .Finish();

        RDGComputePassHandle pass0 = builder.CreateComputePass(GetName() + " Init")
            .RootSignature(rootSignature)
            .Shaders({computeShader.shader})          
            .ReadWrite(2, SET2_BINDING_GIZMO_DRAW_DATA, 0, dataBuffer)
            .Execute([&](RDGPassContext context) {       

                RHICommandListRef command = context.command; 
                command->SetComputePipeline(computePipeline);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->Dispatch(  std::max(MAX_PER_FRAME_CLUSTER_SIZE, MAX_LIGHT_COUNT) / 256,
                                    1, 
                                    1);
            })
            .Finish();

        RDGRenderPassHandle pass1 = builder.CreateRenderPass(GetName())
            .RootSignature(rootSignature)
            .Shaders({vertexShader[0].shader, vertexShader[1].shader, vertexShader[2].shader,
                      geometryShader[0].shader, geometryShader[1].shader,
                      fragmentShader[0].shader, fragmentShader[1].shader})
            .Color(0, outColor, ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .DepthStencil(depth, ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, 1.0f, 0)
            .ReadIndirect(dataBuffer)
            .Read(2, SET2_BINDING_GIZMO_DRAW_DATA, 0, dataBuffer, 0, 0)   
            .Execute([&](RDGPassContext context) {
                
                Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

                RHICommandListRef command = context.command;     
                command->SetGraphicsPipeline(graphicsPipeline[0]);                                        
                command->SetViewport({0, 0}, {windowExtent.width, windowExtent.height});
                command->SetScissor({0, 0}, {windowExtent.width, windowExtent.height}); 
                command->SetLineWidth(1.0f);
                command->SetDepthBias(0.0f, 0.0f, 0.0f);          
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);    

                command->BindVertexBuffer(cubeWire->GetVertexBuffer()->positionBuffer, 0, 0);    // v2模型级buffer对
                command->BindIndexBuffer(cubeWire->GetIndexBuffer()->buffer, 0);
                command->DrawIndexedIndirect(EngineContext::RenderResource()->GetGizmoDataBuffer(), 0, 1);

                command->SetGraphicsPipeline(graphicsPipeline[1]);
                command->BindVertexBuffer(sphereWire->GetVertexBuffer()->positionBuffer, 0, 0);  // v2模型级buffer对
                command->BindIndexBuffer(sphereWire->GetIndexBuffer()->buffer, 0);
                command->DrawIndexedIndirect(EngineContext::RenderResource()->GetGizmoDataBuffer(), sizeof(RHIIndexedIndirectCommand), 1);

                command->SetGraphicsPipeline(graphicsPipeline[2]);   
                command->DrawIndexedIndirect(EngineContext::RenderResource()->GetGizmoDataBuffer(), 2 * sizeof(RHIIndexedIndirectCommand), 1);

                command->SetGraphicsPipeline(graphicsPipeline[3]);   
                command->DrawIndexedIndirect(EngineContext::RenderResource()->GetGizmoDataBuffer(), 3 * sizeof(RHIIndexedIndirectCommand), 1);
            })
            .Finish();
    }
}
