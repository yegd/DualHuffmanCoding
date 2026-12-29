/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_file_format.c
 * @brief 文件协议 v0 实现。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 注册表决定参数宽度，字段映射表决定其内存位置。两者必须同步更新。
 * 编码和解码共用小端字段读写，块长表按低位优先打包并补齐到整字节。
 */

#include "dhc_file_format.h"
#include <string.h>
#include "dhc_util.h"
#include <zstd/mem.h>

/* ==================== 文件级常量 ==================== */
/* 完整批次的项数是 8 的倍数，所以任意位宽下都以整字节结束。
 * 元信息最多 255 个 ID，每个值至多 4 字节，也能放进同一缓冲。 */
enum { DHC_INDEX_BATCH = 1024, DHC_INDEX_BYTES = DHC_INDEX_BATCH * sizeof(uint32_t) };
_Static_assert(DHC_INDEX_BATCH % 8 == 0, "index batch must end on a byte boundary");
_Static_assert(DHC_INDEX_BYTES >= DHC_HDR_FIXED_SIZE + 255 * 5, "metadata must fit");

/* ==================== 字段布局表 ====================
 * 把 param_id -> DhcFileHeader 里对应字段的偏移和大小集中管理,
 * 消除 pack / read_meta 里的重复 switch.
 *
 * 每个启用的参数都必须同时有字段映射和注册记录。
 * pack_validate 在输出前核对两者的字段宽度。
 * ====================================================== */
typedef struct {
    uint8_t  id;
    uint8_t  size;      /* 1 或 4, 必须与 registry.value_size 一致 */
    uint16_t offset;    /* offsetof(DhcFileHeader, xxx) */
} DhcParamLayout;

static const DhcParamLayout g_param_layout[] = {
    { DHC_PARAM_B,              1, (uint16_t)offsetof(DhcFileHeader, B)                },
    { DHC_PARAM_BLOCK_LOG2,     1, (uint16_t)offsetof(DhcFileHeader, block_log2)       },
    { DHC_PARAM_BLK_SIZES_BITS, 1, (uint16_t)offsetof(DhcFileHeader, block_sizes_bits) },
    { DHC_PARAM_CRC32_H,        4, (uint16_t)offsetof(DhcFileHeader, crc32_h)          },
    { DHC_PARAM_CRC32_C,        4, (uint16_t)offsetof(DhcFileHeader, crc32_c)          },
    { DHC_PARAM_CRC32_D,        4, (uint16_t)offsetof(DhcFileHeader, crc32_d)          },
    { DHC_PARAM_CRC32C_D,       4, (uint16_t)offsetof(DhcFileHeader, crc32c_d)         },
};
#define DHC_PARAM_LAYOUT_COUNT (sizeof(g_param_layout) / sizeof(g_param_layout[0]))

/* v0 只有七个参数，按 ID 线性查找字段位置。 */
static const DhcParamLayout *layout_lookup(uint8_t id) {
    for (size_t i = 0; i < DHC_PARAM_LAYOUT_COUNT; i++) {
        if (g_param_layout[i].id == id) return &g_param_layout[i];
    }
    return NULL;
}


/* ==================== 参数注册表 ====================
 * ID 为下标, 未注册项字段全 0 (name = NULL, value_size = 0).
 * default_val 用于 init_defaults 时的初值. */
static const DhcParamSpec g_dhc_param_registry[256] = {
    [DHC_PARAM_B]              = { DHC_PARAM_B,              1, 0, "B"                },
    [DHC_PARAM_BLOCK_LOG2]     = { DHC_PARAM_BLOCK_LOG2,     1, 0, "block_log2"       },
    [DHC_PARAM_BLK_SIZES_BITS] = { DHC_PARAM_BLK_SIZES_BITS, 1, 1, "block_sizes_bits" },
    [DHC_PARAM_CRC32_H]        = { DHC_PARAM_CRC32_H,        4, 0, "crc32_h"          },
    [DHC_PARAM_CRC32_C]        = { DHC_PARAM_CRC32_C,        4, 0, "crc32_c"          },
    [DHC_PARAM_CRC32_D]        = { DHC_PARAM_CRC32_D,        4, 0, "crc32_d"          },
    [DHC_PARAM_CRC32C_D]       = { DHC_PARAM_CRC32C_D,       4, 0, "crc32c_d"         },
};

static const DhcParamSpec *dhc_param_lookup(uint8_t id) {
    /* id == 0 保留为哨兵; 其他未注册项的 id 字段为 0, 也能被此判定拦下. */
    if (id == 0 || g_dhc_param_registry[id].id == 0) return NULL;
    return &g_dhc_param_registry[id];
}


/* ==================== 字段访问 (基于 layout 表) ====================
 * write_field / read_field 是 pack/unpack 的最小原语:
 *   - size == 1: 直接字节拷贝;
 *   - size == 4: 走 MEM_readLE32 / MEM_writeLE32 转小端序.
 * 未来若增加 8 字节参数, 需在此扩展 size == 8 分支. */
static void write_field(uint8_t *dst, const DhcFileHeader *h,
                        const DhcParamLayout *lay) {
    const uint8_t *src = (const uint8_t *)h + lay->offset;
    if (lay->size == 1) {
        dst[0] = src[0];
    } else { /* size == 4 */
        U32 v;
        memcpy(&v, src, sizeof(v));
        MEM_writeLE32(dst, v);
    }
}

static void read_field(DhcFileHeader *h, const DhcParamLayout *lay,
                       const uint8_t *src) {
    uint8_t *dst = (uint8_t *)h + lay->offset;
    if (lay->size == 1) {
        dst[0] = src[0];
    } else { /* size == 4 */
        U32 v = MEM_readLE32(src);
        memcpy(dst, &v, sizeof(v));
    }
}


/* ==================== 默认值填充 ====================
 * 遍历 layout 表, 把每个已登记参数的 registry.default_val 写入对应字段.
 * 好处: 未来新增 default_val != 0 的参数时, 无需修改本函数. */
void dhc_hdr_init_defaults(DhcFileHeader *h) {
    memset(h, 0, sizeof(*h));
    h->version = DHC_FORMAT_VERSION;

    for (size_t i = 0; i < DHC_PARAM_LAYOUT_COUNT; i++) {
        const DhcParamLayout *lay = &g_param_layout[i];
        uint32_t defv = g_dhc_param_registry[lay->id].default_val;

        uint8_t tmp[8] = {0};
        if (lay->size == 1) {
            tmp[0] = (uint8_t)defv;
        } else { /* size == 4 */
            MEM_writeLE32(tmp, defv);
        }
        read_field(h, lay, tmp);
    }
    /* has_param[] 保持全 0, 由调用方按需覆盖 + 标记. */
}


/* ==================== 计算头部大小 ====================
 * 布局: 固定段(21) + Σ(id + value_size) + ⌈n_blocks * bits / 8⌉ */
size_t dhc_hdr_calc_size(const DhcFileHeader *h)
{
    size_t size = DHC_HDR_FIXED_SIZE;
    if (!h || h->n_blocks > DHC_MAX_BLOCKS) return 0;

    /* para[] + para_v[] */
    for (int id = 1; id < 256; id++) {
        if (h->has_param[id]) {
            size += 1;  /* ID 占 1 字节 */
            size += g_dhc_param_registry[id].value_size;
        }
    }

    /* block_sizes[] 按 bit 计算, 尾部字节对齐 */
    size_t bs_bits  = (size_t)h->n_blocks * h->block_sizes_bits;
    size_t bs_bytes = (bs_bits + 7) / 8;
    size += bs_bytes;

    return size;
}


/* ==================== 序列化子函数 ==================== */

/* Block A: magic + version + total_size + n_blocks + para_num
 * 固定段长度 DHC_HDR_FIXED_SIZE (21B). */
static uint8_t *pack_magic_meta(uint8_t *p, const DhcFileHeader *h,
                                uint8_t para_num) {

    memcpy(p, DHC_MAGIC_STR, 4);        p += 4;
    MEM_writeLE32(p, h->version);       p += 4;
    MEM_writeLE64(p, h->total_size);    p += 8;
    MEM_writeLE32(p, h->n_blocks);      p += 4;
    *p++ = para_num;
    return p;
}

/* Block B 先写 ID 数组，再按同一顺序序列化已经校验过的字段。 */
static uint8_t *pack_param_table(uint8_t *p, const DhcFileHeader *h,
                                 const uint8_t *para_ids, int para_num)
{
    memcpy(p, para_ids, (size_t)para_num);
    p += para_num;
    for (int i = 0; i < para_num; ++i) {
        const DhcParamLayout *layout = layout_lookup(para_ids[i]);
        write_field(p, h, layout);
        p += layout->size;
    }
    return p;
}

/* Block C: block_sizes[] 按 bit 打包
 * 使用 64 位累加器: 每 32 位溢出即冲刷一次, 尾部按字节对齐冲刷.
 * 位宽 nbits 由 h->block_sizes_bits 决定 (合法范围 [1, 32]).
 *
 * mask 使用条件表达式规避 nbits == 64 时 (1ULL << 64) 的 UB:
 * 虽然当前校验限制 nbits ≤ 32, 但保留兜底防御. */
static uint8_t *pack_block_sizes(uint8_t *p, int nbits, uint32_t count,
                                 const uint32_t *block_sizes) {

    uint64_t acc      = 0;
    int      acc_bits = 0;
    uint64_t mask     = (nbits >= 64) ? (uint64_t)-1
                                      : ((1ULL << nbits) - 1);

    for (uint32_t b = 0; b < count; b++) {
        uint64_t v = (uint64_t)block_sizes[b] & mask;
        acc |= v << acc_bits;
        acc_bits += nbits;

        while (acc_bits >= 32) {
            MEM_writeLE32(p, (U32)(acc & 0xFFFFFFFFu));
            p += 4;
            acc >>= 32;
            acc_bits -= 32;
        }
    }

    /* 尾部逐字节冲刷: 剩余 <32 位, 每次输出低 8 位.
     * acc_bits 减到 0 或负都视为结束 (下溢守卫). */
    while (acc_bits > 0) {
        *p++ = (uint8_t)(acc & 0xFFu);
        acc >>= 8;
        acc_bits = (acc_bits > 8) ? (acc_bits - 8) : 0;
    }
    return p;
}


/* 所有字段在读写两端共用相同的语义检查。 */
static int validate_meta(const DhcFileHeader *h)
{
    if (h->n_blocks && (!h->has_param[DHC_PARAM_B] ||
                       !h->has_param[DHC_PARAM_BLOCK_LOG2] ||
                       !h->has_param[DHC_PARAM_BLK_SIZES_BITS] ||
                       h->n_blocks > h->total_size))
        return DHC_ERR_INCONSISTENT_HEADER;
    /* ---- 1. total_size 上界 ---- */
    if (h->total_size > DHC_MAX_TOTAL_SIZE) {
        DHC_ERR("total_size exceeds limit (%llu > %llu)",
                (unsigned long long)h->total_size,
                (unsigned long long)DHC_MAX_TOTAL_SIZE);
        return DHC_ERR_INVALID_TOTAL_SIZE;
    }

    /* ---- 2. block_log2 范围 ---- */
    if (h->has_param[DHC_PARAM_BLOCK_LOG2]) {
        if (h->block_log2 > DHC_BLOCK_LOG2_MAX) {
            DHC_ERR("block_log2 out of range [%d, %d]: %d",
                    DHC_BLOCK_LOG2_MIN, DHC_BLOCK_LOG2_MAX, h->block_log2);
            return DHC_ERR_INVALID_BLOCK_LOG2;
        }
    }

    /* ---- 3. B 范围 ---- */
    if (h->has_param[DHC_PARAM_B]) {
        if (h->B < DHC_B_MIN || h->B > DHC_B_MAX) {
            DHC_ERR("B out of range [%d, %d]: %d",
                    DHC_B_MIN, DHC_B_MAX, h->B);
            return DHC_ERR_INVALID_B;
        }
    }

    /* ---- 4. block_sizes_bits 范围 ----
     * 位宽 > 32 会让 (1u << nbits) - 1 溢出, 必须提前拦截. */
    if (h->has_param[DHC_PARAM_BLK_SIZES_BITS]) {
        if (h->block_sizes_bits < DHC_BLK_SIZES_BITS_MIN ||
            h->block_sizes_bits > DHC_BLK_SIZES_BITS_MAX) {
            DHC_ERR("block_sizes_bits out of range [%d, %d]: %d",
                    DHC_BLK_SIZES_BITS_MIN, DHC_BLK_SIZES_BITS_MAX,
                    h->block_sizes_bits);
            return DHC_ERR_BAD_BITS_WIDTH;
        }
    }

    /* ---- 5. n_blocks 与 total_size / block_size 的一致性 ---- */
    if (h->has_param[DHC_PARAM_BLOCK_LOG2] && h->n_blocks > 0) {
        uint64_t block_size = 1ULL << h->block_log2;

        /* 溢出守卫: n_blocks × block_size 不能超过 uint64_t.
         * 当前 block_log2 ≤ 29 + n_blocks ≤ 2^32 时不会触发,
         * 保留兜底以便未来放宽上限. */
        if ((uint64_t)h->n_blocks > (UINT64_MAX / block_size)) {
            DHC_ERR("n_blocks * block_size overflow "
                    "(n=%u, block_size=%llu)",
                    h->n_blocks, (unsigned long long)block_size);
            return DHC_ERR_INCONSISTENT_HEADER;
        }

        uint64_t max_total = (uint64_t)h->n_blocks * block_size;

        /* total_size 不能超过 n_blocks * block_size (每块最多满载) */
        if (h->total_size > max_total) {
            DHC_ERR("total_size (%llu) > n_blocks (%u) * block_size (%llu)",
                    (unsigned long long)h->total_size,
                    h->n_blocks,
                    (unsigned long long)block_size);
            return DHC_ERR_INCONSISTENT_HEADER;
        }

        /* n_blocks 至少要能装下 total_size (向上取整) */
        uint64_t min_blocks_needed =
            (h->total_size + block_size - 1) / block_size;
        if ((uint64_t)h->n_blocks < min_blocks_needed) {
            DHC_ERR("n_blocks (%u) too few for total_size (%llu) "
                    "with block_size (%llu)",
                    h->n_blocks,
                    (unsigned long long)h->total_size,
                    (unsigned long long)block_size);
            return DHC_ERR_INCONSISTENT_HEADER;
        }
    }

    /* ---- 6. n_blocks 与 total_size 的零值一致性 ---- */
    if (h->n_blocks == 0 && h->total_size > 0) {
        DHC_ERR("n_blocks == 0 but total_size (%llu) > 0",
                (unsigned long long)h->total_size);
        return DHC_ERR_INCONSISTENT_HEADER;
    }
    if (h->n_blocks > 0 && h->total_size == 0) {
        DHC_ERR("n_blocks (%u) > 0 but total_size == 0", h->n_blocks);
        return DHC_ERR_INCONSISTENT_HEADER;
    }

    return DHC_OK;
}

/* ==================== pack 侧一致性校验 ====================
 * 拒绝在编码阶段就产出非法 header. 与 read_meta 的信任边界对称,
 * 避免"合法结构 / 非法语义"的文件流出. 触发时 pack 返回 0.
 *
 * 校验项 (与 read_meta 严格一致):
 *   - version                   == DHC_FORMAT_VERSION
 *   - block_log2                ∈ [MIN, MAX]
 *   - B                         ∈ [MIN, MAX]
 *   - block_sizes_bits          ∈ [1, 32]
 *   - total_size                ≤ DHC_MAX_TOTAL_SIZE
 *   - (n_blocks == 0) ⇔ (total_size == 0)
 *   - total_size ≤ n_blocks × block_size (向上取整)
 *   - 每个 block_sizes[b] 能被 bits 位宽容纳
 *
 * 注: 最后一条是防御性冗余, 上游 transfer_blocks 里已经检查过.
 *     保留是为了让 pack 独立可信 (万一被别处直接调用). */
static int pack_validate(const DhcFileHeader *h, const uint32_t *block_sizes)
{
    /* version */
    if (h->version != DHC_FORMAT_VERSION) {
        DHC_ERR("pack: unsupported version: %u", h->version);
        return -1;
    }

    /* 保证长度计算、字段映射与实际写入长度一致。 */
    for (unsigned id = 0; id < 256; ++id) {
        if (!h->has_param[id]) continue;
        const DhcParamSpec *spec = dhc_param_lookup((uint8_t)id);
        const DhcParamLayout *layout = layout_lookup((uint8_t)id);
        if (!spec || !layout || spec->value_size != layout->size) {
            DHC_ERR("pack: invalid registration for parameter 0x%02X", id);
            return -1;
        }
    }

    if (validate_meta(h) != DHC_OK || h->n_blocks > DHC_MAX_BLOCKS) return -1;

    /* 单块长度不能超过位宽表达上限 (防御性冗余) */
    if (h->n_blocks > 0) {
        if (!block_sizes) return -1;
        int nbits = h->block_sizes_bits;
        uint32_t bmask = (nbits >= 32) ? UINT32_MAX
                                       : ((1u << nbits) - 1u);
        for (uint32_t b = 0; b < h->n_blocks; b++) {
            if (block_sizes[b] < 2 || block_sizes[b] > bmask ||
                block_sizes[b] > dhc_max_encoded_block(h->block_log2)) {
                DHC_ERR("pack: block %u invalid size %u (bits mask 0x%X)",
                        b, block_sizes[b], bmask);
                return -1;
            }
        }
    }

    return 0;
}


/* ==================== 序列化 (主函数) ==================== */
static uint8_t *pack_meta(uint8_t *buf, const DhcFileHeader *h)
{
    /* pack_validate 已确认启用的 ID 都有注册记录和映射。 */
    uint8_t para_ids[256];
    int para_num = 0;
    for (unsigned id = 1; id < 256; ++id) {
        if (h->has_param[id]) para_ids[para_num++] = (uint8_t)id;
    }

    uint8_t *p = buf;
    p = pack_magic_meta (p, h, (uint8_t)para_num);
    if (para_num > 0) p = pack_param_table(p, h, para_ids, para_num);
    return p;
}

size_t dhc_hdr_pack(const DhcFileHeader *h,
                    const uint32_t *block_sizes,
                    uint8_t *buf, size_t buf_cap)
{
    if (!h || !buf) return 0;
    if (pack_validate(h, block_sizes) < 0) return 0;

    size_t need = dhc_hdr_calc_size(h);
    if (!need || need > buf_cap) {
        DHC_ERR("pack: buf too small (need=%zu, cap=%zu)", need, buf_cap);
        return 0;
    }

    uint8_t *p = pack_meta(buf, h);
    p = pack_block_sizes(p, h->block_sizes_bits, h->n_blocks, block_sizes);


    return (size_t)(p - buf);
}


DhcStatus dhc_hdr_write(FILE *output, const DhcFileHeader *h, const uint32_t *sizes)
{
    if (!output || !h || pack_validate(h, sizes) < 0) return DHC_ENCODE_ERROR;
    uint8_t buf[DHC_INDEX_BYTES];
    size_t meta = (size_t)(pack_meta(buf, h) - buf);
    if (fwrite(buf, 1, meta, output) != meta) return DHC_IO_ERROR;
    for (uint32_t i = 0; i < h->n_blocks; ) {
        uint32_t n = h->n_blocks - i;
        if (n > DHC_INDEX_BATCH) n = DHC_INDEX_BATCH;
        size_t bytes = (size_t)(pack_block_sizes(buf, h->block_sizes_bits, n, sizes + i) - buf);
        if (fwrite(buf, 1, bytes, output) != bytes) return DHC_IO_ERROR;
        i += n;
    }
    return DHC_OK;
}

/* ===================================================================
 * dhc_hdr_read_meta — 读取并校验文件头元信息
 *
 * 读取流程:
 *   1. 固定段 21B (magic + version + total_size + n_blocks + para_num)
 *   2. para_ids[para_num]  (每个参数 ID, 1B)
 *   3. para_v[]            (每个参数值, 长度由 spec 决定)
 *
 * 校验策略 (信任边界, 与 pack_validate 严格一致):
 *   - version    == DHC_FORMAT_VERSION
 *   - total_size ≤ DHC_MAX_TOTAL_SIZE (1 TB)
 *   - block_log2 ∈ [0, 29]
 *   - B          ∈ [4, 15]
 *   - block_sizes_bits ∈ [1, 32]
 *   - n_blocks 与 total_size / block_size 匹配
 *   - (n_blocks == 0) ⇔ (total_size == 0)
 *
 * 注意: 短读时 fin 位置未定义, 调用方不应尝试 seek 回退.
 * =================================================================== */
int dhc_hdr_read_meta(FILE *fin, DhcFileHeader *h)
{
    if (!fin || !h) return DHC_ERR_NULL_BUFFER;

    dhc_hdr_init_defaults(h);

    /* ---- 固定段 21B ---- */
    uint8_t fixed[DHC_HDR_FIXED_SIZE];
    if (fread(fixed, 1, DHC_HDR_FIXED_SIZE, fin) != DHC_HDR_FIXED_SIZE)
        return DHC_ERR_SHORT_READ_HEADER;

    if (memcmp(fixed, DHC_MAGIC_STR, 4) != 0) return DHC_ERR_BAD_MAGIC;
    h->version    = MEM_readLE32(fixed + 4);
    h->total_size = MEM_readLE64(fixed + 8);
    h->n_blocks   = MEM_readLE32(fixed + 16);

    /* version 校验 (提前判断, 后续字段解析可能依赖版本行为) */
    if (h->version != DHC_FORMAT_VERSION) {
        DHC_ERR("read_meta: unsupported version: %u (expect %u)",
                h->version, DHC_FORMAT_VERSION);
        return DHC_ERR_UNSUPPORTED_VERSION;
    }

    uint8_t para_num = fixed[20];

    /* ---- para[] ---- */
    uint8_t para_ids[256];
    if (para_num > 0) {
        if (fread(para_ids, 1, (size_t)para_num, fin) != (size_t)para_num)
            return DHC_ERR_SHORT_READ_PARA_IDS;
    }

    /* ---- para_v[] ----
     * 未知 ID 直接报错: 因为 value_size 不在文件里, 无法安全跳过.
     * 读取时按注册表确定每一项长度，详见 docs/FORMAT.md。 */
    for (int i = 0; i < para_num; i++) {
        uint8_t id = para_ids[i];
        if (h->has_param[id]) return DHC_ERR_INCONSISTENT_HEADER;
        const DhcParamSpec *sp = dhc_param_lookup(id);
        if (!sp) {
            DHC_ERR("read_meta: unknown param id 0x%02X at index %d", id, i);
            return DHC_ERR_UNKNOWN_PARAM;
        }

        uint8_t val[8] = {0};
        if (fread(val, 1, (size_t)sp->value_size, fin) != (size_t)sp->value_size)
            return DHC_ERR_SHORT_READ_PARA_VAL;

        h->has_param[id] = 1;

        const DhcParamLayout *lay = layout_lookup(id);
        if (lay) {
            read_field(h, lay, val);
        }
        /* 未在 layout 表中的 ID: 已消耗字节, 忽略值 (向前兼容).
         * 此路径要求 registry 存在但 layout 缺失, 通常是新协议字段
         * 尚未在结构体中暴露的情况. */
    }

    /* ================================================================
     * 参数合法性校验 (信任边界, 与 pack_validate 对称)
     * ================================================================ */

    return validate_meta(h);
}


/* ===================================================================
 * dhc_hdr_read_block_sizes — 读取块长度表
 *
 * 存储格式: 按 block_sizes_bits 位打包, 尾部字节对齐.
 *
 * 与写入端按同样的批次读取，最多使用 DHC_INDEX_BYTES 字节栈空间。
 * 注意: 短读时 fin 位置未定义 (已被部分消耗), 调用方视 FILE* 不可用.
 * =================================================================== */
int dhc_hdr_read_block_sizes(FILE *fin, const DhcFileHeader *h,
                             uint32_t *block_sizes_buf, uint32_t cap)
{
    if (!fin || !h) return DHC_ERR_NULL_BUFFER;
    if (h->n_blocks == 0) return DHC_OK;
    if (!block_sizes_buf) return DHC_ERR_NULL_BUFFER;
    if (h->n_blocks > DHC_MAX_BLOCKS) return DHC_ERR_INCONSISTENT_HEADER;
    if (cap < h->n_blocks) return DHC_ERR_BUF_TOO_SMALL;

    int nbits = h->block_sizes_bits;
    if (nbits < DHC_BLK_SIZES_BITS_MIN || nbits > DHC_BLK_SIZES_BITS_MAX)
        return DHC_ERR_BAD_BITS_WIDTH;

    uint8_t buf[DHC_INDEX_BYTES];
    const uint64_t mask = (1ULL << nbits) - 1;
    for (uint32_t i = 0; i < h->n_blocks; ) {
        uint32_t n = h->n_blocks - i;
        if (n > DHC_INDEX_BATCH) n = DHC_INDEX_BATCH;
        size_t bytes = ((size_t)n * (size_t)nbits + 7) / 8;
        if (fread(buf, 1, bytes, fin) != bytes) return DHC_ERR_SHORT_READ_BLKSIZES;

        uint64_t acc = 0;
        int bits = 0;
        size_t pos = 0;
        for (uint32_t b = 0; b < n; ++b) {
            while (bits < nbits) {
                acc |= (uint64_t)buf[pos++] << bits;
                bits += 8;
            }
            block_sizes_buf[i + b] = (uint32_t)(acc & mask);
            acc >>= nbits;
            bits -= nbits;
        }
        if (acc != 0) return DHC_ERR_INCONSISTENT_HEADER;
        i += n;
    }
    return DHC_OK;
}
