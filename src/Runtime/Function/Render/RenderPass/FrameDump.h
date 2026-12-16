#pragma once

#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHI.h"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// Final LDR（tonemap后/Gizmo与UI合成前）逐帧回读。
// 链路：PostProcessing::Build内在产出Final LDR的compute pass之后追加RDG拷贝pass
// （Final LDR → 本类一次性大staging（GPU_TO_CPU persistent map），每帧独立偏移区，
//  帧内CPU零开销不给"慢帧/时序"嫌疑变量添扰动）；抓帧窗口收满后MainLoop自动退出
// 并一次性落盘 frames.raw + meta.txt（逐帧tick/slot/offset三元组）。
// 门控=环境变量TOY_DUMP；未启用时零pass零开销：
//   TOY_DUMP=1  TOY_DUMP_START=90（起始帧号）  TOY_DUMP_COUNT=160（帧数，超1GB预算自动裁剪）
//   TOY_DUMP_DIR=framedump（落盘目录，相对工作目录）
// 分析：frames.raw逐帧diff → "隔帧"节奏判决（槽0=每帧重建BL vs 槽1=首帧后冻结）。
class FrameDump
{
public:
    static bool Enabled()
    {
        static bool enabled = std::getenv("TOY_DUMP") != nullptr;
        return enabled;
    }

    // PostProcessing::Build调用（Enabled时）：窗口内→返回staging并给出本帧偏移；窗口外→nullptr
    static RHIBufferRef PrepareRegion(uint32_t& outOffset, uint32_t& outBytes)
    {
        State& s = state();
        if(!s.ready) init(s);
        if(!s.ready) return nullptr;

        uint32_t tick = EngineContext::GetCurretTick();
        if(tick < s.startTick) return nullptr;
        uint32_t region = tick - s.startTick;
        if(region >= s.count) return nullptr;

        outOffset = region * s.frameBytes;
        outBytes = s.frameBytes;
        s.regions.push_back({tick, EngineContext::CurrentFrameIndex(), region});
        s.captured++;
        if(s.captured == 1)
            ENGINE_LOG_INFO("[FrameDump] start: tick={} slot={} frameBytes={} count={}",
                tick, EngineContext::CurrentFrameIndex(), s.frameBytes, s.count);
        return s.staging;
    }

    static bool ShouldExit()
    {
        State& s = state();
        return s.ready && s.count > 0 && s.captured >= s.count;
    }

    // 调用方保证GPU静默（RHI线程WaitIdle + 三类队列WaitIdle之后）
    static void Flush()
    {
        State& s = state();
        if(!s.ready || s.regions.empty()) return;

        const char* dirEnv = std::getenv("TOY_DUMP_DIR");
        std::filesystem::path dir = dirEnv ? dirEnv : "framedump";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);

        const uint8_t* base = (const uint8_t*)s.staging->Map();

        {
            std::ofstream raw(dir / "frames.raw", std::ios::binary | std::ios::trunc);
            for(const auto& r : s.regions)
                raw.write((const char*)(base + (size_t)r.region * s.frameBytes), s.frameBytes);
        }

        {
            std::ofstream meta(dir / "meta.txt");
            meta << "width " << s.width << "\nheight " << s.height << "\n"
                 << "bytesPerPixel 4\nformat " << s.format << "\n"
                 << "frameBytes " << s.frameBytes << "\ncount " << s.regions.size() << "\n";
            meta << "region tick slot offset\n";
            for(const auto& r : s.regions)
                meta << r.region << " " << r.tick << " " << r.slot << " "
                     << (size_t)r.region * s.frameBytes << "\n";
        }

        ENGINE_LOG_INFO("[FrameDump] flushed {} frames -> {}", s.regions.size(), dir.string());
    }

private:
    struct Region { uint32_t tick; uint32_t slot; uint32_t region; };
    struct State
    {
        bool ready = false;
        RHIBufferRef staging;
        uint32_t width = 0, height = 0;
        uint32_t frameBytes = 0;
        uint32_t startTick = 0;
        uint32_t count = 0;
        uint32_t captured = 0;
        uint32_t format = 0;
        std::vector<Region> regions;
    };

    static State& state() { static State s; return s; }

    static void init(State& s)
    {
        s.ready = false;
        Extent2D extent = EngineContext::Render()->GetWindowsExtent();
        s.width = extent.width;
        s.height = extent.height;
        s.frameBytes = (uint32_t)extent.width * extent.height * 4;
        s.startTick = envOr("TOY_DUMP_START", 90);
        s.count = envOr("TOY_DUMP_COUNT", 160);
        s.format = (uint32_t)EngineContext::Render()->GetColorFormat();

        const uint64_t budget = 1ull << 30;   // 1GB主机可见内存预算（超了裁帧数）
        if((uint64_t)s.frameBytes * s.count > budget)
            s.count = (uint32_t)(budget / s.frameBytes);

        s.staging = EngineContext::RHI()->CreateBuffer({
            .size = (uint64_t)s.frameBytes * s.count,
            .memoryUsage = MEMORY_USAGE_GPU_TO_CPU,
            .type = RESOURCE_TYPE_RW_BUFFER,
            .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});
        if(s.staging == nullptr)
        {
            ENGINE_LOG_INFO("[FrameDump] staging alloc failed ({} MB), disabled",
                (uint32_t)((uint64_t)s.frameBytes * s.count / (1024 * 1024)));
            return;
        }
        s.ready = true;
        ENGINE_LOG_INFO("[FrameDump] armed: {}x{} frameBytes={} start={} count={} ({} MB)",
            s.width, s.height, s.frameBytes, s.startTick, s.count,
            (uint32_t)((uint64_t)s.frameBytes * s.count / (1024 * 1024)));
    }

    static uint32_t envOr(const char* name, uint32_t fallback)
    {
        const char* v = std::getenv(name);
        return v ? (uint32_t)atoi(v) : fallback;
    }
};
