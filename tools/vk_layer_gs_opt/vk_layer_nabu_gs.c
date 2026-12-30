/*
 * VkLayer_armada_nabu_gs_opt — Adreno 640 (SM8150 / Xiaomi Pad 5) Gamescope
 * Rotated Composite Coalescing + SDR True-sRGB Fast Path Layer
 *
 * Problem on Xiaomi Pad 5 (SM8150 / Adreno 640 / 1600x2560 portrait IPS LCD):
 *   1. Adreno 640 (A6xx) lacks supports_uav_ubwc, so Gamescope's 1600x2560
 *      compute output image is LINEAR (modifier=0, pitch=6400 bytes).
 *      Gamescope's default LocalSize(8,8,1) rotated 90 degrees writes adjacent
 *      lanes vertically across a 6400-byte stride (4 B per 64 B DRAM line).
 *   2. With Gamescope's default color management active on this SDR LCD,
 *      cs_composite_blit runs 4x textureGather software bilinear + 1D shaper +
 *      17x17x17 3D-LUT tetrahedral lookup per pixel (~11.3 ms/frame total;
 *      67% GPU at 60 FPS!). Disabling color management via X11 atom breaks
 *      gamma (skips linearToSrgb on sRGB-decoded inputs -> double-gamma crush).
 *
 * Fix (exclusively for /usr/bin/gamescope, verified via /proc/self/exe):
 *   For compute shaders matching Gamescope's rotated composite invariants
 *   (rotateOutputCoord, LocalSize 8x8x1 blit OR 16x16x1 RCAS, zero
 *   Workgroup/Barrier/Subgroup ops):
 *     1. Always builds a 32x4x1 coalesced module (128 threads = 1 full A640
 *        wave, 32 contiguous horizontal pixels = 128 B burst) and remaps
 *        vkCmdDispatch:
 *          - 8x8x1   (blit) -> ((gy + 3) / 4, gx * 2, gz)
 *          - 16x16x1 (RCAS) -> ((gy + 1) / 2, gx * 4, gz)
 *     2. Also builds an SDR fast-path variant (used ONLY when specialization
 *        constant SpecId 5 c_output_eotf == 0, i.e. SDR sRGB output) that:
 *          - sets lut3d_enabled = false (skips redundant 1D/3D LUT while
 *            preserving exact hardware sRGB->linear decode, linear alpha
 *            blending, FsrRcasF sharpening, and exact linearToSrgb output!)
 *          - routes default bilinear sampling to hardware textureLod
 *            (sampleRegular) instead of 4x software textureGather.
 *        External HDR outputs (c_output_eotf != 0) automatically use the full
 *        3D-LUT 32x4 module unchanged.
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

typedef struct VkSpecializationMapEntry {
    uint32_t constantID;
    uint32_t offset;
    size_t   size;
} VkSpecializationMapEntry;

typedef struct VkSpecializationInfo {
    uint32_t mapEntryCount;
    const VkSpecializationMapEntry *pMapEntries;
    size_t   dataSize;
    const void *pData;
} VkSpecializationInfo;

typedef struct VkPipelineShaderStageCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkFlags flags;
    uint32_t stage;
    VkShaderModule module;
    const char *pName;
    const VkSpecializationInfo *pSpecializationInfo;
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

static bool keep_3dlut_requested(void) {
    const char *e = getenv("ARMADA_NABU_GS_KEEP_LUT");
    return e && e[0] == '1';
}

static inline void *dispatch_key(void *obj) {
    return *(void **)obj;
}

#define MAX_INSTANCES 8
typedef struct {
    void *key;
    VkInstance instance;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkDestroyInstance     destroy_instance;
} InstEntry;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static InstEntry g_insts[MAX_INSTANCES];

#define MAX_DEVICES 8
#define MAX_MODS    256
#define MAX_HANDLES 8192
#define MAX_CMDS    512

/* Dispatch transform mode:
 *   0 = unpatched
 *   1 = 8x8x1   -> 32x4x1 (blit: gx'=(gy+3)/4, gy'=gx*2)
 *   2 = 16x16x1 -> 32x4x1 (RCAS: gx'=(gy+1)/2, gy'=gx*4)
 */
#define PATCH_MODE_NONE    0u
#define PATCH_MODE_8X8     1u
#define PATCH_MODE_16X16   2u

typedef struct {
    VkShaderModule base_mod;     /* 32x4 coalesced (with full 3D-LUT for HDR) */
    VkShaderModule fast_sdr_mod; /* 32x4 coalesced + true-sRGB (no 3D-LUT, hw bilinear) */
    uint8_t        mode;         /* PATCH_MODE_8X8 or PATCH_MODE_16X16 */
} ModPair;

typedef struct {
    VkPipeline pipe;
    uint8_t    mode;
} PipeEntry;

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

    ModPair        mods[MAX_MODS];
    size_t         mod_cnt;
    PipeEntry      patched_pipes[MAX_HANDLES];
    size_t         patched_pipe_cnt;

    VkCommandBuffer cmd_keys[MAX_CMDS];
    uint8_t         cmd_mode[MAX_CMDS];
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

static ModPair *find_mod_pair(DevEntry *d, VkShaderModule mod) {
    for (size_t i = 0; i < d->mod_cnt; i++)
        if (d->mods[i].base_mod == mod) return &d->mods[i];
    return NULL;
}

static uint8_t pipe_map_get(const PipeEntry *arr, size_t cnt, VkPipeline p) {
    for (size_t i = 0; i < cnt; i++)
        if (arr[i].pipe == p) return arr[i].mode;
    return PATCH_MODE_NONE;
}

static void pipe_map_set(PipeEntry *arr, size_t *cnt, VkPipeline p, uint8_t mode) {
    if (!p || !mode) return;
    for (size_t i = 0; i < *cnt; i++) {
        if (arr[i].pipe == p) {
            arr[i].mode = mode;
            return;
        }
    }
    if (*cnt < MAX_HANDLES) {
        arr[*cnt].pipe = p;
        arr[*cnt].mode = mode;
        (*cnt)++;
    }
}

static void pipe_map_del(PipeEntry *arr, size_t *cnt, VkPipeline p) {
    for (size_t i = 0; i < *cnt; i++) {
        if (arr[i].pipe == p) {
            arr[i] = arr[--(*cnt)];
            return;
        }
    }
}

static void cmd_set_state(DevEntry *d, VkCommandBuffer cmd, uint8_t mode) {
    for (size_t i = 0; i < d->cmd_cnt; i++) {
        if (d->cmd_keys[i] == cmd) {
            d->cmd_mode[i] = mode;
            return;
        }
    }
    if (d->cmd_cnt < MAX_CMDS) {
        d->cmd_keys[d->cmd_cnt] = cmd;
        d->cmd_mode[d->cmd_cnt] = mode;
        d->cmd_cnt++;
    }
}

static uint8_t cmd_get_state(const DevEntry *d, VkCommandBuffer cmd) {
    for (size_t i = 0; i < d->cmd_cnt; i++)
        if (d->cmd_keys[i] == cmd) return d->cmd_mode[i];
    return PATCH_MODE_NONE;
}

static void cmd_del_state(DevEntry *d, VkCommandBuffer cmd) {
    for (size_t i = 0; i < d->cmd_cnt; i++) {
        if (d->cmd_keys[i] == cmd) {
            d->cmd_keys[i] = d->cmd_keys[d->cmd_cnt - 1];
            d->cmd_mode[i] = d->cmd_mode[d->cmd_cnt - 1];
            d->cmd_cnt--;
            return;
        }
    }
}

/*
 * In-place SPIR-V patcher for Gamescope's rotated composite shaders:
 *   - 8x8x1   blit shaders (SPV#11-13) -> PATCH_MODE_8X8
 *   - 16x16x1 RCAS shader  (SPV#09)    -> PATCH_MODE_16X16
 *   sdr_fast_color == false: 32x4x1 coalesced layout only (preserves 3D-LUT for HDR)
 *   sdr_fast_color == true : 32x4x1 + lut3d_enabled=false + hardware bilinear (true sRGB)
 */
static uint32_t *try_patch_spirv(const uint32_t *code, size_t nwords, bool sdr_fast_color, uint8_t *out_mode) {
    if (out_mode) *out_mode = PATCH_MODE_NONE;
    if (!code || nwords < 16 || code[0] != 0x07230203u) return NULL;

    bool has_rotate = false;
    bool has_wg_or_sub = false;
    size_t local_sz_idx = 0;
    uint8_t mode = PATCH_MODE_NONE;
    uint32_t bool_type_id = 0, id_false = 0;
    uint32_t uint_type_id = 0;
    uint32_t id_c0 = 0, id_c1 = 0, id_c4 = 0, id_c32 = 0;
    uint32_t gid_var_id = 0, wg_size_id = 0;
    uint32_t lut3d_var_id = 0, sf_fn_id = 0;
    size_t wg_comp_idx = 0;

    /* Pass 1: verify all safety invariants and gather IDs */
    size_t i = 5;
    while (i < nwords) {
        uint32_t op = code[i] & 0xFFFFu;
        uint32_t wc = code[i] >> 16;
        if (wc == 0 || i + wc > nwords) return NULL;

        if (op == 16 && wc == 6 && code[i + 2] == 17) {
            if (code[i + 3] == 8 && code[i + 4] == 8 && code[i + 5] == 1) {
                local_sz_idx = i;
                mode = PATCH_MODE_8X8;
            } else if (code[i + 3] == 16 && code[i + 4] == 16 && code[i + 5] == 1) {
                local_sz_idx = i;
                mode = PATCH_MODE_16X16;
            }
        } else if (op == 5 && wc >= 3) {
            const char *name = (const char *)&code[i + 2];
            size_t max_len = (size_t)(wc - 2) * 4;
            if (memmem(name, max_len, "rotateOutputCoord", 17) != NULL)
                has_rotate = true;
            else if (strncmp(name, "lut3d_enabled", max_len) == 0)
                lut3d_var_id = code[i + 1];
            else if (memmem(name, max_len, "get_layer_shaderfilter", 22) != NULL)
                sf_fn_id = code[i + 1];
        } else if (op == 71 && wc >= 4 && code[i + 2] == 11) {
            if (code[i + 3] == 28) gid_var_id = code[i + 1];
            else if (code[i + 3] == 25) wg_size_id = code[i + 1];
            else if (code[i + 3] == 26 || code[i + 3] == 27 || code[i + 3] == 29)
                has_wg_or_sub = true; /* WorkgroupId / LocalInvocationId / LocalInvocationIndex */
        } else if (op == 20 && wc == 2) {
            bool_type_id = code[i + 1];
        } else if (op == 42 && wc == 3 && bool_type_id && code[i + 1] == bool_type_id) {
            id_false = code[i + 2];
        } else if (op == 21 && wc == 4 && code[i + 2] == 32 && code[i + 3] == 0) {
            uint_type_id = code[i + 1];
        } else if (op == 43 && wc == 4 && uint_type_id && code[i + 1] == uint_type_id) {
            uint32_t val = code[i + 3];
            if (val == 0) id_c0 = code[i + 2];
            else if (val == 1) id_c1 = code[i + 2];
            else if (val == 4) id_c4 = code[i + 2];
            else if (val == 32) id_c32 = code[i + 2];
        } else if (op == 44 && wc == 6 && wg_size_id && code[i + 2] == wg_size_id) {
            wg_comp_idx = i;
        } else if (op == 59 && wc >= 4 && code[i + 3] == 4) {
            has_wg_or_sub = true;
        } else if (op == 224 || op == 225 || (op >= 333 && op <= 363)) {
            has_wg_or_sub = true;
        }
        i += wc;
    }

    if (!has_rotate || has_wg_or_sub || !local_sz_idx || !mode || !gid_var_id) return NULL;
    if (!id_c0 || !id_c1 || !id_c4 || !id_c32) return NULL;

    /* Pass 2: locate coord construction, lut3d_enabled store, and software-bilinear branch */
    uint32_t ac0 = 0, ac1 = 0, ld0 = 0, ld1 = 0;
    uint32_t gid_vec_ld = 0;
    size_t comp_idx = 0;     /* OpCompositeConstruct (8x8 blit pattern) */
    size_t shuf_idx = 0;     /* OpVectorShuffle 0 1  (16x16 RCAS pattern) */
    size_t lut_store_idx = 0;
    size_t bilin_br_idx = 0;
    uint32_t last_sf_call = 0, last_sf_eq = 0;

    i = 5;
    while (i < nwords) {
        uint32_t op = code[i] & 0xFFFFu;
        uint32_t wc = code[i] >> 16;
        if (!comp_idx && !shuf_idx) {
            if (op == 65 && wc == 5 && code[i + 3] == gid_var_id) {
                if (code[i + 4] == id_c0) ac0 = code[i + 2];
                else if (code[i + 4] == id_c1) ac1 = code[i + 2];
            } else if (op == 61 && wc >= 4) {
                if (code[i + 3] == gid_var_id) gid_vec_ld = code[i + 2];
                else if (ac0 && code[i + 3] == ac0) ld0 = code[i + 2];
                else if (ac1 && code[i + 3] == ac1) ld1 = code[i + 2];
            } else if (op == 80 && wc == 5 && ld0 && ld1 &&
                       code[i + 3] == ld0 && code[i + 4] == ld1) {
                comp_idx = i;
            } else if (op == 79 && wc == 7 && gid_vec_ld &&
                       code[i + 3] == gid_vec_ld && code[i + 4] == gid_vec_ld &&
                       code[i + 5] == 0u && code[i + 6] == 1u) {
                shuf_idx = i;
            }
        }
        if (sdr_fast_color && id_false) {
            if (lut3d_var_id && op == 62 && wc == 3 && code[i + 1] == lut3d_var_id) {
                lut_store_idx = i;
            }
            if (sf_fn_id && op == 57 && wc >= 4 && code[i + 3] == sf_fn_id) {
                last_sf_call = code[i + 2];
            } else if (last_sf_call && op == 170 && wc == 5 &&
                       code[i + 3] == last_sf_call && code[i + 4] == id_c0) {
                last_sf_eq = code[i + 2];
            } else if (last_sf_eq && op == 250 && wc == 4 && code[i + 1] == last_sf_eq) {
                bilin_br_idx = i;
                last_sf_call = 0;
                last_sf_eq = 0;
            }
        }
        i += wc;
    }

    if (!comp_idx && !shuf_idx) return NULL;
    if (sdr_fast_color && !lut_store_idx) return NULL;

    uint32_t *out = (uint32_t *)malloc(nwords * sizeof(uint32_t));
    if (!out) return NULL;
    memcpy(out, code, nwords * sizeof(uint32_t));

    /* 1. Coalesced 32x4x1 workgroup + transposed coord */
    out[local_sz_idx + 3] = 32;
    out[local_sz_idx + 4] = 4;
    out[local_sz_idx + 5] = 1;
    if (wg_comp_idx) {
        out[wg_comp_idx + 3] = id_c32;
        out[wg_comp_idx + 4] = id_c4;
        out[wg_comp_idx + 5] = id_c1;
    }
    if (comp_idx) {
        out[comp_idx + 3] = ld1;
        out[comp_idx + 4] = ld0;
    } else if (shuf_idx) {
        out[shuf_idx + 5] = 1u;
        out[shuf_idx + 6] = 0u;
    }

    /* 2. SDR true-sRGB fast path: skip redundant 1D/3D LUT & 4x textureGather */
    if (sdr_fast_color && id_false) {
        if (lut_store_idx) out[lut_store_idx + 2] = id_false;
        if (bilin_br_idx)  out[bilin_br_idx + 1]  = id_false;
    }
    if (out_mode) *out_mode = mode;
    return out;
}

/* Check SpecId 5 (c_output_eotf) in compute pipeline specialization constants.
 * Returns true if pipeline outputs SDR sRGB (c_output_eotf == 0). */
static bool is_sdr_output_pipeline(const VkSpecializationInfo *spec) {
    if (!spec || !spec->pMapEntries || !spec->pData) return true;
    for (uint32_t i = 0; i < spec->mapEntryCount; i++) {
        if (spec->pMapEntries[i].constantID == 5 &&
            spec->pMapEntries[i].size >= sizeof(uint32_t) &&
            spec->pMapEntries[i].offset + sizeof(uint32_t) <= spec->dataSize) {
            uint32_t eotf = 0;
            memcpy(&eotf, (const uint8_t *)spec->pData + spec->pMapEntries[i].offset, sizeof(uint32_t));
            return eotf == 0;
        }
    }
    return true;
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

    uint32_t *patched_base = NULL;
    uint32_t *patched_sdr  = NULL;
    uint8_t   patch_mode   = PATCH_MODE_NONE;
    if (is_gamescope_process() && pCreateInfo && pCreateInfo->pCode && (pCreateInfo->codeSize % 4 == 0)) {
        size_t nw = pCreateInfo->codeSize / 4;
        patched_base = try_patch_spirv(pCreateInfo->pCode, nw, false, &patch_mode);
        if (patched_base && !keep_3dlut_requested()) {
            patched_sdr = try_patch_spirv(pCreateInfo->pCode, nw, true, NULL);
        }
    }

    VkResult res;
    if (patched_base) {
        VkShaderModuleCreateInfo mod_ci = *pCreateInfo;
        mod_ci.pCode = patched_base;
        res = next(device, &mod_ci, pAllocator, pShaderModule);
        free(patched_base);

        VkShaderModule sdr_mod = 0;
        if (res == VK_SUCCESS && patched_sdr) {
            mod_ci.pCode = patched_sdr;
            if (next(device, &mod_ci, pAllocator, &sdr_mod) != VK_SUCCESS)
                sdr_mod = 0;
        }
        free(patched_sdr);

        if (res == VK_SUCCESS && pShaderModule) {
            pthread_mutex_lock(&g_lock);
            d = find_dev(dispatch_key(device));
            if (d && d->mod_cnt < MAX_MODS) {
                d->mods[d->mod_cnt].base_mod     = *pShaderModule;
                d->mods[d->mod_cnt].fast_sdr_mod = sdr_mod;
                d->mods[d->mod_cnt].mode         = patch_mode;
                d->mod_cnt++;
            }
            pthread_mutex_unlock(&g_lock);
            fprintf(stderr, "[nabu-gs-opt] Patched rotated %s shader -> 32x4 coalesced + true-sRGB fast path (%zu B, sdr_fast=%d)\n",
                    patch_mode == PATCH_MODE_16X16 ? "RCAS-16x16" : "blit-8x8",
                    pCreateInfo->codeSize, sdr_mod ? 1 : 0);
        }
    } else {
        free(patched_sdr);
        res = next(device, pCreateInfo, pAllocator, pShaderModule);
    }
    return res;
}

static void layer_DestroyShaderModule(VkDevice device, VkShaderModule module, const void *pAllocator) {
    VkShaderModule extra_mod = 0;
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(device));
    PFN_vkDestroyShaderModule next = d ? d->destroy_shader : NULL;
    if (d) {
        for (size_t i = 0; i < d->mod_cnt; i++) {
            if (d->mods[i].base_mod == module) {
                extra_mod = d->mods[i].fast_sdr_mod;
                d->mods[i] = d->mods[--d->mod_cnt];
                break;
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
    if (next) {
        if (extra_mod) next(device, extra_mod, pAllocator);
        next(device, module, pAllocator);
    }
}

static VkResult layer_CreateComputePipelines(
    VkDevice device, VkPipelineCache cache, uint32_t count,
    const VkComputePipelineCreateInfo *pCreateInfos, const void *pAllocator,
    VkPipeline *pPipelines)
{
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(device));
    PFN_vkCreateComputePipelines next = d ? d->create_compute : NULL;

    VkComputePipelineCreateInfo *local_infos = NULL;
    uint8_t *patch_modes = NULL;
    if (d && pCreateInfos && count > 0) {
        bool any_match = false;
        for (uint32_t i = 0; i < count; i++) {
            if (find_mod_pair(d, pCreateInfos[i].stage.module)) {
                any_match = true;
                break;
            }
        }
        if (any_match) {
            local_infos = (VkComputePipelineCreateInfo *)malloc(count * sizeof(*local_infos));
            patch_modes = (uint8_t *)calloc(count, sizeof(uint8_t));
            if (local_infos && patch_modes) {
                memcpy(local_infos, pCreateInfos, count * sizeof(*local_infos));
                for (uint32_t i = 0; i < count; i++) {
                    ModPair *mp = find_mod_pair(d, local_infos[i].stage.module);
                    if (mp) {
                        patch_modes[i] = mp->mode;
                        if (mp->fast_sdr_mod && is_sdr_output_pipeline(local_infos[i].stage.pSpecializationInfo)) {
                            local_infos[i].stage.module = mp->fast_sdr_mod;
                        }
                    }
                }
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
    if (!next) {
        free(local_infos);
        free(patch_modes);
        return -1;
    }

    VkResult res = next(device, cache, count, local_infos ? local_infos : pCreateInfos, pAllocator, pPipelines);
    if (res == VK_SUCCESS && patch_modes && pPipelines) {
        pthread_mutex_lock(&g_lock);
        d = find_dev(dispatch_key(device));
        if (d) {
            for (uint32_t i = 0; i < count; i++) {
                if (patch_modes[i]) {
                    pipe_map_set(d->patched_pipes, &d->patched_pipe_cnt, pPipelines[i], patch_modes[i]);
                }
            }
        }
        pthread_mutex_unlock(&g_lock);
    }
    free(local_infos);
    free(patch_modes);
    return res;
}

static void layer_DestroyPipeline(VkDevice device, VkPipeline pipeline, const void *pAllocator) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(device));
    PFN_vkDestroyPipeline next = d ? d->destroy_pipeline : NULL;
    if (d) pipe_map_del(d->patched_pipes, &d->patched_pipe_cnt, pipeline);
    pthread_mutex_unlock(&g_lock);
    if (next) next(device, pipeline, pAllocator);
}

static VkResult layer_BeginCommandBuffer(VkCommandBuffer cmd, const void *pBeginInfo) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(cmd));
    PFN_vkBeginCommandBuffer next = d ? d->begin_cmd : NULL;
    if (d) cmd_set_state(d, cmd, PATCH_MODE_NONE);
    pthread_mutex_unlock(&g_lock);
    return next ? next(cmd, pBeginInfo) : -1;
}

static VkResult layer_ResetCommandBuffer(VkCommandBuffer cmd, VkFlags flags) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(cmd));
    PFN_vkResetCommandBuffer next = d ? d->reset_cmd : NULL;
    if (d) cmd_set_state(d, cmd, PATCH_MODE_NONE);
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
        uint8_t mode = pipe_map_get(d->patched_pipes, d->patched_pipe_cnt, pipeline);
        cmd_set_state(d, cmd, mode);
    }
    pthread_mutex_unlock(&g_lock);
    if (next) next(cmd, bindPoint, pipeline);
}

static void layer_CmdDispatch(VkCommandBuffer cmd, uint32_t gx, uint32_t gy, uint32_t gz) {
    pthread_mutex_lock(&g_lock);
    DevEntry *d = find_dev(dispatch_key(cmd));
    PFN_vkCmdDispatch next = d ? d->cmd_dispatch : NULL;
    uint8_t mode = d ? cmd_get_state(d, cmd) : PATCH_MODE_NONE;
    pthread_mutex_unlock(&g_lock);
    if (!next) return;

    if (mode == PATCH_MODE_8X8) {
        uint32_t new_gx = (gy + 3u) / 4u;
        uint32_t new_gy = gx * 2u;
        next(cmd, new_gx, new_gy, gz);
    } else if (mode == PATCH_MODE_16X16) {
        uint32_t new_gx = (gy + 1u) / 2u;
        uint32_t new_gy = gx * 4u;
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
