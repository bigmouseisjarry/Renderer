#ifndef SET1_DEFINES_GLSL
#define SET1_DEFINES_GLSL


// SET1_BINDING_TLAS(0)已退役：槽位留空不复用（防set1全体重编号）
#define SET1_BINDING_PRIMITIVE_INSTANCES                        1
#define SET1_BINDING_MATERIAL                      2
#define SET1_BINDING_LIGHT                         3
#define SET1_BINDING_VERTEX                        4
// 6=MESH_CLUSTER / 7=MESH_CLUSTER_GROUP / 25=DDGI_SETTING：12-05清尾刀退役（块已删，槽号留空不复用）
#define SET1_BINDING_SKYBOX_IBL                    8
#define SET1_BINDING_BINDLESS_POSITION             9
#define SET1_BINDING_BINDLESS_NORMAL               10
#define SET1_BINDING_BINDLESS_TANGENT              11
#define SET1_BINDING_BINDLESS_TEXCOORD             12
#define SET1_BINDING_BINDLESS_COLOR                13
#define SET1_BINDING_BINDLESS_BONE_INDEX           14
#define SET1_BINDING_BINDLESS_BONE_WEIGHT          15
#define SET1_BINDING_BINDLESS_ANIMATION            16
#define SET1_BINDING_BINDLESS_INDEX                17
#define SET1_BINDING_BINDLESS_SAMPLER              18
#define SET1_BINDING_BINDLESS_TEXTURE_1D           19
#define SET1_BINDING_BINDLESS_TEXTURE_1D_ARRAY     20
#define SET1_BINDING_BINDLESS_TEXTURE_2D           21
#define SET1_BINDING_BINDLESS_TEXTURE_2D_ARRAY     22
#define SET1_BINDING_BINDLESS_TEXTURE_CUBE         23
#define SET1_BINDING_BINDLESS_TEXTURE_3D           24
#define SET1_BINDING_SOBOL                         26
#define SET1_BINDING_SCRAMBLING_TILE               27
#define SET1_BINDING_RANKING_TILE                  28
#define SET1_BINDING_RT_RECORD                     29
#define SET1_BINDING_NANITE_OVERRIDE               30
#define SET1_BINDING_PRIMITIVES                    31    // ★拆分刀12-12：A账本独立块PRIMITIVES.primitives（B=b1 PRIMITIVE_INSTANCES.instances）

#endif
