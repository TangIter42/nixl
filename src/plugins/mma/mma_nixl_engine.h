/*
 * mma_nixl_engine.h — MMA Backend Engine for NIXL
 *
 * 实现 NIXL 的 nixlBackendEngine 接口，将 GPU↔Host 传输请求
 * 转发给 MMA Daemon 执行多路 relay 传输。
 *
 * 编译为 libplugin_MMA.so，放入 NIXL plugin 目录即可被加载。
 */

#ifndef NIXL_SRC_PLUGINS_MMA_MMA_ENGINE_H
#define NIXL_SRC_PLUGINS_MMA_MMA_ENGINE_H

#include "backend/backend_engine.h"
#include "client/ipc_client.h"

#include <cuda_runtime.h>
#include <cstring>
#include <unordered_map>
#include <mutex>
#include <atomic>

// ============================================================
// MMA Backend Metadata (per registered memory region)
// ============================================================
class nixlMmaBackendMD : public nixlBackendMD {
public:
    void* ptr;
    size_t size;
    int gpu_id;                      // -1 for host memory
    nixl_mem_t mem_type;
    cudaIpcMemHandle_t ipc_handle;   // valid only for VRAM
    size_t shm_offset;               // offset in shared pool (for DRAM)

    nixlMmaBackendMD(bool isPrivate) : nixlBackendMD(isPrivate) {
        ptr = nullptr;
        size = 0;
        gpu_id = -1;
        mem_type = DRAM_SEG;
        memset(&ipc_handle, 0, sizeof(ipc_handle));
        shm_offset = 0;
    }
    ~nixlMmaBackendMD() override = default;
};

// ============================================================
// MMA Backend Request Handle (per transfer operation)
// ============================================================
class nixlMmaBackendReqH : public nixlBackendReqH {
public:
    uint64_t request_id;        // from IpcClient
    bool completed;
    bool success;

    nixlMmaBackendReqH() : nixlBackendReqH(), request_id(0),
                            completed(false), success(false) {}
    ~nixlMmaBackendReqH() override = default;
};

// ============================================================
// MMA Backend Engine
// ============================================================
class nixlMmaEngine : public nixlBackendEngine {
private:
    mutable mma::IpcClient client_;
    mutable std::mutex client_mutex_;
    bool connected_ = false;

public:
    explicit nixlMmaEngine(const nixlBackendInitParams* init_params);
    ~nixlMmaEngine() override;

    // ========== Capability declarations ==========

    bool supportsRemote() const override { return false; }
    bool supportsLocal()  const override { return true; }
    bool supportsNotif()  const override { return false; }

    nixl_mem_list_t getSupportedMems() const override {
        return {DRAM_SEG, VRAM_SEG};
    }

    // ========== Memory registration ==========

    nixl_status_t registerMem(const nixlBlobDesc& mem,
                              const nixl_mem_t& nixl_mem,
                              nixlBackendMD*& out) override;

    nixl_status_t deregisterMem(nixlBackendMD* meta) override;

    // ========== Connection (no-op for local backend) ==========

    nixl_status_t connect(const std::string& remote_agent) override {
        return NIXL_SUCCESS;
    }

    nixl_status_t disconnect(const std::string& remote_agent) override {
        return NIXL_SUCCESS;
    }

    nixl_status_t unloadMD(nixlBackendMD* input) override {
        return NIXL_SUCCESS;
    }

    // ========== Transfer operations ==========

    nixl_status_t prepXfer(const nixl_xfer_op_t& operation,
                           const nixl_meta_dlist_t& local,
                           const nixl_meta_dlist_t& remote,
                           const std::string& remote_agent,
                           nixlBackendReqH*& handle,
                           const nixl_opt_b_args_t* opt_args = nullptr) const override;

    nixl_status_t postXfer(const nixl_xfer_op_t& operation,
                           const nixl_meta_dlist_t& local,
                           const nixl_meta_dlist_t& remote,
                           const std::string& remote_agent,
                           nixlBackendReqH*& handle,
                           const nixl_opt_b_args_t* opt_args = nullptr) const override;

    nixl_status_t checkXfer(nixlBackendReqH* handle) const override;

    nixl_status_t releaseReqH(nixlBackendReqH* handle) const override;

    // ========== Local metadata ==========

    nixl_status_t loadLocalMD(nixlBackendMD* input, nixlBackendMD*& output) override {
        output = input;
        return NIXL_SUCCESS;
    }
};

#endif // NIXL_SRC_PLUGINS_MMA_MMA_ENGINE_H
