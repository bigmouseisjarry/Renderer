#ifndef SET1_GLSL
#define SET1_GLSL


#include "defines.glsl"
#include "../defines.glsl"
#include "../math.glsl"
#include "../intersection.glsl"     // types.glsl的BoundingSphere/BoundingBox在此（L0伞序）
#include "../types.glsl"
#include "../pbs.glsl"              // GetSurfaceInfo虹彩烘焙依赖IridescenceFresnel（pbs纯数学无环；guard挡伞内重复包含）
// TLAS声明移居ray_query.glsl(set=2 b108)——set1回归"帧初齐装/序无关"纯集
//（恒BUILD TDR案审计结论：TLAS是set0/set1唯一帧内GPU生产者成员）
layout(set = 1, binding = SET1_BINDING_PRIMITIVE_INSTANCES) readonly buffer primitive_instances {

    PrimitiveInstanceRow instances[MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE];   // B账本（slot名+Instance字段名沿用=slot读者零改；12-09 A/B双层刀）

} PRIMITIVE_INSTANCES;

// A账本独立块（★拆分刀12-12：单页ObjectStorePage→双缓冲——A/B容量与生命周期解耦+runtime化前置；
// member名components沿用=读者一处token改：PRIMITIVES.primitives→PRIMITIVES.primitives）
layout(set = 1, binding = SET1_BINDING_PRIMITIVES) readonly buffer primitives {

    PrimitiveRow primitives[MAX_PRIMITIVE_SIZE];   // A账本（组件公摊+区间地址票）

} PRIMITIVES;

layout(set = 1, binding = SET1_BINDING_MATERIAL) readonly buffer materials { 

    Material slot[MAX_PER_FRAME_RESOURCE_SIZE];

} MATERIALS;

layout(set = 1, binding = SET1_BINDING_LIGHT) buffer lights {

    LightStructGPU slot[MAX_LIGHT_COUNT];     // [0,D)方向光 | [D,D+L)局部灯(点+聚光) | [D+L,D+L+A)面光预留
    LightSetting lightSetting;

} LIGHTS;

// MESH_CARDS已随SC退役
// 12-05清尾刀退役：DDGI_SETTING(25)/MESH_CLUSTER(6)/MESH_CLUSTER_GROUP(7)三块
// （volume light线/页化账本，零读者；槽号留空不复用）

// v2RT记录表（query形态读源）——与SBT record payload同源同内容，
// 由RenderRayTraceManager收集后每帧CPU写入（帧初齐装，与B账本同模式=序无关纯集成员）。
// runtime-sized数组：容量归manager变量管（C++侧截断保证行号界内），shader侧不写死
layout(set = 1, binding = SET1_BINDING_RT_RECORD) readonly buffer rt_records {

    RTRecord slot[];

} RT_RECORDS;

// NANITE_OVERRIDES（set1 b30覆盖域平铺表）已随刀5退役——材质解析改道表1/表2两本账
// （槽号+RS条目留：池爆前科不删）

layout(set = 1, binding = SET1_BINDING_VERTEX) readonly buffer vertices {

    VertexStream slot[MAX_PER_FRAME_RESOURCE_SIZE];

} VERTICES;
layout(set = 1, binding = SET1_BINDING_BINDLESS_POSITION) readonly buffer positions { 

    float position[];

} POSITIONS[MAX_BINDLESS_RESOURCE_SIZE];

layout(set = 1, binding = SET1_BINDING_BINDLESS_NORMAL) readonly buffer normals { 

    float normal[];

} NORMALS[MAX_BINDLESS_RESOURCE_SIZE];


layout(set = 1, binding = SET1_BINDING_BINDLESS_TANGENT) readonly buffer tangents { 

    float tangent[];

} TANGENTS[MAX_BINDLESS_RESOURCE_SIZE];


layout(set = 1, binding = SET1_BINDING_BINDLESS_TEXCOORD) readonly buffer texCoords { 

    float texCoord[];

} TEXCOORDS[MAX_BINDLESS_RESOURCE_SIZE];


layout(set = 1, binding = SET1_BINDING_BINDLESS_COLOR) readonly buffer colors { 

    float color[];

} COLORS[MAX_BINDLESS_RESOURCE_SIZE];

layout(set = 1, binding = SET1_BINDING_BINDLESS_BONE_INDEX) readonly buffer boneIndexs { 

    int boneIndex[];

} BONEINDEXS[MAX_BINDLESS_RESOURCE_SIZE];

layout(set = 1, binding = SET1_BINDING_BINDLESS_BONE_WEIGHT) readonly buffer boneWeights { 

    float boneWeight[];

} BONEWEIGHTS[MAX_BINDLESS_RESOURCE_SIZE];

layout(set = 1, binding = SET1_BINDING_BINDLESS_ANIMATION) readonly buffer animations { 

    mat4 matrix[];

} ANIMATIONS[MAX_BINDLESS_RESOURCE_SIZE];

layout(set = 1, binding = SET1_BINDING_BINDLESS_INDEX) readonly buffer indices { 

    uint index[];

} INDICES[MAX_BINDLESS_RESOURCE_SIZE];

layout(set = 1, binding = SET1_BINDING_BINDLESS_SAMPLER) uniform sampler SAMPLER[];
layout(set = 1, binding = SET1_BINDING_BINDLESS_TEXTURE_1D) uniform texture1D TEXTURES_1D[];
layout(set = 1, binding = SET1_BINDING_BINDLESS_TEXTURE_1D_ARRAY) uniform texture1DArray TEXTURES_1D_ARRAY[];
layout(set = 1, binding = SET1_BINDING_BINDLESS_TEXTURE_2D) uniform texture2D TEXTURES_2D[];
layout(set = 1, binding = SET1_BINDING_BINDLESS_TEXTURE_2D_ARRAY) uniform texture2DArray TEXTURES_2D_ARRAY[];
layout(set = 1, binding = SET1_BINDING_BINDLESS_TEXTURE_CUBE) uniform textureCube TEXTURES_CUBE[];
layout(set = 1, binding = SET1_BINDING_BINDLESS_TEXTURE_3D) uniform texture3D TEXTURES_3D[];
mat4 FetchModel(in uint primitiveInstanceID)
{
    return PRIMITIVE_INSTANCES.instances[primitiveInstanceID].model;
}

mat4 FetchPrevModel(in uint primitiveInstanceID)
{
    // 刀1：B行prevModel退役——prevWorld=A行.prevBaseTransform×model（静态摆放下正确；动态局部变换=v2 payload流）
    uint comp = PRIMITIVE_INSTANCES.instances[primitiveInstanceID].primitiveIndex;
    return PRIMITIVES.primitives[comp].prevBaseTransform * PRIMITIVE_INSTANCES.instances[primitiveInstanceID].model;
}

// v2索引化间接绘制的IA已交付顶点号，索引流直读按indexID钥匙（cluster路径沿用objectID版）
uint FetchIndexById(in uint indexID, in uint offset)
{
    return INDICES[indexID].index[offset];
}

vec4 FetchVertexPos(in uint vertexID, in uint index)
{
    if(vertexID == 0) return vec4(0.0f);

    uint positionID = VERTICES.slot[vertexID].positionID;
    if(positionID == 0) return vec4(0.0f);

    return vec4(POSITIONS[positionID].position[3 * index], 
                POSITIONS[positionID].position[3 * index + 1], 
                POSITIONS[positionID].position[3 * index + 2],
                1.0f);
}

vec3 FetchVertexNormal(in uint vertexID, in uint index)
{
    if(vertexID == 0) return vec3(0.0f, 0.0f, 1.0f);

    uint normalID = VERTICES.slot[vertexID].normalID;
    if(normalID == 0) return vec3(0.0f, 0.0f, 1.0f);

    return vec3(NORMALS[normalID].normal[3 * index], 
                NORMALS[normalID].normal[3 * index + 1], 
                NORMALS[normalID].normal[3 * index + 2]);   
}

vec4 FetchVertexTangent(in uint vertexID, in uint index)
{
    if(vertexID == 0) return vec4(0.0f);

    uint tangentID = VERTICES.slot[vertexID].tangentID;
    if(tangentID == 0) return vec4(0.0f);

    return vec4(TANGENTS[tangentID].tangent[4 * index], 
                TANGENTS[tangentID].tangent[4 * index + 1], 
                TANGENTS[tangentID].tangent[4 * index + 2],
                TANGENTS[tangentID].tangent[4 * index + 3]);   
}

vec2 FetchVertexTexCoord(in uint vertexID, in uint index)
{
    if(vertexID == 0) return vec2(0.0f);

    uint texCoordID = VERTICES.slot[vertexID].texCoordID;
    if(texCoordID == 0) return vec2(0.0f);

    return vec2(TEXCOORDS[texCoordID].texCoord[2 * index], 
                TEXCOORDS[texCoordID].texCoord[2 * index + 1]);
}

vec3 FetchVertexColor(in uint vertexID, in uint index)
{
    if(vertexID == 0) return vec3(1.0f);

    uint colorID = VERTICES.slot[vertexID].colorID;
    if(colorID == 0) return vec3(1.0f);

    return vec3(COLORS[colorID].color[3 * index], 
                COLORS[colorID].color[3 * index + 1],
                COLORS[colorID].color[3 * index + 2]);
}

uvec4 FetchVertexBoneIndex(in uint vertexID, in uint index)
{
    if(vertexID == 0) return uvec4(0);

    uint boneIndexID = VERTICES.slot[vertexID].boneIndexID;
    if(boneIndexID == 0) return uvec4(0);

    return uvec4(BONEINDEXS[boneIndexID].boneIndex[4 * index], 
                 BONEINDEXS[boneIndexID].boneIndex[4 * index + 1], 
                 BONEINDEXS[boneIndexID].boneIndex[4 * index + 2],
                 BONEINDEXS[boneIndexID].boneIndex[4 * index + 3]);   
}

vec4 FetchVertexBoneWeight(in uint vertexID, in uint index)
{
    if(vertexID == 0) return vec4(0);

    uint boneWeightID = VERTICES.slot[vertexID].boneWeightID;
    if(boneWeightID == 0) return vec4(0);

    return vec4(BONEWEIGHTS[boneWeightID].boneWeight[4 * index], 
                BONEWEIGHTS[boneWeightID].boneWeight[4 * index + 1], 
                BONEWEIGHTS[boneWeightID].boneWeight[4 * index + 2],
                BONEWEIGHTS[boneWeightID].boneWeight[4 * index + 3]);   
}

vec3 FetchWorldNormal(in vec3 normal, in mat4 model)
{
    mat3 tbnModel = mat3(model);
    return normalize(tbnModel * normal);
}

vec4 FetchWorldTangent(in vec4 tangent, in mat4 model)
{
    mat3 tbnModel = mat3(model);
    return vec4(normalize(tbnModel * tangent.xyz), tangent.w);
}

//光追顶点数据////////////////////////////////////////////////////////////////////////////
// FetchTriangleIndex/FetchVertex/FetchIndex(objectID版)已退役
//   indexID终删，读者=RT哨兵分支已同步退役；FetchMaterialID保留=nanite票据解析活读者）

vec4 FetchTrianglePos(in uint vertexID, in uvec3 triangleIndex, in vec3 barycentrics)
{
    return BarycentricsInterpolation(
		FetchVertexPos(vertexID, triangleIndex[0]),
		FetchVertexPos(vertexID, triangleIndex[1]),
		FetchVertexPos(vertexID, triangleIndex[2]),
		barycentrics);
}

vec3 FetchTriangleNormal(in uint vertexID, in uvec3 triangleIndex, in vec3 barycentrics)
{
    return normalize(BarycentricsInterpolation(
		FetchVertexNormal(vertexID, triangleIndex[0]),
		FetchVertexNormal(vertexID, triangleIndex[1]),
		FetchVertexNormal(vertexID, triangleIndex[2]),
		barycentrics));
}

vec4 FetchTriangleTangent(in uint vertexID, in uvec3 triangleIndex, in vec3 barycentrics)
{
    return BarycentricsInterpolation(
		FetchVertexTangent(vertexID, triangleIndex[0]),
		FetchVertexTangent(vertexID, triangleIndex[1]),
		FetchVertexTangent(vertexID, triangleIndex[2]),
		barycentrics);
}

vec2 FetchTriangleTexCoord(in uint vertexID, in uvec3 triangleIndex, in vec3 barycentrics)
{
    return BarycentricsInterpolation(
		FetchVertexTexCoord(vertexID, triangleIndex[0]),
		FetchVertexTexCoord(vertexID, triangleIndex[1]),
		FetchVertexTexCoord(vertexID, triangleIndex[2]),
		barycentrics);
}

vec3 FetchTriangleColor(in uint vertexID, in uvec3 triangleIndex, in vec3 barycentrics)
{
    return BarycentricsInterpolation(
		FetchVertexColor(vertexID, triangleIndex[0]),
		FetchVertexColor(vertexID, triangleIndex[1]),
		FetchVertexColor(vertexID, triangleIndex[2]),
		barycentrics);
}

//texture////////////////////////////////////////////////////////////////////////////

// 显式梯度采样（UE Nanite resolve同款）：vis-buffer材质pass的UV是逐像素手工重建的，没有硬件varying导数，
// 2×2 quad跨界（三角/section边界）时隐式导数爆炸→mip跳变→取到深层平均色=接缝明暗虚线。
// 只有define了NANITE_RESOLVE_EXPLICIT_GRADIENTS的shader（resolve.frag）走此路径：g_TexGrad*由调用侧
// 在采样前赋值（重心常数梯度，逐三角解析；×scale=纹理uv变换的线性梯度传递）；其余shader不定义宏，
// 预处理输出与旧版逐字节一致。
#ifdef NANITE_RESOLVE_EXPLICIT_GRADIENTS
vec2 g_TexGradX;
vec2 g_TexGradY;
vec4 FetchTex2D(in uint slot, in vec2 coord, in vec2 offset, in vec2 scale) {
	return textureGrad(sampler2D(TEXTURES_2D[slot], SAMPLER[1]), offset + coord * scale, g_TexGradX * scale, g_TexGradY * scale);
}
vec4 FetchTex2D(in uint slot, in vec2 coord) {
	return textureGrad(sampler2D(TEXTURES_2D[slot], SAMPLER[1]), coord, g_TexGradX, g_TexGradY);
}
#else
vec4 FetchTex2D(in uint slot, in vec2 coord, in vec2 offset, in vec2 scale) {
	return texture(sampler2D(TEXTURES_2D[slot], SAMPLER[1]), offset + coord * scale);
}
vec4 FetchTex2D(in uint slot, in vec2 coord) {
	return texture(sampler2D(TEXTURES_2D[slot], SAMPLER[1]), coord);
}
#endif
vec4 FetchTex2D(in uint slot, in vec2 coord, in vec2 offset, in vec2 scale, in float lod) {
	return textureLod(sampler2D(TEXTURES_2D[slot], SAMPLER[1]), offset + coord * scale, lod);
}
vec4 FetchTex2D(in uint slot, in vec2 coord, in float lod) {
	return textureLod(sampler2D(TEXTURES_2D[slot], SAMPLER[1]), coord, lod);
}

vec4 FetchTexCube(in uint slot, in vec3 vector) {
	return texture(samplerCube(TEXTURES_CUBE[slot], SAMPLER[1]), vector);   
}

vec4 FetchTexCube(in uint slot, in vec3 vector, in float lod) {
	return textureLod(samplerCube(TEXTURES_CUBE[slot], SAMPLER[1]), vector, lod);   
}

vec4 FetchTex3D(in uint slot, in vec3 vector) {
	return texture(sampler3D(TEXTURES_3D[slot], SAMPLER[1]), vector);   
}

vec4 FetchTex3D(in uint slot, in vec3 vector, in float lod) {
	return textureLod(sampler3D(TEXTURES_3D[slot], SAMPLER[1]), vector, lod);   
}

//material////////////////////////////////////////////////////////////////////////////

// FetchMaterial已随刀5退役（覆盖域平铺表死亡；调用者=legacy rchit三兄弟+SC rasterize本就全休眠）

int FetchMaterialInt(in Material material, in int index) {
	return material.ints[index]; 
}

float FetchMaterialFloat(in Material material, in int index) {
	return material.floats[index]; 
}

vec4 FetchMaterialColor(in Material material, in int index) {
	return material.colors[index]; 
}

vec4 FetchMaterialTex2D(in Material material, in int index, in vec2 coord) {
	return FetchTex2D(material.textureSlots2D[index], coord, material.textureOffset, material.textureScale);
}

vec4 FetchMaterialTex2D(in Material material, in int index, in vec2 coord, in float lod) {
	return FetchTex2D(material.textureSlots2D[index], coord, material.textureOffset, material.textureScale, lod);
}

vec4 FetchMaterialTexCube(in Material material, in int index, in vec3 vector) {
	return FetchTexCube(material.textureSlotsCube[index], vector);
}

vec4 FetchMaterialTexCube(in Material material, in int index, in vec3 vector, in float lod) {
	return FetchTexCube(material.textureSlotsCube[index], vector, lod);
}

vec4 FetchMaterialTex3D(in Material material, in int index, in vec3 vector) {
	return FetchTex3D(material.textureSlots3D[index], vector);
}

vec4 FetchMaterialTex3D(in Material material, in int index, in vec3 vector, in float lod) {
	return FetchTex3D(material.textureSlots3D[index], vector, lod);
}

vec4 FetchBaseColor(in Material material){
    return material.baseColor;  
}

float FetchRoughness(in Material material, in vec2 coord){
    if(material.textureArm > 0)        
    {
        vec3 arm = FetchTex2D(material.textureArm, coord, material.textureOffset, material.textureScale).xyz;
        arm = pow(arm, vec3(1.0/2.2));          //gamma矫正

        return arm.y;
    }
    else return clamp(material.roughness, 0.00001, 0.99999); 
}

float FetchMetallic(in Material material, in vec2 coord){
    if(material.textureArm > 0)        
    {
        vec3 arm = FetchTex2D(material.textureArm, coord, material.textureOffset, material.textureScale).xyz;
        arm = pow(arm, vec3(1.0/2.2));          //gamma矫正

        return arm.z;
    }
    else return clamp(material.metallic, 0.00001, 0.99999);   
}

float FetchAO(in Material material, in vec2 coord){
    if(material.textureArm > 0)        
    {
        vec3 arm = FetchTex2D(material.textureArm, coord, material.textureOffset, material.textureScale).xyz;
        arm = pow(arm, vec3(1.0/2.2));          //gamma矫正

        return arm.x;
    }
    else return 1.0f;   
}

vec3 FetchEmission(in Material material){
    return material.emission.xyz * material.emission.w; 
}

float FetchEmissionIntencity(in Material material){
    return material.emission.w; 
}

// 原始反照率 = baseColor × diffuse贴图
vec4 FetchAlbedo(in Material material, in vec2 coord) {
    if(material.textureDiffuse > 0)
    {
        vec4 albedo = FetchTex2D(material.textureDiffuse, coord, material.textureOffset, material.textureScale);
        albedo = pow(albedo, vec4(1.0/2.2));            //gamma矫正
        albedo = FetchBaseColor(material) * albedo;

        return albedo;
    }
    else return FetchBaseColor(material);
}

vec3 FetchNormal(in Material material, in vec2 coord, in vec3 normal, in vec4 tangent) {
	if(material.textureNormal > 0)     
    {
        //计算每像素的tbn矩阵可以避免在vert shader输出上的额外两个vec3的插值，其实还会更快！
        float fSign = tangent.w < 0 ? -1 : 1;
        highp vec3 n = normalize(normal);
        highp vec3 t = normalize(tangent.xyz - n * dot(n, tangent.xyz));
        highp vec3 b = fSign * normalize(cross(n, t));   // B = cross(N, T) * 手性

        highp mat3 TBN = mat3(t, b, n);

        vec3 texNormal = FetchTex2D(material.textureNormal, coord, material.textureOffset, material.textureScale).xyz;
        vec3 outNormal = normalize(texNormal * 2.0 - 1.0);  
        outNormal = normalize(TBN * outNormal);

        return outNormal;
    }

    else return normal;
}

vec4 FetchArm(in Material material, in vec2 coord) {
	if(material.textureArm > 0)        return FetchTex2D(material.textureArm, coord, material.textureOffset, material.textureScale);
    else return vec4(1.0f, 1.0f, 0.0f, 0.0f);
}

vec4 FetchSpecular(in Material material, in vec2 coord) {
	if(material.textureSpecular > 0)        return FetchTex2D(material.textureSpecular, coord, material.textureOffset, material.textureScale);
    else return vec4(0.0f, 0.0f, 0.0f, 0.0f);
}

// ———— GetSurfaceInfo（B真值源=材质域族长；20————
// 三源教义：A屏源=gbuffer.glsl DecodeGBuffer（B的屏幕有损投影）；B真值=此处（顶点/命中处直构，唯一真值，
// 顾客=光栅三写opaque/thin/forward+query命中RayQueryHitSurface+PT rchit命中）；C载荷源=trace侧payload
// 字段直读（未来PT薄壳刀，扁平载全量SurfaceInfo）。
// 吸收三份手搓Fetch块的公共体：材质贴图采样+useVertexColor+金属度拆分+（thin/forward）写入期虹彩烘焙。
// 留在调用侧：alphaClip discard与clusterInspect（pass机械量）。
// bakeIridescence：thin/forward传true=按viewDir视角烘焙薄膜F0并置specF（且仅当材质iridescence!=0，
// 非虹彩薄材质走正常Schlick）；opaque传false（拆分定案：不透明路无薄膜）。
// diffuse约定：albedo*(1-m)，不乘HRP的0.96。
// viewDir（刀①RT直构）：烘焙视角方向——光栅=相机方向，RT直构=入射射线方向；内部normalize
// （bake=false时无人读，传语义诚实值即可）。
// 座右铭（未接线生产线登记——桩=诚实的零值，缺什么明着缺，不偷偷近似）：
//   aniso/clearCoat/sheen/Ld 桩=0：Material无字段→整条生产线未建；启用者=aniso刀(tangent三件套接线)/
//     clearCoat·sheen刀/次表面pass(配ImportanceSampleRd)。
//   iridescence(S运行时通道) 桩=0：数据已就位(material.iridescence)但走烘焙双轨(specF=1)；运行时逐光路
//     求值（pbs.glsl的S.iridescence>0.5分支）等RT镜面刀启用，烘焙轨届时退役。
//   textureSpecular槽+FetchSpecular+FetchArm：全库零调用者（在册；specular贴图→F0接线是未来启用者）。
//   emission强度除法历史悬案：TODO随迁（见下方FetchEmission调用处）。
// v2钥匙从objectID改为materialID（材质下放draw级——光栅=firstInstance白嫖gl_InstanceIndex，
// RT=OBJECTS.materialID（单元2改记录行+override）；FetchMaterialID为旧objectID两跳的桥）
// 读者仅cluster vert三兄弟+RT哨兵分支——
// 摊平光栅材质=命令firstInstance、摊平RT材质=记录行；字段终删时点=刀2/刀3
// FetchMaterialID已随刀5退役（覆盖域平铺表死亡）——材质解析两本账新口径：
//   光栅簇=旁表列2（traversal合成期表2配方烙定）；RT命中=ray_query.glsl A行表1票→col1 cell→配方
Material FetchMaterialByID(in uint materialID)
{
    return MATERIALS.slot[materialID];
}

SurfaceInfo GetSurfaceInfo(uint materialID, vec2 texCoord, vec3 worldPos, vec3 normal, vec4 tangent, vec3 vColor, bool bakeIridescence, vec3 viewDir)
{
    Material material = MATERIALS.slot[materialID];
    vec4 albedo = FetchAlbedo(material, texCoord);

    if(material.useVertexColor != 0)
        albedo.xyz *= vColor;

    float metallic = FetchMetallic(material, texCoord);

    SurfaceInfo S;
    S.diffuse     = albedo.xyz * (1.0f - metallic);
    S.transparent = 1.0f - albedo.a;
    S.normal      = FetchNormal(material, texCoord, normal, tangent);
    S.gnormal     = normalize(normal);
    S.emission    = FetchEmission(material);            // TODO 自发光强度除法的历史悬案随采集收编
    S.ao          = FetchAO(material, texCoord);
    S.roughness   = FetchRoughness(material, texCoord);
    S.F0          = mix(vec3(0.04f), albedo.xyz, metallic);
    S.ior         = material.ior;
    S.index2      = material.index2;
    S.dinc        = material.dinc;
    S.specF       = 0.0f;

    if(bakeIridescence && material.iridescence != 0)
    {
        // 薄膜干涉F0：按传入视角烘焙（光栅=相机冻结，RT=入射射线冻结；视角冻结是已知近似，SSR/RT镜面读到冻结色）
        vec3 V = normalize(viewDir);
        float cosTheta1 = clamp(dot(S.normal, V), 0.0, 1.0);
        float cosTheta2 = sqrt(max(0.0, 1.0 - (1.0 - cosTheta1 * cosTheta1) / max(1e-7, material.ior * material.ior)));
        S.F0 = IridescenceFresnel(cosTheta1, cosTheta2, material.ior, material.index2, metallic, material.dinc);
        S.specF = 1.0f;
    }

    // 全量预留：RT直构档才有生产者（tangent例外——签名本就携带真值，顺手上车；
    // aniso开关翻之前无读者；零向量防NaN（bunny类垃圾切线在册））
    S.tangent     = dot(tangent.xyz, tangent.xyz) > 0.0f ? normalize(tangent.xyz) : vec3(0.0f);
    S.aniso       = 0.0f;
    S.iridescence = 0.0f;
    S.clearCoat   = 0.0f;
    S.sheen       = 0.0f;
    S.Ld          = 0.0f;
    return S;
}

//默认纹理////////////////////////////////////////////////////////////////////////////


#endif
layout(set = 1, binding = SET1_BINDING_SKYBOX_IBL) uniform textureCube SKYBOX_IBL[2];    // diffuse, specular
// Sobol-BND组3（Heitz）：sampler.glsl的表；值域[0,255]整数，texelFetch直读，严禁SRGB采样
layout(set = 1, binding = SET1_BINDING_SOBOL) uniform texture2D SOBOL;                // 256x256 (维度,样本号)
layout(set = 1, binding = SET1_BINDING_SCRAMBLING_TILE) uniform texture2D SCRAMBLING_TILE;    // 128x1024，3D层按HRP扁平序平铺
layout(set = 1, binding = SET1_BINDING_RANKING_TILE) uniform texture2D RANKING_TILE;          // 128x1024，同上
