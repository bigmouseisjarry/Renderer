#version 460
#extension GL_EXT_ray_tracing : enable
#extension GL_ARB_separate_shader_objects : enable
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(push_constant) uniform setting {
    int numSamples;
    int totalNumSamples;
    int numBounce;

    int sampleSkyBox;
    int indirectOnly;
    int diffuseOnly;
    int mode;
} SETTING;


// Multiple importance sampling balance heuristic
float MISWeightBalanced(float Pdf, float OtherPdf)
{
	// The straightforward implementation is prone to numerical overflow and divisions by 0
	// and does not work well with +inf inputs.

	if (Pdf == OtherPdf)
	{
		// Catch potential NaNs from (0,0) and (+inf, +inf)
		return 0.5f;
	}

	// Evaluate the expression using the ratio of the smaller value to the bigger one for greater
	// numerical stability. The math would also work using the ratio of bigger to smaller value,
	// which would underflow less but would make the weights asymmetric. Underflow to 0 is not a
	// bad property to have in rendering application as it ensures more weights are exactly 0
	// which allows some evaluations to be skipped.
	if (OtherPdf < Pdf)
	{
		float x = OtherPdf / Pdf;
		return 1.0 / (1.0 + x);
	}
	else
	{
		// this form guarantees the weights add back up to one when arguments are swapped
		float x = Pdf / OtherPdf;
		return 1.0 - 1.0 / (1.0 + x);
	}
}




layout(location = 0) rayPayloadInEXT Payload RAY_PAYLOAD;
hitAttributeEXT vec2 HIT_ATTRIBS;

// v2SBT record payload=RT记录行四件套（shaderRecordEXT直读，零寻址）；
// 行0=哨兵（全0xFFFFFFFF）=cluster过渡态legacy分流。会在块上生成NonWritable装饰，
// spirv-val对ShaderRecordBufferKHR不认（滞后项）
layout(shaderRecordEXT, std430) buffer rt_record_row {
    uint vertexID;
    uint indexID;
    uint firstIndex;
    uint materialID;
} RECORD;

void main()
{
	uint primitiveInstanceID       = gl_InstanceCustomIndexEXT;
    uint triangleID    	= gl_PrimitiveID;
	vec3 barycentrics 	= vec3(1.0f - HIT_ATTRIBS.x - HIT_ATTRIBS.y, HIT_ATTRIBS.x, HIT_ATTRIBS.y);

    mat4 model          = FetchModel(primitiveInstanceID);

    uvec3 index;
    uint vertex;
    uint materialID;
    // 哨兵OBJECTS legacy路径退役（OBJECTS.vertexID/indexID终删）——
    //   本pass默认关；激活时点=挂账#5（届时cluster命中走gl_ClusterIDNV管线内建+记录行路径，
    //   哨兵形态不再存在）。哨兵/未写行=discard（miss语义）
    if(RECORD.vertexID == 0xFFFFFFFFu)
    {
        index = uvec3(0u);      // 哨兵/未写行=结构性不可达（本pass默认关；激活=挂账#5），良性零值占位
        vertex = 0u;
        materialID = 0u;
    }
    else                                       // 摊平：payload直读（firstIndex修primitiveID=Section局部号bug）
    {
        uint base       = RECORD.firstIndex + triangleID * 3;
        index           = uvec3( INDICES[RECORD.indexID].index[base],
                                 INDICES[RECORD.indexID].index[base + 1],
                                 INDICES[RECORD.indexID].index[base + 2]);
        vertex          = RECORD.vertexID;
        materialID      = RECORD.materialID;
    }

    vec4 pos            = FetchTrianglePos(vertex, index, barycentrics);
    vec3 worldNormal    = FetchWorldNormal(FetchTriangleNormal(vertex, index, barycentrics), model);
    vec4 worldTangent   = FetchWorldTangent(FetchTriangleTangent(vertex, index, barycentrics), model);
    vec3 color          = FetchTriangleColor(vertex, index, barycentrics);
    vec2 texCoord       = FetchTriangleTexCoord(vertex, index, barycentrics);
    vec4 worldPos       = model * pos; 

    // 刀②2e：材质采集收编GetSurfaceInfo（第五副本退役；bake=false与旧路径一致，
    // 增量=AO贴图修正/tangent真值——aniso翻开关前无读者）
    SurfaceInfo S = GetSurfaceInfo(materialID, texCoord, worldPos.xyz, worldNormal, worldTangent, color, false, -gl_WorldRayDirectionEXT);  // v2记录行材质钥匙（哨兵分支=旧objectID桥值）

    // 光照参数计算 //////////////////////////////////
    
    float a2        = pow(S.roughness, 4) ;                       //粗糙度4次方

	vec3 N          = normalize(S.normal);                        //法线
	vec3 V          = normalize(-gl_WorldRayDirectionEXT);	    //视线，此处是递归的出射方向
    float NoV       = saturate(dot(N, V)); 

    // 间接光照 //////////////////////////////////
    vec3 throughput = vec3(0.0f);
    float pdf;
    vec3 L;
    {
        vec2 seed = vec2(RandFloat(RAY_PAYLOAD.rand), RandFloat(RAY_PAYLOAD.rand));
        
        if(RandFloat(RAY_PAYLOAD.rand) > 0.5f)  // TODO
        {
            // vec4 newSample          = CosineSampleHemisphere(seed);                   // 余弦采样
            // L                       = normalize(TangentToWorld(newSample.xyz, N));     
            // pdf                     = newSample.w;

            vec4 newSample      = UniformSampleHemisphere(seed);     	                // 半球均匀采样
            L                   = normalize(TangentToWorld(newSample.xyz, N));     
            pdf                 = newSample.w;								            // proposel PDF, 1 / (2 * PI)

        }
        else 
        {
            vec4 newSample      = ImportanceSampleGGX(seed, a2);                    // 重要性采样
            vec3 H              = normalize(TangentToWorld(newSample.xyz, N));      // 半程向量
            float HPDF          = newSample.w;
            float VoH           = saturate(dot(V, H));
            pdf                 = RayPDFToReflectionRayPDF(VoH, HPDF);
            L                   = normalize(2.0 * dot(V, H) * H - V);               // 采样的光源入射方向
        }

        // 应该和这个的pdf是相同的
        // float D = D_GGX( a2,  NoH );
        // pdf = D * NoH / (4 * VoH);

        float NoL = saturate(dot(N, L));      
        vec3 radiance = vec3(1.0f) * NoL; 
        
        // 刀②2e：PBS宏参入口（分量宏不折NoL手动补；FULLY自带NoL；增量=AO修正）
        vec3 f_r = PBS(PBS_FULLY, S, L, vec3(1.0f), V);
        if(SETTING.diffuseOnly > 0) f_r = PBS(PBS_DIFFUSE, S, L, vec3(1.0f), V) * NoL;

        throughput += f_r * radiance;

        if(NoL <= 0.0f || NoV <= 0) pdf = 0.0f;  // 终止，生成的新路径在表面以下
    }                                            // 可能会因为模型法线错误导致一些问题

    // 直接光照 //////////////////////////////////   
    // NEE
    // 刀②2e：单灯抽奖NEE退役→全灯循环PBS（SolveDirectLightingPBS，bias=0与旧口径同；
    // 离线参考本就该全评：无彩票方差、无1/pdf权重，收敛更快）
    vec3 lightColor = SolveDirectLightingPBS(S, worldPos.xyz, V, 0.0f);
    {
    }

    // 自发光 //////////////////////////////////
    lightColor += S.emission;

    if(NoV <= 0) lightColor = vec3(0.0f);   // trace到背面了

    RAY_PAYLOAD.throughput = throughput;
	RAY_PAYLOAD.lightColor = lightColor;
    RAY_PAYLOAD.distance = gl_HitTEXT; 
    RAY_PAYLOAD.pdf = pdf;
    RAY_PAYLOAD.reflectDir = L;
    RAY_PAYLOAD.numBounce++;
}
