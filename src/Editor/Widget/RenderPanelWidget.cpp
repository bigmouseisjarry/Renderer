#include "RenderPanelWidget.h"

#include "Function/Framework/Component/DirectionalLightComponent.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RenderPass/Lighting/NRDPass.h"
#include "Function/Render/RenderPass/Post/PostProcessingPass.h"
#include "PassWidget.h"
#include "TimerWidget.h"

#include <imgui.h>

// UI_* 配色（预pow2.2解码域——linear写入+present encode后屏显≈原值）
#define UI_HEADER             ImVec4(0.7f, 1.0f, 0.7f, 1.0f)               // (0.7, 1.0, 0.7) NRD :89同值
#define UI_HEADER_BACKGROUND  ImVec4(0.0323f, 0.0706f, 0.0323f, 1.0f)      // (0.21, 0.30, 0.21)^2.2
#define UI_SHELL              ImVec4(0.612f, 0.325f, 1.0f, 1.0f)           // (0.8, 0.6, 1.0)^2.2 紫壳=未接线占位控件专用字色

// 段结构=NRD-Sample九段保留1/4/5/6/7裁定（12-07）：段号段名对齐NRD原版（NRDSample.cpp CollapsingHeader序）
//   1 CAMERA        相机工作流（真3+紫壳13，已终审）
//   4 WORLD         太阳/世界工作流（NRD第4段）
//   5 PATH TRACER   追踪质量域（NRD第5段）
//   6 NRD/REBLUR+RELAX  降噪器专参（NRD第6段；原版动态段名"NRD/%s [PgDown/PgUp]":1478=实现左右切换替换语义，
//                   我们单组合GI=REBLUR_DIFFUSE+镜面=RELAX_SPECULAR无可替换实现→段名静态拼当前组合）
//   7 NRD/SIGMA     透射影降噪专参（NRD第7段）
// 剔除段：2 MATERIALS/3 HAIR归L2；8 OTHER/9 TESTS不做
// 二对一：段6+段7→同一NRDPass（REBLUR_DIFFUSE+RELAX_SPECULAR实例与SIGMA_SHADOW_TRANSLUCENCY实例）

namespace RenderPanelWidget
{
	static void FillItemWidth()
	{
		ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::GetCursorPosX() + ImGui::GetStyle().ItemSpacing.x);
	}

	// ————— 1 CAMERA：NRD CAMERA段(:1213-1290)真化——16项=真接线3+紫壳13 —————
	// 真接线：FOV(CameraComponent::SetFov)/Exposure(PostProcessingSetting)/TAA(TAAPass启停)
	// 紫壳(UI_SHELL紫字)=已实现语义未接线或引擎无此能力，控件可交互但无效果，TODO随各域接入逐个转正
	static void SectionCamera()
	{
		// 真数据源（每帧取用：活跃相机/后处理setting/pass启停）
		auto scene = EngineContext::World()->GetActiveScene();
		auto camera = scene ? scene->GetActiveCamera() : nullptr;
		auto& passes = EngineContext::Render()->GetPasses();
		auto postProcess = std::dynamic_pointer_cast<PostProcessingPass>(passes[POST_PROCESSING_PASS]);

		static const char* onScreenModes[] = { "Final", "Base color", "As viewed", "Motion vectors", "Normalization" };
		static int   onScreen = 0;            // 紫壳：debug view模式系统未实现（TODO: deferred debug view）
		static bool  ortho = false, positiveZ = false, reversedZ = false, jitter = false;
		static int   mvType = 0;              // 真：2.5D=刀A已实现（GBuffer velocity z分量）；2D未实现暂不列
		static float aperture = 0.0f, focalDistance = 1.0f, resScale = 1.0f;
		static bool  fpsCap = false;
		static float maxFps = 90.0f;
		static bool  animationActive = false; // 紫壳按钮态

		// 屏显模式（紫壳）
		ImGui::PushStyleColor(ImGuiCol_Text, UI_SHELL);
		ImGui::Combo("On screen", &onScreen, onScreenModes, 5);
		ImGui::PopStyleColor();

		// 轴向/jitter行（紫壳）+MV（真·单选2.5D，刀A已实现）
		ImGui::PushStyleColor(ImGuiCol_Text, UI_SHELL);
		ImGui::Checkbox("Ortho", &ortho);
		ImGui::SameLine();
		ImGui::Checkbox("+Z", &positiveZ);
		ImGui::SameLine();
		ImGui::Checkbox("rZ", &reversedZ);
		ImGui::SameLine();
		ImGui::Checkbox("Jitter", &jitter);   // TODO: TAA jitter联动
		ImGui::PopStyleColor();
		ImGui::SameLine();
		FillItemWidth();
		ImGui::Combo("MV", &mvType, "2.5D\0\0");   // 2D需动gbuffer velocity写入+消费端（刀A已固定2.5D）

		// FOV（真：CameraComponent）
		float fov = camera ? camera->GetFov() : 90.0f;
		if (ImGui::SliderFloat("FOV (deg)", &fov, 1.0f, 160.0f, "%.1f"))
			if (camera) camera->SetFov(fov);

		// Exposure（真：PostProcessingSetting，log滑条NRD :1249同款）
		float exposure = postProcess ? postProcess->GetSetting().exposure : 0.4f;
		if (ImGui::SliderFloat("Exposure", &exposure, 0.0f, 1000.0f, "%.3f", ImGuiSliderFlags_Logarithmic))
			if (postProcess) postProcess->GetSetting().exposure = exposure;

		// TAA（真：效果开关→TAAPass启停，PassWidget::TAA拼装）+ Resolution scale（紫壳fill宽）
		PassWidget::TAA();
		ImGui::SameLine();
		ImGui::PushStyleColor(ImGuiCol_Text, UI_SHELL);
		FillItemWidth();
		ImGui::SliderFloat("Resolution scale (%)", &resScale, 0.5f, 1.0f, "%.3f");   // TODO: DRS系统
		ImGui::PopStyleColor();

		// DOF双滑条（紫壳：无DOF系统）
		ImGui::PushStyleColor(ImGuiCol_Text, UI_SHELL);
		ImGui::SliderFloat("Aperture (cm)", &aperture, 0.0f, 100.0f, "%.2f");        // TODO: DOF
		ImGui::SliderFloat("Focal distance (m)", &focalDistance, 0.1f, 10.0f, "%.3f");
		ImGui::PopStyleColor();

		// FPS cap（紫壳：主循环无cap逻辑）
		ImGui::PushStyleColor(ImGuiCol_Text, UI_SHELL);
		ImGui::Checkbox("FPS cap", &fpsCap);
		if (fpsCap)
		{
			ImGui::SameLine();
			FillItemWidth();
			ImGui::SliderFloat("Max FPS", &maxFps, 30.0f, 120.0f, "%.0f");
		}
		ImGui::PopStyleColor();

		// Animation（紫壳按钮：无场景动画系统）
		ImGui::PushStyleColor(ImGuiCol_Text, UI_SHELL);
		if (ImGui::Button("Animation"))
			animationActive = !animationActive;
		ImGui::PopStyleColor();
	}

	// ————— 4 WORLD：NRD WORLD段真化——太阳/世界工作流 —————
	// 真接线5：Sun color/intensity/CastShadow/Enable(DirectionalLightComponent setter现成)+IBL(pass启停,环境域)
	// 紫壳：Sun animation/angular size/direction az-el/animated meshes组/progress-speed（引擎无此能力）
	static void SectionWorld()
	{
		auto scene = EngineContext::World()->GetActiveScene();
		std::vector<std::shared_ptr<DirectionalLightComponent>> lights = scene ? scene->GetComponents<DirectionalLightComponent>() : std::vector<std::shared_ptr<DirectionalLightComponent>>{};
		auto sun = lights.empty() ? nullptr : lights[0];

		// ★12-14：IBL toggle下架（pass本体保留，UI不再暴露）；本槽位=剔除链回读
		// （三兄弟：PrimitiveCull✓/EmitDraw✓/ClusterCull待落；分组header届时在调用点定）
		PassWidget::PrimitiveCull();
		PassWidget::EmitDraw();

		if (sun == nullptr)
		{
			ImGui::TextColored(UI_SHELL, "No directional light in scene");
			return;
		}

		Vec3 color = sun->GetColor();
		if (ImGui::ColorEdit3("Sun color", color.data()))
			sun->SetColor(color);

		float intensity = sun->GetIntensity();
		if (ImGui::SliderFloat("Sun intensity", &intensity, 0.0f, 20.0f, "%.2f"))
			sun->SetIntencity(intensity);

		bool castShadow = sun->CastShadow();
		if (ImGui::Checkbox("Cast shadow", &castShadow))
			sun->SetCastShadow(castShadow);

		bool enable = sun->Enable();
		if (ImGui::Checkbox("Light enable", &enable))
			sun->SetEnable(enable);

		// NRD WORLD全量余项（紫壳，NRD:1330-1400域映射）
		static bool sunAnimation = false, animatedMeshes = false;
		static float sunAngularSize = 0.53f, sunAzimuth = 0.0f, sunElevation = 60.0f;
		static int   meshCount = 3;
		static float meshScale = 1.0f, flickering = 0.0f, meshEmissive = 0.0f, meshGlass = 0.0f;
		static float animProgress = 0.0f, animSpeed = 1.0f;
		ImGui::PushStyleColor(ImGuiCol_Text, UI_SHELL);
		ImGui::Checkbox("Sun animation", &sunAnimation);
		ImGui::SliderFloat("Sun angular size (deg)", &sunAngularSize, 0.0f, 5.0f, "%.2f");
		ImGui::SliderFloat2("Sun direction (az/el)", &sunAzimuth, 0.0f, 360.0f, "%.1f");  // TODO: 实体朝向回写
		ImGui::Checkbox("Animated meshes", &animatedMeshes);
		if (animatedMeshes)
		{
			ImGui::SliderInt("Mesh count", &meshCount, 1, 8);
			ImGui::SliderFloat("Mesh scale", &meshScale, 0.1f, 2.0f, "%.2f");
			ImGui::SliderFloat("Flickering", &flickering, 0.0f, 1.0f, "%.2f");
			ImGui::SliderFloat("Mesh emissive", &meshEmissive, 0.0f, 10.0f, "%.2f");
			ImGui::SliderFloat("Mesh glass", &meshGlass, 0.0f, 1.0f, "%.2f");
		}
		ImGui::SliderFloat("Animation progress", &animProgress, 0.0f, 1.0f, "%.2f");
		ImGui::SliderFloat("Animation speed", &animSpeed, 0.0f, 4.0f, "%.2f");
		ImGui::PopStyleColor();
	}

	// ————— 5 PATH TRACER：NRD PATH TRACER段(:1409-1459)真化——追踪质量域 —————
	// 真接线2：ReSTIR GI（GI方向采样追踪启停）/SSSR（屏幕空间反射启停）
	// 紫壳：Samples/HitT scale/Resolution/Diff-Spec-Trim-NormalMap行/IS-L1-L2-PSR行（ReSTIR GI内设未暴露）
	static void SectionPathTracer()
	{
		bool restirGI = EngineContext::Render()->IsPassEnabled(RESTIR_GI_PASS);
		if (ImGui::Checkbox("ReSTIR GI", &restirGI))
			EngineContext::Render()->SetPassEnabled(RESTIR_GI_PASS, restirGI);

		bool sssr = EngineContext::Render()->IsPassEnabled(SSSR_PASS);
		if (ImGui::Checkbox("SSSR (screen space reflection)", &sssr))
			EngineContext::Render()->SetPassEnabled(SSSR_PASS, sssr);

		// NRD PATH TRACER全量余项（紫壳，NRD:1417-1457映射）
		static int   samples = 1, resolution = 0;
		static float hitTScale = 0.3f;
		static bool  diff = true, spec = true, trimLobe = true, normalMap = true;
		static bool  importanceSampling = false, l1Prev = false, l2Sharc = false, psr = false;
		ImGui::PushStyleColor(ImGuiCol_Text, UI_SHELL);
		ImGui::SliderInt("Samples", &samples, 1, 8);
		ImGui::SliderFloat("HitT scale (m)", &hitTScale, 0.01f, 10.0f, "%.2f");
		ImGui::Combo("Resolution", &resolution, "Full\0Full (probabilistic)\0Half\0\0");
		ImGui::Checkbox("Diff", &diff);
		ImGui::SameLine();
		ImGui::Checkbox("Spec", &spec);
		ImGui::SameLine();
		ImGui::Checkbox("Trim lobe", &trimLobe);
		ImGui::SameLine();
		ImGui::Checkbox("Normal map", &normalMap);
		ImGui::Checkbox("IS", &importanceSampling);
		ImGui::SameLine();
		ImGui::Checkbox("L1 (prev frame)", &l1Prev);
		ImGui::SameLine();
		ImGui::Checkbox("L2 (SHARC)", &l2Sharc);
		ImGui::SameLine();
		ImGui::Checkbox("PSR", &psr);
		ImGui::PopStyleColor();
	}

	// ————— 6 NRD/REBLUR+RELAX：降噪器专参段（GI/镜面实例） —————
	// NRD原版段名动态拼"NRD/%s [PgDown/PgUp]"(:1478)=降噪器实现左右切换替换语义；
	// 我们单组合（GI=REBLUR_DIFFUSE+镜面=RELAX_SPECULAR）无可替换实现→段名静态拼当前组合
	static void SectionNRD()
	{
		bool nrd = EngineContext::Render()->IsPassEnabled(NRD_PASS);
		if (ImGui::Checkbox("NRD", &nrd))
			EngineContext::Render()->SetPassEnabled(NRD_PASS, nrd);

		auto& passes = EngineContext::Render()->GetPasses();
		auto nrdPass = std::dynamic_pointer_cast<NRDPass>(passes[NRD_PASS]);
		if (nrdPass == nullptr) return;

		bool antiFirefly = nrdPass->GetSetting().enableAntiFirefly != 0;
		if (ImGui::Checkbox("Anti-firefly", &antiFirefly))
			nrdPass->GetSetting().enableAntiFirefly = antiFirefly ? 1 : 0;

		int reblurStab = (int)nrdPass->GetReblurSettings().maxStabilizedFrameNum;
		if (ImGui::SliderInt("Reblur stabilization", &reblurStab, 0, 100, "%d"))
			nrdPass->GetReblurSettings().maxStabilizedFrameNum = (uint32_t)reblurStab;

		// RELAX无stabilization字段——累积帧数即其时域控制（specularMaxAccumulatedFrameNum，我们RELAX_SPECULAR实例）
		int relaxAccum = (int)nrdPass->GetRelaxSettings().specularMaxAccumulatedFrameNum;
		if (ImGui::SliderInt("Relax spec accumulation", &relaxAccum, 0, 120, "%d"))
			nrdPass->GetRelaxSettings().specularMaxAccumulatedFrameNum = (uint32_t)relaxAccum;
	}

	// ————— 7 NRD/SIGMA：透射影降噪实例参数（二对一：本段+段6同打NRDPass不同实例） —————
	static void SectionSigma()
	{
		auto& passes = EngineContext::Render()->GetPasses();
		auto nrdPass = std::dynamic_pointer_cast<NRDPass>(passes[NRD_PASS]);
		if (nrdPass == nullptr) return;

		int stab = (int)nrdPass->GetSigmaSettings().maxStabilizedFrameNum;
		if (ImGui::SliderInt("Stabilization (frames)", &stab, 0, 60, "%d"))
			nrdPass->GetSigmaSettings().maxStabilizedFrameNum = (uint32_t)stab;
	}

	// 折叠头=NRD-Sample分区范式（PushStyleColor绿字+暗绿底；Pop紧随Header=正文不染色，:1211-1215同款）
	// PushID(title)=每分区ID域隔离（NRD PushID("CAMERA")同款，防同名控件ID撞车）
	static void CollapsingSection(const char* title, bool defaultOpen, void(*body)())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, UI_HEADER);
		ImGui::PushStyleColor(ImGuiCol_Header, UI_HEADER_BACKGROUND);
		bool open = ImGui::CollapsingHeader(title, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None);
		ImGui::PopStyleColor(2);
		if(open)
		{
			ImGui::PushID(title);
			body();
			ImGui::PopID();
		}
	}

	void Build()
	{
		// 布局（12-07用户规格）：左上各留5px缝（NRD-Sample :1183同值(5,5)）+宽高自适应内容；
		// 高上限=画面高-底部10px缝（超出出滚动条，NRD对照图同款行为）；每帧断言=钉死overlay
		Extent2D extent = EngineContext::Render()->GetWindowsExtent();

		ImGui::SetNextWindowPos(ImVec2(5.0f, 5.0f));
		ImGui::SetNextWindowSize(ImVec2(0.0f, 0.0f));   // 12-07用户裁定：高度平滑lerp撤销，用imgui原生（高度跳变=原生行为接受）
		ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, (float)extent.height - 10.0f));
		ImGui::Begin("TOY Render Panel [Tab]", nullptr,
			ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize |
			ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

		TimerWidget::Build();

		// NRD九段保留1/4/5/6/7裁定（段名=编号+NRD原段名）
		CollapsingSection("1 CAMERA",             true, &SectionCamera);
		CollapsingSection("4 WORLD",              true, &SectionWorld);
		CollapsingSection("5 PATH TRACER",        true, &SectionPathTracer);
		CollapsingSection("6 NRD/REBLUR+RELAX",   true, &SectionNRD);
		CollapsingSection("7 NRD/SIGMA",          true, &SectionSigma);

		ImGui::End();
	}
}
