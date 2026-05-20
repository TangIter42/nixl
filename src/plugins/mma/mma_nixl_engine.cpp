/*
 * mma_nixl_engine.cpp — MMA Backend Engine for NIXL (implementation)
 */

#include "mma_nixl_engine.h"

#include <cstdio>
#include <cstring>

// 简易日志宏（不依赖 spdlog/fmt）
#define MMA_LOG_INFO(fmt, ...) fprintf(stderr, "[MMA-NIXL] INFO: " fmt "\n", ##__VA_ARGS__)
#define MMA_LOG_ERROR(fmt, ...) fprintf(stderr, "[MMA-NIXL] ERROR: " fmt "\n", ##__VA_ARGS__)
#define MMA_LOG_WARN(fmt, ...) fprintf(stderr, "[MMA-NIXL] WARN: " fmt "\n", ##__VA_ARGS__)

// ============================================================
// Constructor / Destructor
// ============================================================

nixlMmaEngine::nixlMmaEngine(const nixlBackendInitParams* init_params)
    : nixlBackendEngine(init_params) {

    // 从 custom params 中读取 Daemon socket 路径
    std::string socket_path = "/tmp/mma_daemon.sock";
    std::string val;
    if (getInitParam("socket_path", val) == NIXL_SUCCESS) {
        socket_path = val;
    }

    // 连接 MMA Daemon
    if (!client_.connect(socket_path)) {
        MMA_LOG_ERROR("failed to connect to Daemon at %s", socket_path.c_str());
        initErr = true;
        return;
    }

    // 注册为 NIXL backend client (workload_type=3: offload)
    int gpu_id = 0;
    if (!client_.register_client(&gpu_id, 1, 3)) {
        MMA_LOG_ERROR("failed to register with Daemon");
        client_.disconnect();
        initErr = true;
        return;
    }

    connected_ = true;
    MMA_LOG_INFO("connected to Daemon at %s", socket_path.c_str());
}

nixlMmaEngine::~nixlMmaEngine() {
    if (connected_) {
        client_.disconnect();
    }
}

// ============================================================
// Memory Registration
// ============================================================

nixl_status_t nixlMmaEngine::registerMem(const nixlBlobDesc& mem,
                                          const nixl_mem_t& nixl_mem,
                                          nixlBackendMD*& out) {
    MMA_LOG_INFO("registerMem: addr=%p, len=%zu, devId=%lu, mem_type=%d, metaInfo='%s'",
                 (void*)mem.addr, mem.len, (unsigned long)mem.devId, (int)nixl_mem,
                 std::string(mem.metaInfo).c_str());

    auto* md = new nixlMmaBackendMD(true);
    md->ptr = reinterpret_cast<void*>(mem.addr);
    md->size = mem.len;
    md->mem_type = nixl_mem;

    if (nixl_mem == VRAM_SEG) {
        // GPU memory: get IPC handle
        md->gpu_id = static_cast<int>(mem.devId);
        cudaError_t err = cudaIpcGetMemHandle(&md->ipc_handle, md->ptr);
        if (err != cudaSuccess) {
            MMA_LOG_ERROR("cudaIpcGetMemHandle failed: %s", cudaGetErrorString(err));
            delete md;
            return NIXL_ERR_BACKEND;
        }
    } else if (nixl_mem == DRAM_SEG) {
        // Host memory: determine shm_offset
        md->gpu_id = -1;

        // 优先从 metaInfo 读取 shm_offset（跨进程 mmap 地址不同，无法靠地址比较）
        std::string meta(mem.metaInfo);
        if (meta.find("shm_offset=") == 0) {
            md->shm_offset = std::stoull(meta.substr(11));
            MMA_LOG_INFO("registerMem DRAM: using shm_offset=%zu from metaInfo", md->shm_offset);
        } else {
            // fallback: 尝试地址比较（同进程场景）
            void* pool = client_.get_shm_pool();
            size_t pool_size = client_.get_shm_pool_size();

            if (pool && md->ptr >= pool &&
                static_cast<char*>(md->ptr) + md->size <=
                    static_cast<char*>(pool) + pool_size) {
                md->shm_offset = static_cast<char*>(md->ptr) - static_cast<char*>(pool);
            } else {
                md->shm_offset = 0;
                MMA_LOG_WARN("host memory not in shared pool and no shm_offset in metaInfo");
                delete md;
                return NIXL_ERR_BACKEND;
            }
        }
    } else {
        MMA_LOG_ERROR("unsupported mem_type=%d", (int)nixl_mem);
        delete md;
        return NIXL_ERR_NOT_SUPPORTED;
    }

    out = md;
    MMA_LOG_INFO("registerMem: SUCCESS, out=%p", (void*)out);
    return NIXL_SUCCESS;
}

nixl_status_t nixlMmaEngine::deregisterMem(nixlBackendMD* meta) {
    delete meta;
    return NIXL_SUCCESS;
}

// ============================================================
// Transfer Operations
// ============================================================

nixl_status_t nixlMmaEngine::prepXfer(const nixl_xfer_op_t& operation,
                                       const nixl_meta_dlist_t& local,
                                       const nixl_meta_dlist_t& remote,
                                       const std::string& remote_agent,
                                       nixlBackendReqH*& handle,
                                       const nixl_opt_b_args_t* opt_args) const {
    auto* req = new nixlMmaBackendReqH();
    handle = req;
    return NIXL_SUCCESS;
}

nixl_status_t nixlMmaEngine::postXfer(const nixl_xfer_op_t& operation,
                                       const nixl_meta_dlist_t& local,
                                       const nixl_meta_dlist_t& remote,
                                       const std::string& remote_agent,
                                       nixlBackendReqH*& handle,
                                       const nixl_opt_b_args_t* opt_args) const {
    if (!connected_) return NIXL_ERR_BACKEND;

    nixlMmaBackendReqH* req = nullptr;
    if (handle) {
        req = static_cast<nixlMmaBackendReqH*>(handle);
    } else {
        req = new nixlMmaBackendReqH();
        handle = req;
    }

    const nixl_meta_dlist_t& dram_list = (operation == NIXL_WRITE) ? local : remote;
    const nixl_meta_dlist_t& vram_list = (operation == NIXL_WRITE) ? remote : local;

    if (dram_list.descCount() == 0 || vram_list.descCount() == 0) {
        return NIXL_ERR_INVALID_PARAM;
    }

    const auto& dram_desc = dram_list[0];
    const auto& vram_desc = vram_list[0];

    auto* dram_md = static_cast<nixlMmaBackendMD*>(dram_desc.metadataP);
    auto* vram_md = static_cast<nixlMmaBackendMD*>(vram_desc.metadataP);

    if (!dram_md || !vram_md) return NIXL_ERR_INVALID_PARAM;

    size_t size = dram_desc.len;
    bool is_h2d = (operation == NIXL_WRITE);

    // 提交异步传输
    std::lock_guard<std::mutex> lock(client_mutex_);
    uint64_t req_id = client_.submit_with_handle(
        vram_md->ipc_handle,
        dram_md->shm_offset,
        size,
        vram_md->gpu_id,
        is_h2d,
        true  // async=true
    );

    if (req_id == 0) {
        return NIXL_ERR_BACKEND;
    }

    req->request_id = req_id;
    return NIXL_IN_PROG;
}

nixl_status_t nixlMmaEngine::checkXfer(nixlBackendReqH* handle) const {
    if (!handle) return NIXL_ERR_INVALID_PARAM;

    auto* req = static_cast<nixlMmaBackendReqH*>(handle);

    if (req->completed) {
        return req->success ? NIXL_SUCCESS : NIXL_ERR_BACKEND;
    }

    // 非阻塞 poll
    {
        std::lock_guard<std::mutex> lock(client_mutex_);
        client_.poll_completions();
    }

    if (client_.is_complete(req->request_id)) {
        req->completed = true;
        req->success = true;
        return NIXL_SUCCESS;
    }

    return NIXL_IN_PROG;
}

nixl_status_t nixlMmaEngine::releaseReqH(nixlBackendReqH* handle) const {
    delete handle;
    return NIXL_SUCCESS;
}
