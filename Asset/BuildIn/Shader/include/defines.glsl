#ifndef DEFINES_GLSL
#define DEFINES_GLSL

#extension GL_EXT_nonuniform_qualifier : enable
#extension GL_EXT_samplerless_texture_functions : enable
#extension GL_ARB_separate_shader_objects : enable

#ifndef ENABLE_RAY_TRACING
#define ENABLE_RAY_TRACING 1                        //启用硬件光追
#endif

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
// ★期2多视图（与Definations.h同源同值两处同改）：视图注册表容量+票据窗分档
#define MAX_VIEWS_PER_FRAME 128                 // 每帧剔除视图注册表容量（UE Nanite=4096/传统=256之间取低）
#define TICKETS_PER_VIEW_SHADOW 8192            // 阴影视图票据窗容量（视图0=主视图全额档）
#define TICKET_STREAM_TOTAL (MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE + (MAX_VIEWS_PER_FRAME - 1) * TICKETS_PER_VIEW_SHADOW)
// （★RT票据化刀：RT视图行号不再住GLSL——RT_CULL_VIEW_ID常量只在C++侧（RenderStructs.h），
//   shader端viewId一律从push给出=cluster_cull消费端惯例，期3行号漂移改C++一处零重编）
#define MAX_PRIMITIVE_SIZE 8192			            //A账本组件行容量（12-09对齐UE GPUScene两级行）


#define MAX_LIGHT_COUNT 10240					//arena总容量（D方向+L局部+A面光 < MAX；ZBin的255政策独立管L）
#define LIGHT_ID_INVALID 0xFFFFFFFFu			//无效灯槽哨兵（真紧凑arena下0是合法槽，旧"0=无效"约定退役）
#define MAX_VOLUME_LIGHT_COUNT 100                   //体积光源最大数目

#define CLUSTER_TRIANGLE_SIZE 128                   //每个cluster内的三角形数目，固定尺寸
#define CLUSTER_GROUP_SIZE 32                       //每个cluster ghroup内的最大cluster数目
#define MAX_PER_FRAME_CLUSTER_SIZE 102400           //全局最大支持的cluster数目
#define MAX_PER_PASS_PIPELINE_STATE_COUNT 64        //每个mesh pass支持的最大的不同管线状态数目
#define MAX_DGC_SEQUENCE_CAP 16384                  //Execute序列/preprocess口径上限
#define MAX_DGC_MESH_SEQUENCE_CAP 4096              //case A段Execute序列口径（与Definations.h同源两处同改）
                                                    //（execset文法~1.15KB/序列：16384≈19MB/块；超档=traversal饱和门丢簇
                                                    //视觉弹层，execCount封顶无越界；与Definations.h同名宏同源同值，扩档两处同步）
#define MAX_SECTION_COUNT_PER_COMPONENT 260         //每组件段数上限（判决块定宽=此值；与Definations.h同源同值；12-12容量刀16→260）

#define MAX_LIGHTS_PER_CLUSTER 8                    //SC direct_lighting每tile共享列表上限
#define LIGHT_CLUSTER_GRID_SIZE 64                  //ZBin tile像素尺寸
#define LIGHT_CLUSTER_WIDTH (WINDOW_WIDTH / LIGHT_CLUSTER_GRID_SIZE)    // X轴
#define LIGHT_CLUSTER_HEIGHT (WINDOW_HEIGHT / LIGHT_CLUSTER_GRID_SIZE)  // Y轴
#define MAX_ZBIN_LOCAL_LIGHTS 255                   //局部灯硬顶（entry索引字段8位）
#define ZBIN_LIGHTS_PER_TILE 32                     //每tile entry上限
#define ZBIN_BIN_COUNT 24                           //bin数（entry内嵌掩码24位全用，对数分布）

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

// Surface Cache常量块已随SC退役
#define SURFACE_CACHE_LOD_SIZE(x) (MAX_SURFACE_CACHE_LOD_SIZE >> (x))
#endif
