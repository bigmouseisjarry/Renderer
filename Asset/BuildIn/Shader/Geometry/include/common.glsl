#include "../../include/set2/set2.glsl"
#include "../../include/set0/set0.glsl"
#include "../../include/sky.glsl"
#include "../../include/coordinate.glsl"
#include "../../include/screen.glsl"
#include "../../include/sampler.glsl"
#include "../../include/pbs.glsl"
#include "../../include/gbuffer.glsl"
#include "../../include/ray_query.glsl"
#include "../../include/light.glsl"
#include "../../include/reprojection.glsl"
#include "../../include/gizmo.glsl"

// passType=C++ MeshPassType枚举值（两本账对齐12-09刀2——此前3/4/5/6是阴影槽退役前旧值，
//   GBuffer/Forward自11-01起一直未进屏空剔除分支=静默全可见，本刀修正）
#define DEPTH_PASS_INDEX 0
#define G_BUFFER_PASS_INDEX 1
#define FORWARD_PASS_INDEX 2
#define TRANSPARENT_PASS_INDEX 3
#define SKY_PASS_INDEX 5                       // 天空恒可见（不入emit_draw.comp屏空分支，常量仅为账本对齐）

