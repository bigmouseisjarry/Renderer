#include "EditorUIPass.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHICommandList.h"

#include "Function/Render/RHI/RHIStructs.h"
#include "imgui.h"
#include "ImGuizmo.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_vulkan.h"
#include <SDL3/SDL.h>
#include <string>

void EditorUIPass::Init()
{
    InitImGuiStyle();
}   

void EditorUIPass::Build(RDGBuilder& builder) 
{
    //if(IsEnabled())
    {
        // 12-07实验态：Final LDR已改16F（PostProcessing直接出不钳）——UI混合域不钳，亮部漏色存活，
        // 钳位收口到present blit（NRD形态）。回退=格式改回GetColorFormat()一行。
        RDGTextureHandle outColor = builder.GetTexture("Final LDR Color");
        RDGTextureHandle depth = builder.GetTexture("Depth");

        RDGRenderPassHandle pass = builder.CreateRenderPass(GetName())
            .Color(0, outColor, ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .DepthStencil(depth, ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, 1.0f, 0)   // 为什么必须加深度才有效？
            .Execute([&](RDGPassContext context) {
                
                Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

                RHICommandListRef command = context.command;                                            
                command->SetViewport({0, 0}, {windowExtent.width, windowExtent.height});
                command->SetScissor({0, 0}, {windowExtent.width, windowExtent.height}); 
                command->ImGuiRenderDrawData([](){
                    EngineContext::Editor()->UI();
                });
            })
            .Finish();
    }
}

void EditorUIPass::InitImGuiStyle()
{   
    // 字体加载
    ImGuiIO& io = ImGui::GetIO();
	//io.Fonts->AddFontDefault();
	//io.Fonts->AddFontFromFileTTF(EngineContext::File()->Absolute(EngineContext::File()->FontPath() + "fa-regular-400.ttf").c_str(), 20);	//这两好像有问题 用不了
	//io.Fonts->AddFontFromFileTTF(EngineContext::File()->Absolute(EngineContext::File()->FontPath() + "fa-solid-900.ttf").c_str(), 20);
	// 旧notosans/sourcecodepro TTF三行已退役（12-07对齐NRD=AddFontDefault点阵字，见下方风格块）
	//{
 //       RHIQueueRef queue           = EngineContext::RHI()->GetQueue({.type = QUEUE_TYPE_GRAPHICS, .index = 0});
 //       RHICommandPoolRef pool      = EngineContext::RHI()->CreateCommandPool({ queue });  
 //       RHICommandListRef GraphicsCommand   = pool->CreateCommandList(true);
 //       GraphicsCommand->BeginCommand();
 //       GraphicsCommand->ImGuiCreateFontsTexture();
 //       GraphicsCommand->EndCommand();
 //       GraphicsCommand->Execute();
 //       queue->WaitIdle();

	//	ImGui_ImplVulkan_DestroyFontUploadObjects();
	//}

    // 风格设置（12-07对齐NRD-Sample=SampleBase.cpp:396-433配方逐行直翻，零多余定制：
    //   旧TabRounding=0/IndentSpacing=7微调也删=缩进圆角全默认；颜色全默认dark）
    //   +FrameBorderSize/WindowBorderSize=1（控件与窗口边框线=NRD锐利观感的来源）
    //   +ScaleAllSizes(DPI缩放)（我们DPI 150%，不缩放=全部偏小）
    //   +AddFontDefault点阵字13px×DPI（NRD同款小像素字；旧notosans TTF三行注释保留可回切）
    // DPI缩放：SDL 3.4+没有SDL_GetDisplayDPI（已移除）——现役API=SDL_GetDisplayContentScale（直返系数）
    float contentScale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if(contentScale <= 0.0f) contentScale = 1.0f;

    ImGuiStyle& style = ImGui::GetStyle();
    style.FrameBorderSize = 1;
    style.WindowBorderSize = 1;
    style.ScaleAllSizes(contentScale);
    // WindowBg不覆写=StyleColorsDark默认(12-07用户裁定：NRD黑色场景(Bistro)下面板同样近黑，
    // 鲜亮感来自控件与底色的对比而非底色本身；此前实测的49是被他们亮场景污染的采样，覆写=逃避)
    // UI全颜色de-gamma（12-07"黑底鲜亮"案终解，NRI同构复刻）：NRD-Sample在Windows恒走FP16 HDR
    // swapchain(NRDSample.cpp:35 ALLOW_HDR恒true→:2330 BT709_G10_16BIT)→linearColor=true
    // (SampleBase.cpp:485 !isSrgb)→NRI imgui顶点着色器对UI颜色pow(c,2.2)解码(Imgui.vs.hlsl:32，
    // NRIImgui.h:50"apply de-gamma to vertex colors")。暗色压得更黑(底0.06→1、Header底
    // (54,77,54)→(8,18,8)、标题栏→(5,17,50))、亮色不动(白255、勾选蓝→(13,80,244))=
    // 黑底+鲜亮高对比=NRD观感的真来源；NRD-Bistro五色像素实测逐一命中pow2.2解码。
    // 我们UI画在16F缓冲原值直写，同构后显示net一致。alpha不decode（NRI pow只作用col.xyz）。
    for(ImVec4& color : style.Colors)
    {
        color.x = powf(color.x, 2.2f);
        color.y = powf(color.y, 2.2f);
        color.z = powf(color.z, 2.2f);
    }

    ImFontConfig fontConfig = {};
    fontConfig.SizePixels = floorf(13.0f * contentScale);   // 12-07回19（用户裁定）：DPI感知声明后窗口像素=物理像素，与NRD公式逐字节同源
    io.Fonts->AddFontDefault(&fontConfig);
	//io.Fonts->AddFontFromFileTTF(EngineContext::File()->Absolute(EngineContext::File()->FontPath() + "notosans-bold.ttf").c_str(), 20);
	//io.Fonts->AddFontFromFileTTF(EngineContext::File()->Absolute(EngineContext::File()->FontPath() + "notosans-regular.ttf").c_str(), 20);
	//io.Fonts->AddFontFromFileTTF(EngineContext::File()->Absolute(EngineContext::File()->FontPath() + "sourcecodepro-regular.ttf").c_str(), 20);
}