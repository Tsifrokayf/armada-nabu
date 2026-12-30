/*
 * VkLayer_armada_nabu_gs_opt — Adreno 640 (SM8150 / Xiaomi Pad 5) Gamescope
 * Rotated Composite Coalescing Layer
 *
 * Problem:
 *   Xiaomi Pad 5's DSI-1 panel is natively portrait (1600x2560) and rotated
 *   90 degrees into landscape (2560x1600) by Gamescope's compute compositor
 *   (cs_composite_blit). Because Adreno 640 (A6xx) does not support UBWC
 *   storage-image writes (supports_uav_ubwc=false), Gamescope allocates its
 *   1600x2560 scanout output as LINEAR (modifier=0, pitch=6400 bytes).
 *   Gamescope's default LocalSize(8, 8, 1) iterates logical X across adjacent
 *   lanes; after 90-degree rotation, adjacent lanes write vertically across a
 *   6400-byte stride (4 bytes per 64-byte DRAM cacheline), burning ~4.4-5.4 ms
 *   per frame (and ~11.3 ms with color management).
 *
 * Fix:
 *   Exclusively for the /usr/bin/gamescope process (verified via /proc/self/exe),
 *   for compute shaders matching Gamescope's rotated blit invariants
 *   (rotateOutputCoord, LocalSize 8x8x1, zero Workgroup/Barrier/Subgroup ops):
 *     1. Rewrites LocalSize 8x8x1 -> 32x4x1 (128 threads = 1 full A640 wave)
 *        and swaps (gid.x, gid.y) -> (gid.y, gid.x) in coord construction so
 *        32 adjacent lanes write 32 contiguous horizontal pixels (128 bytes).
 *     2. Remaps vkCmdDispatch(gx, gy, gz) -> ((gy + 3) / 4, gx * 2, gz).
 *   Measured on Adreno 640 @ 692 MHz: 4.42 ms/frame -> 0.95 ms/frame (4.65x faster).
 */

#define _GNU_SOURCE
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Minimal self-contained Vulkan ABI types (64-bit Linux / LP64) */
typedef int32_t  VkResult;
typedef uint32_t VkFlags;
typedef uint32_t VkStructureType;
typedef void    *VkInstance;
typedef void    *VkPhysicalDevice;
typedef void    *VkDevice;
typedef void    *VkCommandBuffer;
typedef uint64_t VkShaderModule;
typedef uint64_t VkPipelineCache;
typedef uint64_t VkPipelineLayout;
typedef uint64_t VkPipeline;
typedef void (*PFN_vkVoidFunction)(void);

#define VK_SUCCESS 0
#define VK_PIPELINE_BIND_POINT_COMPUTE 1
#define VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO 47
#define VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO   48
#define VK_LAYER_LINK_INFO 0
#define LAYER_NEGOTIATE_INTERFACE_STRUCT 1

typedef PFN_vkVoidFunction (*PFN_vkGetInstanceProcAddr)(VkInstance, const char *);
typedef PFN_vkVoidFunction (*PFN_vkGetDeviceProcAddr)(VkDevice, const char *);

typedef struct VkBaseInStructure {
    VkStructureType sType;
    const struct VkBaseInStructure *pNext;
} VkBaseInStructure;

typedef struct VkLayerInstanceLink {
    struct VkLayerInstanceLink *pNext;
    PFN_vkGetInstanceProcAddr pfnNextGetInstanceProcAddr;
    PFN_vkGetInstanceProcAddr pfnNextGetPhysicalDeviceProcAddr;
} VkLayerInstanceLink;

typedef struct VkLayerInstanceCreateInfo {
    VkStructureType sType;
    const void *pNext;
    uint32_t function;
    union {
        VkLayerInstanceLink *pLayerInfo;
        void *pfnSetInstanceLoaderData;
    } u;
} VkLayerInstanceCreateInfo;

typedef struct VkLayerDeviceLink {
    struct VkLayerDeviceLink *pNext;
    PFN_vkGetInstanceProcAddr pfnNextGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr   pfnNextGetDeviceProcAddr;
} VkLayerDeviceLink;

typedef struct VkLayerDeviceCreateInfo {
    VkStructureType sType;
    const void *pNext;
    uint32_t function;
    union {
        VkLayerDeviceLink *pLayerInfo;
        void *pfnSetDeviceLoaderData;
    } u;
} VkLayerDeviceCreateInfo;

typedef struct VkNegotiateLayerInterface {
    uint32_t sType;
    void *pNext;
    uint32_t loaderLayerInterfaceVersion;
    PFN_vkGetInstanceProcAddr pfnGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr   pfnGetDeviceProcAddr;
    PFN_vkGetInstanceProcAddr pfnGetPhysicalDeviceProcAddr;
} VkNegotiateLayerInterface;

typedef struct VkShaderModuleCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkFlags flags;
    size_t codeSize;
    const uint32_t *pCode;
} VkShaderModuleCreateInfo;

typedef struct VkPipelineShaderStageCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkFlags flags;
    uint32_t stage;
    VkShaderModule module;
    const char *pName;
    const void *pSpecializationInfo;
} VkPipelineShaderStageCreateInfo;

typedef struct VkComputePipelineCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkFlags flags;
    VkPipelineShaderStageCreateInfo stage;
    VkPipelineLayout layout;
    VkPipeline basePipelineHandle;
    int32_t basePipelineIndex;
} VkComputePipelineCreateInfo;

typedef VkResult (*PFN_vkCreateInstance)(const void *, const void *, VkInstance *);
typedef void     (*PFN_vkDestroyInstance)(VkInstance, const void *);
typedef VkResult (*PFN_vkCreateDevice)(VkPhysicalDevice, const void *, const void *, VkDevice *);
typedef void     (*PFN_vkDestroyDevice)(VkDevice, const void *);
typedef VkResult (*PFN_vkCreateShaderModule)(VkDevice, const VkShaderModuleCreateInfo *, const void *, VkShaderModule *);
typedef void     (*PFN_vkDestroyShaderModule)(VkDevice, VkShaderModule, const void *);
typedef VkResult (*PFN_vkCreateComputePipelines)(VkDevice, VkPipelineCache, uint32_t, const VkComputePipelineCreateInfo *, const void *, VkPipeline *);
typedef void     (*PFN_vkDestroyPipeline)(VkDevice, VkPipeline, const void *);
typedef VkResult (*PFN_vkBeginCommandBuffer)(VkCommandBuffer, const void *);
typedef VkResult (*PFN_vkResetCommandBuffer)(VkCommandBuffer, VkFlags);
typedef void     (*PFN_vkFreeCommandBuffers)(VkDevice, uint64_t, uint32_t, const VkCommandBuffer *);
typedef void     (*PFN_vkCmdBindPipeline)(VkCommandBuffer, uint32_t, VkPipeline);
typedef void     (*PFN_vkCmdDispatch)(VkCommandBuffer, uint32_t, uint32_t, uint32_t);

/* Process gate: activate ONLY inside /usr/bin/gamescope */
static bool is_gamescope_process(void) {
    static int cached = -1;
    if (cached != -1) return cached == 1;
    char buf[512];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) {
        cached = 0;
        return false;
    }
    buf[n] = '\0';
    const char *base = strrchr(buf, '/');
    base = base ? base + 1 : buf;
    cached = (strcmp(base, "gamescope") == 0) ? 1 : 0;
    return cached == 1;
}

static inline void *dispatch_key(void *obj) {
    return *(void **)obj;
}

/* Instance table */
#define MAX_INSTANCES 8
typedef struct {
    void *key;
    VkInstance instance;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkDestroyInstance     destroy_instance;
} InstEntry;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static InstEntry g_insts[MAX_INSTANCES];

/* Device table */
#define MAX_DEVICES 8
#define MAX_HANDLES 8192
#define MAX_CMDS    512

typedef struct {
    void *key;
    PFN_vkGetDeviceProcAddr      gdpa;
    PFN_vkDestroyDevice          destroy_device;
    PFN_vkCreateShaderModule     create_shader;
    PFN_vkDestroyShaderModule    destroy_shader;
    PFN_vkCreateComputePipelines create_compute;
    PFN_vkDestroyPipeline        destroy_pipeline;
    PFN_vkBeginCommandBuffer     begin_cmd;
    PFN_vkResetCommandBuffer     reset_cmd;
    PFN_vkFreeCommandBuffers     free_cmds;
    PFN_vkCmdBindPipeline        cmd_bind;
    PFN_vkCmdDispatch            cmd_dispatch;

    VkShaderModule patched_mods[MAX_HANDLES];
    size_t         patched_mod_cnt;
    VkPipeline     patched_pipes[MAX_HANDLES];
    size_t         patched_pipe_cnt;

    VkCommandBuffer cmd_keys[MAX_CMDS];
    bool            cmd_patched[MAX_CMDS];
    size_t          cmd_cnt;
} DevEntry;

static DevEntry g_devs[MAX_DEVICES];

static InstEntry *find_inst(void *key) {
    for (int i = 0; i < MAX_INSTANCES; i++)
        if (g_insts[i].key == key) return &g_insts[i];
    return NULL;
}

static DevEntry *find_dev(void *key) {
    for (int i = 0; i < MAX_DEVICES; i++)
        if (g_devs[i].key == key) return &g_devs[i];
    return NULL;
}

static bool handle_set_has(const uint64_t *arr, size_t cnt, uint64_t v) {
    for (size_t i = 0; i < cnt; i++)
        if (arr[i] == v) return true;
    return false;
}

static void handle_set_add(uint64_t *arr, size_t *cnt, uint64_t v) {
    if (!v || handle_set_has(arr, *cnt, v)) return;
    if (*cnt < MAX_HANDLES) arr[(*cnt)++] = v;
}

static void handle_set_del(uint64_t *arr, size_t *cnt, uint64_t v) {
    for (size_t i = 0; i < *cnt; i++) {
        if (arr[i] == v) {
            arr[i] = arr[--(*cnt)];
            return;
        }
    }
}

static void cmd_set_state(DevEntry *d, VkCommandBuffer cmd, bool val) {
    for (size_t i = 0; i < d->cmd_cnt; i++) {
        if (d->cmd_keys[i] == cmd) {
            d->cmd_patched[i] = val;
            return;
        }
    }
    if (d->cmd_cnt < MAX_CMDS) {
        d->cmd_keys[d->cmd_cnt] = cmd;
        d->cmd_patched[d->cmd_cnt] = val;
        d->cmd_cnt++;
    }
}

static bool cmd_get_state(const DevEntry *d, VkCommandBuffer cmd) {
    for (size_t i = 0; i < d->cmd_cnt; i++)
        if (d->cmd_keys[i] == cmd) return d->cmd_patched[i];
    return false;
}

static void cmd_del_state(DevEntry *d, VkCommandBuffer cmd) {
    for (size_t i = 0; i < d->cmd_cnt; i++) {
        if (d->cmd_keys[i] == cmd) {
            d->cmd_keys[i] = d->cmd_keys[d->cmd_cnt - 1];
            d->cmd_patched[i] = d->cmd_patched[d->cmd_cnt - 1];
            d->cmd_cnt--;
            return;
        }
    }
}

/*
 * In-place SPIR-V patcher for Gamescope's rotated 8x8x1 composite blit shaders.
 * Returns a newly malloc'd patched SPIR-V buffer on match, or NULL if untouched.
 */
static uint32_t *try_patch_spirv(const uint32_t *code, size_t nwords) {
    if (!code || nwords < 16 || code[0] != 0x07230203u) return NULL;

    bool has_rotate = false;
    bool has_wg_or_sub = false;
    size_t local_sz_idx = 0;
    uint32_t uint_type_id = 0;
    uint32_t id_c0 = 0, id_c1 = 0, id_c4 = 0, id_c32 = 0;
    uint32_t gid_var_id = 0;
    uint32_t wg_size_id = 0;
    size_t wg_comp_idx = 0;

    /* Pass 1: verify all safety invariants and gather IDs */
    size_t i = 5;
    while (i < nwords) {
        uint32_t op = code[i] & 0xFFFFu;
        uint32_t wc = code[i] >> 16;
        if (wc == 0 || i + wc > nwords) return NULL;

        if (op == 16 && wc == 6 && code[i + 2] == 17) {
            /* OpExecutionMode %entry LocalSize X Y Z */
            if (code[i + 3] == 8 && code[i + 4] == 8 && code[i + 5] == 1)
                local_sz_idx = i;
        } else if (op == 5 && wc >= 3) {
            /* OpName: look for rotateOutputCoord */
            const char *name = (const char *)&code[i + 2];
            size_t max_len = (size_t)(wc - 2) * 4;
            if (memmem(name, max_len, "rotateOutputCoord", 17) != NULL)
                has_rotate = true;
        } else if (op == 71 && wc >= 4 && code[i + 2] == 11) {
            /* OpDecorate %id BuiltIn <kind> */
            if (code[i + 3] == 28) gid_var_id = code[i + 1];
            else if (code[i + 3] == 25) wg_size_id = code[i + 1];
        } else if (op == 21 && wc == 4 && code[i + 2] == 32 && code[i + 3] == 0) {
            /* OpTypeInt %id 32 0 (uint) */
            uint_type_id = code[i + 1];
        } else if (op == 43 && wc == 4 && uint_type_id && code[i + 1] == uint_type_id) {
            /* OpConstant %uint %id <val> */
            uint32_t val = code[i + 3];
            if (val == 0) id_c0 = code[i + 2];
            else if (val == 1) id_c1 = code[i + 2];
            else if (val == 4) id_c4 = code[i + 2];
            else if (val == 32) id_c32 = code[i + 2];
        } else if (op == 44 && wc == 6 && wg_size_id && code[i + 2] == wg_size_id) {
            wg_comp_idx = i;
        } else if (op == 59 && wc >= 4 && code[i + 3] == 4) {
            /* OpVariable Workgroup storage class */
            has_wg_or_sub = true;
        } else if (op == 224 || op == 225 || (op >= 333 && op <= 363)) {
            /* ControlBarrier / MemoryBarrier / Subgroup ops */
            has_wg_or_sub = true;
        }
        i += wc;
    }

    if (!has_rotate || has_wg_or_sub || !local_sz_idx || !gid_var_id) return NULL;
    if (!id_c0 || !id_c1 || !id_c4 || !id_c32) return NULL;

    /* Pass 2: locate OpAccessChain(gid, 0/1) -> OpLoad -> OpCompositeConstruct */
    uint32_t ac0 = 0, ac1 = 0, ld0 = 0, ld1 = 0;
    size_t comp_idx = 0;
    i = 5;
    while (i < nwords) {
        uint32_t op = code[i] & 0xFFFFu;
        uint32_t wc = code[i] >> 16;
        if (op == 65 && wc == 5 && code[i + 3] == gid_var_id) {
            if (code[i + 4] == id_c0) ac0 = code[i + 2];
            else if (code[i + 4] == id_c1) ac1 = code[i + 2];
        } else if (op == 61 && wc >= 4) {
            if (ac0 && code[i + 3] == ac0) ld0 = code[i + 2];
            else if (ac1 && code[i + 3] == ac1) ld1 = code[i + 2];
        } else if (op == 80 && wc == 5 && ld0 && ld1 &&
                   code[i + 3] == ld0 && code[i + 4] == ld1) {
            comp_idx = i;
            break;
        }
        i += wc;
    }

    if (!comp_idx) return NULL;

    uint32_t *out = (uint32_t *)malloc(nwords * sizeof(uint32_t));
    if (!out) return NULL;
    memcpy(out, code, nwords * sizeof(uint32_t));

    /* Rewrite LocalSize (8,8,1) -> (32,4,1) */
    out[local_sz_idx + 3] = 32;
    out[local_sz_idx + 4] = 4;
    out[local_sz_idx + 5] = 1;
    if (wg_comp_idx) {
        out[wg_comp_idx + 3] = id_c32;
        out[wg_comp_idx + 4] = id_c4;
        out[wg_comp_idx + 5] = id_c1;
    }
    /* Transpose coord: (gid.x, gid.y) -> (gid.y, gid.x) */
    out[comp_idx + 3] = ld1;
    out[comp_idx + 4] = ld0;
    return out;
}

/* Intercepted Device Functions */
static VkResult layer_CreateShaderModule(
    VkDevice device, const VkShaderModuleCreateInfo *pCreateInfo,
    const void *pAllocator, VkShaderModule *pShaderModule)
{
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(device));
    PFN_vkCreateShaderModule next = d ? d->create_shader : NULL;
    pthread_mutex_unlock(&g_lock);
    if (!next) return -1;

    uint32_t *patched = NULL;
    if (is_gamescope_process() && pCreateInfo && pCreateInfo->pCode && (pCreateInfo->codeSize % 4 == 0)) {
        patched = try_patch_spirv(pCreateInfo->pCode, pCreateInfo->codeSize / 4);
    }

    VkResult res;
    if (patched) {
        VkShaderModuleCreateInfo mod_ci = *pCreateInfo;
        mod_ci.pCode = patched;
        res = next(device, &mod_ci, pAllocator, pShaderModule);
        free(patched);
        if (res == VK_SUCCESS && pShaderModule) {
            pthread_mutex_lock(&g_lock);
            d = find_dev(dispatch_key(device));
            if (d) handle_set_add(d->patched_mods, &d->patched_mod_cnt, *pShaderModule);
            pthread_mutex_unlock(&g_lock);
            fprintf(stderr, "[nabu-gs-opt] Patched rotated composite shader -> LocalSize(32,4,1) coalesced (%zu B)\n",
                    pCreateInfo->codeSize);
        }
    } else {
        res = next(device, pCreateInfo, pAllocator, pShaderModule);
    }
    return res;
}

static void layer_DestroyShaderModule(VkDevice device, VkShaderModule module, const void *pAllocator) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(device));
    PFN_vkDestroyShaderModule next = d ? d->destroy_shader : NULL;
    if (d) handle_set_del(d->patched_mods, &d->patched_mod_cnt, module);
    pthread_mutex_unlock(&g_lock);
    if (next) next(device, module, pAllocator);
}

static VkResult layer_CreateComputePipelines(
    VkDevice device, VkPipelineCache cache, uint32_t count,
    const VkComputePipelineCreateInfo *pCreateInfos, const void *pAllocator,
    VkPipeline *pPipelines)
{
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(device));
    PFN_vkCreateComputePipelines next = d ? d->create_compute : NULL;
    pthread_mutex_unlock(&g_lock);
    if (!next) return -1;

    VkResult res = next(device, cache, count, pCreateInfos, pAllocator, pPipelines);
    if (res == VK_SUCCESS && pCreateInfos && pPipelines) {
        pthread_mutex_lock(&g_lock);
        d = find_dev(dispatch_key(device));
        if (d) {
            for (uint32_t i = 0; i < count; i++) {
                if (handle_set_has(d->patched_mods, d->patched_mod_cnt, pCreateInfos[i].stage.module)) {
                    handle_set_add(d->patched_pipes, &d->patched_pipe_cnt, pPipelines[i]);
                }
            }
        }
        pthread_mutex_unlock(&g_lock);
    }
    return res;
}

static void layer_DestroyPipeline(VkDevice device, VkPipeline pipeline, const void *pAllocator) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(device));
    PFN_vkDestroyPipeline next = d ? d->destroy_pipeline : NULL;
    if (d) handle_set_del(d->patched_pipes, &d->patched_pipe_cnt, pipeline);
    pthread_mutex_unlock(&g_lock);
    if (next) next(device, pipeline, pAllocator);
}

static VkResult layer_BeginCommandBuffer(VkCommandBuffer cmd, const void *pBeginInfo) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(cmd));
    PFN_vkBeginCommandBuffer next = d ? d->begin_cmd : NULL;
    if (d) cmd_set_state(d, cmd, false);
    pthread_mutex_unlock(&g_lock);
    return next ? next(cmd, pBeginInfo) : -1;
}

static VkResult layer_ResetCommandBuffer(VkCommandBuffer cmd, VkFlags flags) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(cmd));
    PFN_vkResetCommandBuffer next = d ? d->reset_cmd : NULL;
    if (d) cmd_set_state(d, cmd, false);
    pthread_mutex_unlock(&g_lock);
    return next ? next(cmd, flags) : -1;
}

static void layer_FreeCommandBuffers(VkDevice device, uint64_t pool, uint32_t count, const VkCommandBuffer *pCmds) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(device));
    PFN_vkFreeCommandBuffers next = d ? d->free_cmds : NULL;
    if (d && pCmds) {
        for (uint32_t i = 0; i < count; i++) cmd_del_state(d, pCmds[i]);
    }
    pthread_mutex_unlock(&g_lock);
    if (next) next(device, pool, count, pCmds);
}

static void layer_CmdBindPipeline(VkCommandBuffer cmd, uint32_t bindPoint, VkPipeline pipeline) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(cmd));
    PFN_vkCmdBindPipeline next = d ? d->cmd_bind : NULL;
    if (d && bindPoint == VK_PIPELINE_BIND_POINT_COMPUTE) {
        bool is_p = handle_set_has(d->patched_pipes, d->patched_pipe_cnt, pipeline);
        cmd_set_state(d, cmd, is_p);
    }
    pthread_mutex_unlock(&g_lock);
    if (next) next(cmd, bindPoint, pipeline);
}

static void layer_CmdDispatch(VkCommandBuffer cmd, uint32_t gx, uint32_t gy, uint32_t gz) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(cmd));
    PFN_vkCmdDispatch next = d ? d->cmd_dispatch : NULL;
    bool is_p = d ? cmd_get_state(d, cmd) : false;
    pthread_mutex_unlock(&g_lock);
    if (!next) return;

    if (is_p) {
        /* Original covered (gx*8, gy*8). Transposed (32,4,1) covers (newY*4, newX*32). */
        uint32_t new_gx = (gy + 3u) / 4u;
        uint32_t new_gy = gx * 2u;
        next(cmd, new_gx, new_gy, gz);
    } else {
        next(cmd, gx, gy, gz);
    }
}

static void layer_DestroyDevice(VkDevice device, const void *pAllocator) {
    void *key = dispatch_key(device);
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(key);
    PFN_vkDestroyDevice next = d ? d->destroy_device : NULL;
    if (d) memset(d, 0, sizeof(*d));
    pthread_mutex_unlock(&g_lock);
    if (next) next(device, pAllocator);
}

static VkResult layer_CreateDevice(
    VkPhysicalDevice physDev, const void *pCreateInfo,
    const void *pAllocator, VkDevice *pDevice)
{
    VkLayerDeviceCreateInfo *chain = (VkLayerDeviceCreateInfo *)((const VkBaseInStructure *)pCreateInfo)->pNext;
    while (chain && !(chain->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO &&
                      chain->function == VK_LAYER_LINK_INFO)) {
        chain = (VkLayerDeviceCreateInfo *)chain->pNext;
    }
    if (!chain || !chain->u.pLayerInfo) return -1;

    PFN_vkGetInstanceProcAddr gipa = chain->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr   gdpa = chain->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    chain->u.pLayerInfo = chain->u.pLayerInfo->pNext;

    pthread_mutex_lock(&g_lock);
    InstEntry *ie = find_inst(dispatch_key(physDev));
    VkInstance inst_handle = ie ? ie->instance : NULL;
    pthread_mutex_unlock(&g_lock);

    PFN_vkCreateDevice next_create = (PFN_vkCreateDevice)gipa(inst_handle, "vkCreateDevice");
    if (!next_create) next_create = (PFN_vkCreateDevice)gipa(NULL, "vkCreateDevice");
    if (!next_create) return -1;

    VkResult res = next_create(physDev, pCreateInfo, pAllocator, pDevice);
    if (res != VK_SUCCESS) return res;

    pthread_mutex_lock(&g_lock);
    DevEntry *slot = NULL;
    for (int i = 0; i < MAX_DEVICES; i++) {
        if (!g_devs[i].key) { slot = &g_devs[i]; break; }
    }
    if (slot) {
        memset(slot, 0, sizeof(*slot));
        slot->key              = dispatch_key(*pDevice);
        slot->gdpa             = gdpa;
        slot->destroy_device   = (PFN_vkDestroyDevice)gdpa(*pDevice, "vkDestroyDevice");
        slot->create_shader    = (PFN_vkCreateShaderModule)gdpa(*pDevice, "vkCreateShaderModule");
        slot->destroy_shader   = (PFN_vkDestroyShaderModule)gdpa(*pDevice, "vkDestroyShaderModule");
        slot->create_compute   = (PFN_vkCreateComputePipelines)gdpa(*pDevice, "vkCreateComputePipelines");
        slot->destroy_pipeline = (PFN_vkDestroyPipeline)gdpa(*pDevice, "vkDestroyPipeline");
        slot->begin_cmd        = (PFN_vkBeginCommandBuffer)gdpa(*pDevice, "vkBeginCommandBuffer");
        slot->reset_cmd        = (PFN_vkResetCommandBuffer)gdpa(*pDevice, "vkResetCommandBuffer");
        slot->free_cmds        = (PFN_vkFreeCommandBuffers)gdpa(*pDevice, "vkFreeCommandBuffers");
        slot->cmd_bind         = (PFN_vkCmdBindPipeline)gdpa(*pDevice, "vkCmdBindPipeline");
        slot->cmd_dispatch     = (PFN_vkCmdDispatch)gdpa(*pDevice, "vkCmdDispatch");
    }
    pthread_mutex_unlock(&g_lock);
    return res;
}

static VkResult layer_CreateInstance(const void *pCreateInfo, const void *pAllocator, VkInstance *pInstance) {
    VkLayerInstanceCreateInfo *chain = (VkLayerInstanceCreateInfo *)((const VkBaseInStructure *)pCreateInfo)->pNext;
    while (chain && !(chain->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO &&
                      chain->function == VK_LAYER_LINK_INFO)) {
        chain = (VkLayerInstanceCreateInfo *)chain->pNext;
    }
    if (!chain || !chain->u.pLayerInfo) return -1;

    PFN_vkGetInstanceProcAddr gipa = chain->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    chain->u.pLayerInfo = chain->u.pLayerInfo->pNext;

    PFN_vkCreateInstance next_create = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    if (!next_create) return -1;

    VkResult res = next_create(pCreateInfo, pAllocator, pInstance);
    if (res != VK_SUCCESS) return res;

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_INSTANCES; i++) {
        if (!g_insts[i].key) {
            g_insts[i].key = dispatch_key(*pInstance);
            g_insts[i].instance = *pInstance;
            g_insts[i].gipa = gipa;
            g_insts[i].destroy_instance = (PFN_vkDestroyInstance)gipa(*pInstance, "vkDestroyInstance");
            break;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return res;
}

static void layer_DestroyInstance(VkInstance instance, const void *pAllocator) {
    void *key = dispatch_key(instance);
    pthread_mutex_lock(&g_lock);
    InstEntry *e = find_inst(key);
    PFN_vkDestroyInstance next = e ? e->destroy_instance : NULL;
    if (e) memset(e, 0, sizeof(*e));
    pthread_mutex_unlock(&g_lock);
    if (next) next(instance, pAllocator);
}

__attribute__((visibility("default")))
PFN_vkVoidFunction nabu_gs_GetDeviceProcAddr(VkDevice device, const char *pName) {
    if (!pName) return NULL;
    if (strcmp(pName, "vkGetDeviceProcAddr") == 0)     return (PFN_vkVoidFunction)nabu_gs_GetDeviceProcAddr;
    if (strcmp(pName, "vkDestroyDevice") == 0)         return (PFN_vkVoidFunction)layer_DestroyDevice;
    if (is_gamescope_process()) {
        if (strcmp(pName, "vkCreateShaderModule") == 0)    return (PFN_vkVoidFunction)layer_CreateShaderModule;
        if (strcmp(pName, "vkDestroyShaderModule") == 0)   return (PFN_vkVoidFunction)layer_DestroyShaderModule;
        if (strcmp(pName, "vkCreateComputePipelines") == 0)return (PFN_vkVoidFunction)layer_CreateComputePipelines;
        if (strcmp(pName, "vkDestroyPipeline") == 0)       return (PFN_vkVoidFunction)layer_DestroyPipeline;
        if (strcmp(pName, "vkBeginCommandBuffer") == 0)    return (PFN_vkVoidFunction)layer_BeginCommandBuffer;
        if (strcmp(pName, "vkResetCommandBuffer") == 0)    return (PFN_vkVoidFunction)layer_ResetCommandBuffer;
        if (strcmp(pName, "vkFreeCommandBuffers") == 0)    return (PFN_vkVoidFunction)layer_FreeCommandBuffers;
        if (strcmp(pName, "vkCmdBindPipeline") == 0)       return (PFN_vkVoidFunction)layer_CmdBindPipeline;
        if (strcmp(pName, "vkCmdDispatch") == 0)           return (PFN_vkVoidFunction)layer_CmdDispatch;
    }

    if (!device) return NULL;
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(device));
    PFN_vkGetDeviceProcAddr gdpa = d ? d->gdpa : NULL;
    pthread_mutex_unlock(&g_lock);
    return gdpa ? gdpa(device, pName) : NULL;
}

__attribute__((visibility("default")))
PFN_vkVoidFunction nabu_gs_GetInstanceProcAddr(VkInstance instance, const char *pName) {
    if (!pName) return NULL;
    if (strcmp(pName, "vkGetInstanceProcAddr") == 0) return (PFN_vkVoidFunction)nabu_gs_GetInstanceProcAddr;
    if (strcmp(pName, "vkCreateInstance") == 0)      return (PFN_vkVoidFunction)layer_CreateInstance;
    if (strcmp(pName, "vkDestroyInstance") == 0)     return (PFN_vkVoidFunction)layer_DestroyInstance;
    if (strcmp(pName, "vkCreateDevice") == 0)        return (PFN_vkVoidFunction)layer_CreateDevice;
    if (strcmp(pName, "vkGetDeviceProcAddr") == 0)   return (PFN_vkVoidFunction)nabu_gs_GetDeviceProcAddr;

    if (!instance) return NULL;
    pthread_mutex_lock(&g_lock);
    InstEntry *e = find_inst(dispatch_key(instance));
    PFN_vkGetInstanceProcAddr gipa = e ? e->gipa : NULL;
    pthread_mutex_unlock(&g_lock);
    return gipa ? gipa(instance, pName) : NULL;
}

__attribute__((visibility("default")))
VkResult vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *pVersionStruct) {
    if (!pVersionStruct || pVersionStruct->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT) return -1;
    if (pVersionStruct->loaderLayerInterfaceVersion > 2)
        pVersionStruct->loaderLayerInterfaceVersion = 2;
    pVersionStruct->pfnGetInstanceProcAddr       = nabu_gs_GetInstanceProcAddr;
    pVersionStruct->pfnGetDeviceProcAddr         = nabu_gs_GetDeviceProcAddr;
    pVersionStruct->pfnGetPhysicalDeviceProcAddr = NULL;
    return VK_SUCCESS;
}
