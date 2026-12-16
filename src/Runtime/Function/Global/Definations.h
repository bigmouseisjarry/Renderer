#pragma once

#define ENABLE_DEBUG_MODE 0                         //启用调试模式（验证层特性与逐命令printf，见VulkanUtil.h/RHICommandList.h）
#define ENABLE_RAY_TRACING 1                        //启用硬件光追

// RDG统一审计开关：提交计划构造性不变量的运行时断言
#define ENABLE_RDG_AUDIT 0     // 刀0诊断期曾开(零触发=值序健全)，还原默认

#define FRAMES_IN_FLIGHT 2							//帧缓冲数目
#define WINDOW_WIDTH 2048                           //32 * 64   16 * 128
#define WINDOW_HEIGHT 1152                          //18 * 64   9 * 128
//#define WINDOW_WIDTH 1920                           
//#define WINDOW_HEIGHT 1080    

#define HALF_WINDOW_WIDTH (WINDOW_WIDTH / 2)
#define HALF_WINDOW_HEIGHT (WINDOW_HEIGHT / 2)

#define MAX_BINDLESS_RESOURCE_SIZE 102400	        //bindless 单个binding的最大描述符数目
#define MAX_PER_FRAME_RESOURCE_SIZE 102400			//全局的缓冲大小（个数）,包括动画，材质等
#define MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE 102400		    //全局最大支持的物体数目（=B账本实例行容量）
#define MAX_PRIMITIVE_SIZE 8192			            //A账本组件行容量（12-09对齐UE GPUScene两级行：A=组件公摊+区间地址票，B=逐实例变换）

// ★期2多视图（UE 5.8.4对照定案，plan=binary-jumping-lemur.md）：每帧剔除视图注册表容量
//   （UE Nanite=4096/传统compaction=256之间取低；12点灯×6面+杂项<128留2倍余量）
#define MAX_VIEWS_PER_FRAME 128
#define TICKETS_PER_VIEW_SHADOW 8192            // 阴影视图票据窗容量（视图0=主视图享MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE全额档=单视图期行为零回归）
#define TICKET_STREAM_TOTAL (MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE + (MAX_VIEWS_PER_FRAME - 1) * TICKETS_PER_VIEW_SHADOW)   // 票据流总容量（主区800KB+阴影区8.3MB≈9.1MB）


#define MAX_LIGHT_COUNT 10240						//arena总容量（D方向+L局部+A面光 < MAX；ZBin的255政策独立管L）
#define MAX_VOLUME_LIGHT_COUNT 100                  //体积光源最大数目

#define CLUSTER_TRIANGLE_SIZE 128                   //每个cluster内的三角形数目，固定尺寸
#define CLUSTER_GROUP_SIZE 32                       //每个cluster group内的最大cluster数目
#define MIN_CLUSTER_GROUP_SIZE 8                    //group下限
#define MAX_PER_FRAME_CLUSTER_SIZE 102400           //全局最大支持的cluster数目
#define MAX_PER_PASS_PIPELINE_STATE_COUNT 64        //每个mesh pass支持的最大的不同管线状态数目
#define MAX_DGC_SEQUENCE_CAP 16384                  //Execute序列/preprocess查询口径上限
                                                    //（execset文法~1.15KB/序列：16384≈19MB/块×4≈76MB；超档=traversal饱和门
                                                    //丢簇视觉弹层，execCount封顶无越界；与include/defines.glsl同名宏同源同值）
#define MAX_DGC_MESH_SEQUENCE_CAP 4096              //case A段Execute序列口径（CPU组装期已知，
                                                    //超档=尾部Section截断不画+告警，零UB；4096≈5MB/块）

// ===== 帧首剔除链重建刀2：判决表/配方表常量 =====
#define DGC_BIN_PASS_COUNT 4                        //判决表栏数（静态枚举：0=主光栅[GBuffer/Forward/Sky] 1=深度 2/3备用；
                                                    //★视图维不在表里——阴影共用深度栏）
#define MAX_SECTION_COUNT_PER_COMPONENT 260         //每组件段数上限（判决块定宽=此值；12-12容量刀16→260：scene资产257段，
                                                    // 16档截断=段16..256判决cell/根种子全失=庙体缺失+材质串段双症状；判决表2MB→34MB）
#define MAX_BIN_COUNT 16384                         //配方表容量=桶数上限（桶号=表2下标；RRM桶分配器容量）

#define MAX_LIGHTS_PER_CLUSTER 8                    //SC direct_lighting每tile共享列表上限
#define LIGHT_CLUSTER_GRID_SIZE 64                  //ZBin tile像素尺寸
#define LIGHT_CLUSTER_WIDTH (WINDOW_WIDTH / LIGHT_CLUSTER_GRID_SIZE)    // X轴
#define LIGHT_CLUSTER_HEIGHT (WINDOW_HEIGHT / LIGHT_CLUSTER_GRID_SIZE)  // Y轴
#define MAX_ZBIN_LOCAL_LIGHTS 255                   //局部灯硬顶（entry索引字段8位）
#define ZBIN_LIGHTS_PER_TILE 32                     //每tile entry上限（超编静默截断=政策本体）
#define ZBIN_BIN_COUNT 24                           //ZBin bin数（entry内嵌掩码24位全用，对数分布）

#define DIFFUSE_IBL_SIZE 32							//漫反射IBL尺寸
#define SPECULAR_IBL_SIZE 128						//镜面反射IBL尺寸

#define MIN_RAY_TRACING_DISTANCE 0.001              //光追最短追踪距离
#define MAX_RAY_TRACING_DISTANCE 10000.0            //光追最长追踪距离

#define DDGI_IRRADIANCE_PROBE_SIZE 8                //DDGI使用的辐照度贴图，单个probe的纹理尺寸
#define DDGI_DEPTH_PROBE_SIZE 16                    //DDGI使用的深度贴图，单个probe的纹理尺寸


#define VOLUMETRIC_FOG_SIZE_X 320                   //体积雾使用的屏幕空间texture3d的分辨率
#define VOLUMETRIC_FOG_SIZE_Y 180
#define VOLUMETRIC_FOG_SIZE_Z 128

#define CLIPMAP_VOXEL_COUNT 64                      //clipmap的边长
#define CLIPMAP_MIN_VOXEL_SIZE 0.2                  //clipmap的mip0层级体素尺寸
#define CLIPMAP_MIPLEVEL 5                          //clipmap的mip层级

#define MAX_GIZMO_PRIMITIVE_COUNT 102400            //gizmo可以绘制的最大图元数目


// #define MAX_BONE_INFLUENCE 4						//单顶点最大的骨骼影响数
// #define MAX_BONE_SIZE 200							//动画的最大骨骼数

// #define MAX_INSTANCE_COUNT 10240					//光追支持的最大实例数目



// #define MAX_ANISOTROPY 2							//最大各向异性，对性能影响还不小

// #define DIFFUSE_IBR_SIZE 32							//漫反射IBL尺寸
// #define SPECULAR_IBR_SIZE 128						//镜面反射IBL尺寸
// #define BRDF_LUT_SIZE 450							//BRDF_LUT尺寸



