/*
 * mma_nixl_plugin.cpp — NIXL Plugin entry points for MMA backend
 *
 * 手动定义 plugin 结构，避免 include backend_plugin.h（它拉入 abseil 依赖）
 */

#include "mma_nixl_engine.h"

// ============================================================
// 手动复制 NIXL plugin 接口定义（避免 abseil 依赖）
// ============================================================
#define NIXL_PLUGIN_API_VERSION 1
#define NIXL_PLUGIN_EXPORT __attribute__((visibility("default")))

class nixlBackendPlugin {
public:
    int api_version;
    nixlBackendEngine* (*create_engine)(const nixlBackendInitParams* init_params);
    void (*destroy_engine)(nixlBackendEngine* engine);
    const char* (*get_plugin_name)();
    const char* (*get_plugin_version)();
    nixl_b_params_t (*get_backend_options)();
    nixl_mem_list_t (*get_backend_mems)();
};

// ============================================================
// Plugin 实现
// ============================================================

static nixlBackendEngine* mma_create_engine(const nixlBackendInitParams* init_params) {
    auto* engine = new nixlMmaEngine(init_params);
    if (engine->getInitErr()) {
        delete engine;
        return nullptr;
    }
    return engine;
}

static void mma_destroy_engine(nixlBackendEngine* engine) {
    delete engine;
}

static const char* mma_get_name() { return "MMA"; }
static const char* mma_get_version() { return "1.0.0"; }

static nixl_b_params_t mma_get_options() {
    return {{"socket_path", "/tmp/mma_daemon.sock"}};
}

static nixl_mem_list_t mma_get_mems() {
    return {DRAM_SEG, VRAM_SEG};
}

static nixlBackendPlugin mma_plugin = {
    NIXL_PLUGIN_API_VERSION,
    mma_create_engine,
    mma_destroy_engine,
    mma_get_name,
    mma_get_version,
    mma_get_options,
    mma_get_mems
};

// ============================================================
// 导出 C 入口点
// ============================================================

extern "C" NIXL_PLUGIN_EXPORT nixlBackendPlugin*
nixl_plugin_init() {
    return &mma_plugin;
}

extern "C" NIXL_PLUGIN_EXPORT void
nixl_plugin_fini() {}
