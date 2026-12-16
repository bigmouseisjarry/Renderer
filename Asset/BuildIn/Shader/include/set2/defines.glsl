#ifndef SET2_DEFINES_GLSL
#define SET2_DEFINES_GLSL

// ===== 共享域 0-13（跨pass语义槽）=====
#define SET2_BINDING_HISTORY_DEPTH                      2
#define SET2_BINDING_HISTORY_DEPTH_PYRAMID              3
#define SET2_BINDING_HISTORY_VELOCITY                   4
#define SET2_BINDING_HISTORY_PRIMITIVE_INSTANCE_ID                  5
// 6=DIRECTIONAL_SHADOW / 7=POINT_SHADOW / 8=SURFACE_CACHE / 9=VOLUME_LIGHT_IRRADIANCE /
// 10=VOLUME_LIGHT_DEPTH / 11=MESH_CARD_READBACK：退役空洞（12-05清尾刀，槽号留空不复用）
#define SET2_BINDING_GIZMO_DRAW_DATA                    12
#define SET2_BINDING_CLUSTER_DRAW_INFOS_READ            13

// ===== mesh剔除域 =====
// 14=CLUSTER_DRAW_INFOS_WRITE：侧表写侧退役空洞（12-13侧表退役刀——三钥匙搬进簇行32B自由格，
//     写侧条目随删除；读侧b13同位换绑簇行域只读视图；槽号留空不复用）
// 15=INDIRECT_MESH_DRAW_INFOS / 130=INDIRECT_MESH_SECTION_STATES：剔除判定域/Section状态域退役空洞
// （12-13清尸刀——CPU逐实例展开链死，RS条目同删，槽号留空不复用）
#define SET2_BINDING_MESH_DGC_META                      129    // 32B×槽：caseA剔除计数头（setting自DATAS独立12-06——
                                                               //  GPU写者(drawSize族/execCount)与CPU写数据段边语义分离；★12-15词表刀旧名INDIRECT_MESH_SETTING）
#define SET2_BINDING_MESH_DGC_DRAW_COMMANDS             16

// ===== Present编码域 131-132（12-07透光实验刀：present收口encode=compositor同构）=====
#define SET2_BINDING_PRESENT_LINEAR_IN                  131    // TEXTURE rgba16f（Final LDR=ACES线性域直读）
#define SET2_BINDING_PRESENT_ENCODED_OUT                132    // RW rgba8（精确sRGB编码输出，喂present blit）
// 17=CLUSTER_DGC_DRAW_DATAS / 19=CLUSTER_DGC_GROUP_DATAS（旧名INDIRECT_*）：旧两级剔除退役空洞（RS占位条目仍在C++侧）
#define SET2_BINDING_CLUSTER_DGC_DRAW_COMMANDS          18

// ===== G-Buffer域 =====
#define SET2_BINDING_GBUFFER_DIFFUSE_METALLIC           20
#define SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS           21
#define SET2_BINDING_GBUFFER_EMISSION                   22
#define SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS      23
#define SET2_BINDING_GBUFFER_GEOMETRIC_NORMAL_AO        24
#define SET2_BINDING_GBUFFER_IOR                        25

#define SET2_BINDING_REPROJECTION_RESULT                27
#define SET2_BINDING_FINAL_COLOR                        28     // "Noisy HDR Color"四号归一
#define SET2_BINDING_DI_DIFFUSE_COLOR                   29
#define SET2_BINDING_DI_SPECULAR_COLOR                  30

// ===== DDGI域 =====

// ===== 后处理通用域 =====
#define SET2_BINDING_IN_COLOR                           38
#define SET2_BINDING_OUT_COLOR                          39     // rgba16f契约（HDR中间色）
#define SET2_BINDING_POSTPROCESS_OUT                    40     // v3拆1：post_process的LDR输出(rgba8)
#define SET2_BINDING_EXPOSURE_DATA                      41
#define SET2_BINDING_IN_TEX_ARRAY                       42
#define SET2_BINDING_OUT_TEX_ARRAY                      43
#define SET2_BINDING_BRDF_LUT                           44

// ===== 金字塔/深度域 45-46 =====
#define SET2_BINDING_DEPTH_PYRAMID_LAST_MIP             45
#define SET2_BINDING_DEPTH_PYRAMID_CURRENT_MIP          46

// ===== ReSTIR DI域 =====
#define SET2_BINDING_RESTIR_DI_SETTING                  47
#define SET2_BINDING_RESTIR_DI_RESERVOIRS               48
#define SET2_BINDING_RESTIR_DI_PREV_RESERVOIRS          49
#define SET2_BINDING_RESTIR_DI_RESULT_RESERVOIRS        50

// ===== ReSTIR GI域 =====
#define SET2_BINDING_RESTIR_GI_SETTING                  51
#define SET2_BINDING_RESTIR_GI_RESERVOIRS               52
#define SET2_BINDING_RESTIR_GI_PREV_RESERVOIRS          53
#define SET2_BINDING_RESTIR_GI_RESULT_RESERVOIRS        54
#define SET2_BINDING_GI_DIFFUSE_COLOR                   55
#define SET2_BINDING_GI_SPECULAR_COLOR                  56

// ===== SSSR域 57-63 =====
#define SET2_BINDING_SSSR_HIT_RESULT                    57
#define SET2_BINDING_SSSR_HIT_COLOR                     58
#define SET2_BINDING_SSSR_PDF                           59
#define SET2_BINDING_SSSR_RESOLVE                       60
#define SET2_BINDING_SSSR_HISTORY                       61
#define SET2_BINDING_SSSR_IN_COLOR_PYRAMID              62
#define SET2_BINDING_SSSR_REPROJECTION_RESULT           63

// ===== SVGF域 =====
#define SET2_BINDING_SVGF_HISTORY_GBUFFER_NORMAL        64
#define SET2_BINDING_SVGF_HISTORY_MOMENTS               65
#define SET2_BINDING_SVGF_CURRENT_MOMENTS               66
#define SET2_BINDING_SVGF_HISTORY_COLOR_VARIANCE        67
#define SET2_BINDING_SVGF_CURRENT_COLOR_VARIANCE        68

// ===== SurfaceCache域 69-74 =====

// ===== NRD wrapper域 =====
#define SET2_BINDING_NRD_VIEW_Z                         75
#define SET2_BINDING_NRD_NORMAL                         76
#define SET2_BINDING_NRD_OUT_DIFFUSE                    77
#define SET2_BINDING_NRD_OUT_SPECULAR                   78

// ===== pass私有 79-97 =====
#define SET2_BINDING_TAA_CURRENT_COLOR                  79
#define SET2_BINDING_TAA_HISTORY_COLOR                  80
#define SET2_BINDING_TAA_REPROJECTION_RESULT            81
#define SET2_BINDING_TAA_OUT_COLOR                      82
#define SET2_BINDING_TAA_HISTORY_OUT                    83
#define SET2_BINDING_REPROJECTION_CURRENT_NORMAL        84
#define SET2_BINDING_REPROJECTION_HISTORY_NORMAL        85
#define SET2_BINDING_REPROJECTION_RESULT_OUT            86
#define SET2_BINDING_FOG_VOXEL_CURRENT                  87
#define SET2_BINDING_FOG_VOXEL_HISTORY                  88
#define SET2_BINDING_FOG_VOXEL_INTEGRATED               89
#define SET2_BINDING_FOG_VOXEL_OUT                      90
#define SET2_BINDING_CLIPMAP_A                          91
#define SET2_BINDING_CLIPMAP_B                          92
#define SET2_BINDING_CLIPMAP_C                          93
#define SET2_BINDING_RTB_A                              94
#define SET2_BINDING_PT_A                               95
#define SET2_BINDING_PT_B                               96
#define SET2_BINDING_IBL_A                              97

// ===== ReSTIR DI G-Buffer RW读槽 =====
#define SET2_BINDING_RESTIR_DI_GBUFFER_DIFFUSE        98
#define SET2_BINDING_RESTIR_DI_GBUFFER_NORMAL          99
#define SET2_BINDING_RESTIR_DI_GBUFFER_EMISSION        100
#define SET2_BINDING_RESTIR_DI_GBUFFER_SPECF0          101

// ===== ZBin灯剔除域=====
#define SET2_BINDING_TILE_LIGHTS                      102
// 槽103（SET2_BINDING_BIN_LIGHT_MASKS）已退役

// ===== 太阳直射SIGMA域 1=====
// 104 "Sun Direct Noisy HDR"：R=penumbra噪声影（0=lit，NRD gIn_Penumbra=.x直读）/ GBA=不带影太阳直射
#define SET2_BINDING_SUN_DIRECT_COLOR                 104
// 105/106：Merge读侧（哑元绑定惯例）
#define SET2_BINDING_SUN_DIRECT_TEX                   105
#define SET2_BINDING_SUN_SHADOW_DENOISED              106
// 107 "Sun Translucency Noisy"：x=lit旗标(miss/untraced=1,hit/背光=0，
// 官方PackTranslucency同构 TraceOpaque:835)/ yzw=透射色（opaque场景恒0）
#define SET2_BINDING_SUN_TRANSLUCENCY                 107

// ===== TLAS 108=====
// 声明=边=屏障=跨队列wait=描述符五合一；非trace pass由reflect used探针自动豁免
#define SET2_BINDING_TLAS                             108

// ===== 2d树遍历域 109-113=====
#define SET2_BINDING_NANITE_INSTANCE_TABLE             109   // ★刀5退役（b109瞬态名单死亡；槽号留空不复用）
#define SET2_BINDING_NANITE_PAGES                      110
#define SET2_BINDING_NANITE_HIERARCHY_NODES            111
#define SET2_BINDING_NANITE_HIERARCHY_ATTACHED         112
#define SET2_BINDING_NANITE_CLUSTER_INSTANCE_LISTS     113   // ★刀5退役（簇实例名单死亡；槽号留空不复用）

// ===== 刀3 CLAS域 115-119=====
#define SET2_BINDING_NANITE_CLAS_ADDRESSES             115
#define SET2_BINDING_NANITE_CLAS_PAGE_BASES            116
#define SET2_BINDING_NANITE_THIN_CAP_REFS              117
#define SET2_BINDING_NANITE_THIN_CAP_INFOS             118
#define SET2_BINDING_NANITE_THIN_CAP_REGION_BASES      119

// ===== 阶梯探针域 120=====

// GPU链地址回流三槽（patch CS=TLASUpdatePass专属消费者）
#define SET2_BINDING_THIN_CAP_WRITEBACK              121    // u64×模型（IMPLICIT回写表；EXPLICIT时代=烙死dst，语义翻转为输出）
#define SET2_BINDING_TLAS_INSTANCE_BUFFER            122    // 64B×实例（TLAS实例buffer，patch CS覆写blasReference字段）
#define SET2_BINDING_INSTANCE_MODEL_ROWS             123    // u32×实例（实例→回写表行旁表，0xFFFFFFFF=非薄顶盖）

// 簇段批元数据（stream沿用b18身份；x1024元素分址=MeshPassType下标）
#define SET2_BINDING_CLUSTER_DGC_META                124    // {counts,bases}×64/批（traversal读bases/写counts；Execute读counts；★12-15词表刀旧名CLUSTER_BATCH_META）

// ===== RT切割域 125-128（12-05刀b：TLASUpdatePass内rt_cut两CS——误差CS+走树CS，UE误差/遍历分CS结构）=====
// ★12-16票据化刀：b125/126/128退役空洞（走树入口迁C层RT视图票据窗：卡=A行rtCard/根=资产表行）——槽号留（b109/b113池爆纪律）
#define SET2_BINDING_RT_CUT_DESCRIPTORS              125    // 退役空洞（12-16票据化刀）
#define SET2_BINDING_RT_CUT_ROOTS                    126    // 退役空洞（12-16票据化刀）
#define SET2_BINDING_RT_CUT_ERRORS                   127    // u32×卡行：asuint(float)位型atomicMin目标（NaN全1=无实例=最粗；walk原子交换=认领+自净）
#define SET2_BINDING_RT_CUT_REG_RANGES               128    // 退役空洞（12-16票据化刀）

// ===== 帧首剔除链刀2：判决表/配方表（CPU循环1/2写，合成CS读——消费pass经RDG Import绑定）=====
#define SET2_BINDING_BIN_VERDICT_TABLE               133    // u32×判决块：[组件块][pass栏][段]→0xFFFF|表2下标（A行票binTableOffset寻址）
#define SET2_BINDING_BIN_RECIPE_TABLE                134    // BinRecipe 48B×桶（桶号=下标；RRM桶分配器发放，循环2每帧填）

// ===== 帧首剔除链刀3：C层票据三件（PrimitiveCullPass独占写者；消费者=刀4合成/刀5走树）=====
#define SET2_BINDING_PRIMITIVE_CULL_LIST              135    // PrimitiveCullEntry 8B×参测primitive（CPU每帧烙，组件CollectPrimitiveCullEntry自报直连）
#define SET2_BINDING_CULL_TICKETS                    136    // CullTicket 8B×可见实例（GPU原子发射，无序）
#define SET2_BINDING_CULL_META                       137    // PrimitiveCullMeta 1544B（★期2计数器域per-view数组化）
#define SET2_BINDING_NANITE_ASSET_TABLE              138    // ★刀5：NaniteAssetRow 68B×行（RNM上传期烙死；A行.naniteResourceEntry寻址）
// 139/140/141=NANITE_CANDIDATES/RESOLVE_FLAGS/VIS_BUFFER：刀6软光栅三件退役空洞（12-13清尸刀——
// 软光栅vis路线12-12撤销，shader文件vis_raster/resolve.comp同删，槽号留空不复用）

// ===== ★期2多视图：剔除视图注册表（CPU每帧烙SetCameraInfo钩子；C实例剔除/簇级走树/消费窗按viewId读）=====
#define SET2_BINDING_VIEW_REGISTRY                   142    // ViewDataRow 288B×128（frustum/view/proj/pos/front/near/lodScale/ticketBase/ticketCap/flags/hzbIndex；域和280尾补16对齐）

#endif
