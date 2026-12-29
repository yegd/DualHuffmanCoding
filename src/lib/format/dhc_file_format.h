/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_file_format.h
 * @brief DHC 压缩文件协议 v0 定义。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 文件头由固定字段、参数 ID 列表、参数值和压缩块长表组成。
 * 多字节整数按小端存放，长度字段的单位为字节，位宽除外。
 * 参数宽度由注册表给出，未知 ID 无法跳过。精确偏移见 docs/FORMAT.md。
 * 此处的负值错误码仅用于头部编解码，由文件层转换为 DhcStatus。
 */

#ifndef DHC_FILE_FORMAT_H
#define DHC_FILE_FORMAT_H

#include "dhc.h"
#include "dhc_limits.h"
#include "dhc_block_format.h"
#include <stdio.h>
#include <stdint.h>

/* ===================================================================
 * 1. Magic & Version
 * -------------------------------------------------------------------
 * magic 用于快速识别文件类型, version 用于向前兼容判断.
 * 当前读写版本为 v0。库版本与磁盘格式版本分别演进。
 * =================================================================== */

#define DHC_MAGIC_STR      "DHC\0"     /* 4 字节, 末尾含 1 个 \0 */

/* 固定段长度: magic(4) + version(4) + total_size(8) + n_blocks(4) + para_num(1) */
#define DHC_HDR_FIXED_SIZE 21u


/* ===================================================================
 * 2. 合法域常量 (Trust Boundary Constants)
 * -------------------------------------------------------------------
 * 这些常量在 pack (压缩驱动) 和 read_meta (解压驱动) 侧共享,
 * 保证"能压出的文件必然能被读回", 避免跨函数合法域不一致.
 *
 * 改变已定义字段的含义需同步更新格式版本。
 * =================================================================== */

/* block_log2 合法范围: 单块大小 = 1 << block_log2 字节
 *   下界 0  = 1 字节块 (仅测试用途)
 *   上界 29 = 512 MB 块 (超过后 uint32_t 溢出风险) */
_Static_assert(DHC_DEFAULT_BLOCK_LOG2 <= DHC_BLOCK_LOG2_MAX &&
               DHC_BLOCK_LOG2_MAX <= 29, "encoded block size must fit int");

/* 仅在 block_log2 通过范围检查后使用。 */
static inline uint32_t dhc_max_encoded_block(unsigned block_log2)
{
    return DHC_BLK_HDR_MAX_SIZE + (2u << block_log2) + 1024u;
}

/* block_sizes[] 位宽的合法范围 */
#define DHC_BLK_SIZES_BITS_MIN  1
#define DHC_BLK_SIZES_BITS_MAX  32


/* ===================================================================
 * 3. 参数 ID 注册表 (Parameter ID Registry)
 * -------------------------------------------------------------------
 * 每个参数用 1 字节 ID 标识, 值大小由 g_dhc_param_registry 查表决定.
 * ID 空间划分:
 *   0x00         保留 (作为 "未注册" 哨兵值)
 *   0x01 ~ 0x07  已分配 (见下)
 *   0x08 ~ 0xFF  预留, 未来扩展用
 *
 * 添加新参数的流程:
 *   1) 分配一个未占用的 ID;
 *   2) 在 g_dhc_param_registry 中注册 (id, value_size, default, name);
 *   3) 若需暴露到 DhcFileHeader, 在结构体中添加对应字段;
 *   4) 在 g_param_layout 中注册字段偏移, 使 pack/read_meta 自动识别.
 *      已注册且已启用的参数必须有字段映射，否则 pack_validate 拒绝写入。
 * =================================================================== */

/* --- 核心编码参数 --- */
#define DHC_PARAM_B                 0x01    /* ANS 精度参数 (u8) */
#define DHC_PARAM_BLOCK_LOG2        0x02    /* 块大小指数, block_size = 1 << x (u8) */
#define DHC_PARAM_BLK_SIZES_BITS    0x03    /* block_sizes[] 每项位宽 (u8) */

/* --- 校验类参数 (逐步启用) --- */
#define DHC_PARAM_CRC32_H           0x04    /* header CRC32, 预留 (u32) */
#define DHC_PARAM_CRC32_C           0x05    /* 压缩数据 CRC32, 预留 (u32) */
#define DHC_PARAM_CRC32_D           0x06    /* 原文 CRC32，已注册但当前不写入或校验 (u32) */
#define DHC_PARAM_CRC32C_D          0x07    /* 原文 CRC32C，默认写入，存在时校验 (u32) */

/* 0x08 ~ 0xFF: 未来扩展预留 */


/* ===================================================================
 * 4. 错误码 (Error Codes)
 * -------------------------------------------------------------------
 * 约定: 成功返回 DHC_OK (= 0), 失败返回负值.
 * 错误码分为三类:
 *   - 读取类  (SHORT_READ_*): I/O 层短读或截断
 *   - 校验类  (BAD_* / INVALID_* / INCONSISTENT_* / UNSUPPORTED_*): 内容合法性失败
 *   - 缓冲区类 (BUF_TOO_SMALL / NULL_BUFFER / ALLOC_FAIL): 内存/容量问题
 *
 * 编号 -4 保留。
 * =================================================================== */

/* 成功值 DHC_OK 由公共头定义。以下负值只在文件头模块内部使用。 */

/* --- I/O 短读类 --- */
#define DHC_ERR_SHORT_READ_HEADER      -1      /* 固定头部读取不足 */
#define DHC_ERR_SHORT_READ_PARA_IDS    -3      /* para[] ID 列表读取不足 */
#define DHC_ERR_SHORT_READ_PARA_VAL    -6      /* para_v[] 值读取不足 */
#define DHC_ERR_SHORT_READ_BLKSIZES    -7      /* block_sizes[] 读取不足 */

/* --- 内容校验类 --- */
#define DHC_ERR_BAD_MAGIC              -2      /* magic 不匹配 'DHC\0' */
#define DHC_ERR_UNKNOWN_PARAM          -5      /* para[] 中出现未注册 ID */
#define DHC_ERR_BAD_BITS_WIDTH         -8      /* block_sizes_bits 越界 */
#define DHC_ERR_INVALID_TOTAL_SIZE    -12      /* total_size 超上限 */
#define DHC_ERR_INVALID_BLOCK_LOG2    -13      /* block_log2 超出 [0, 29] */
#define DHC_ERR_INVALID_B             -14      /* B 值不在合法范围 [4, 15] */
#define DHC_ERR_INCONSISTENT_HEADER   -15      /* 字段间交叉校验失败 */
#define DHC_ERR_UNSUPPORTED_VERSION   -16      /* version 不受当前 reader 支持 */

/* --- 缓冲区/内存类 --- */
#define DHC_ERR_BUF_TOO_SMALL          -9      /* 调用方缓冲区容量不足 */
#define DHC_ERR_NULL_BUFFER           -10      /* 传入空指针 */


/* ===================================================================
 * 5. 参数注册表条目 (Registry Entry)
 * -------------------------------------------------------------------
 * 每个参数 ID 在全局注册表 g_dhc_param_registry[256] 中有一项.
 * 未使用的 ID 项 value_size = 0, name = NULL, 可通过 dhc_param_lookup
 * 返回 NULL 快速判定.
 *
 * 字段说明:
 *   id           参数 ID (与数组下标一致, 冗余存储便于遍历)
 *   value_size   序列化时占用的字节数 (当前支持 1 或 4)
 *   default_val  init_defaults 时的初值, u8/u32 统一存 u32
 *   name         调试/日志用可读名字
 * =================================================================== */
typedef struct {
    uint8_t     id;
    uint8_t     value_size;    /* 值字节数 (1 或 4) */
    uint32_t    default_val;   /* u8/u32 值统一存这里 */
    const char *name;          /* 调试用参数名 */
} DhcParamSpec;

/* ===================================================================
 * 6. 运行时头结构 (In-Memory Header)
 * -------------------------------------------------------------------
 * 磁盘上是紧凑 TLV 布局, 内存中展平为固定字段, 便于访问.
 * has_param[] 是编码/解码双向语义:
 *   - 编码时: 调用方置 1 声明"要写这个参数";
 *     dhc_hdr_calc_size / dhc_hdr_pack 依据它决定输出.
 *   - 解码时: dhc_hdr_read_meta 读到什么就置 1, 供上层判断
 *     哪些字段有效 (如 crc32c_d 是否可信).
 *
 * 具体字段值 (B / block_log2 / crc32c_d 等) 仅当对应
 * has_param[ID] == 1 时才有效.
 * =================================================================== */
typedef struct {
    /* --- 固定头 (总是存在) --- */
    uint32_t version;           /* 协议版本, 对应 DHC_FORMAT_VERSION */
    uint64_t total_size;        /* 原始文件总字节数 */
    uint32_t n_blocks;          /* 块个数 */

    /* --- 可选参数存在位图 --- *
     * has_param[id] = 1 表示该参数出现在文件中 / 需要写入文件. */
    uint8_t  has_param[256];

    /* --- 编码参数 --- */
    uint8_t  B;                 /* 见 DHC_PARAM_B */
    uint8_t  block_log2;        /* 见 DHC_PARAM_BLOCK_LOG2 */
    uint8_t  block_sizes_bits;  /* 见 DHC_PARAM_BLK_SIZES_BITS */

    /* --- 校验字段 (按 has_param 判断有效性) --- */
    uint32_t crc32_h;           /* header CRC (预留) */
    uint32_t crc32_c;           /* 压缩数据 CRC (预留) */
    uint32_t crc32_d;           /* 原文 CRC32，当前不校验 */
    uint32_t crc32c_d;          /* 原文 CRC32C，存在时校验 */
} DhcFileHeader;


/* ===================================================================
 * 7. API
 * -------------------------------------------------------------------
 * 使用模式:
 *   编码侧:
 *     init_defaults → 填 total_size/n_blocks + 置 has_param
 *     → calc_size (决定 seek 占位) → pack (末尾回写)
 *
 *   解码侧:
 *     read_meta (读固定段 + 参数) → 分配 block_sizes[]
 *     → read_block_sizes
 *
 * 注意事项:
 *   - fread 短读时 fin 位置未定义 (已被部分消耗), 调用方不应尝试
 *     seek 回退或重试, 应视 FILE* 为不可用.
 * =================================================================== */

/* -------------------------------------------------------------------
 * dhc_hdr_init_defaults
 *   用注册表 default_val 填充 header 的所有可选参数字段.
 *   先清空整个结构体并设置版本，total_size、n_blocks 和 has_param 由调用者填写。
 *   典型用法: 编码前先调, 再覆盖需要的字段 + 置 has_param[]. */
void dhc_hdr_init_defaults(DhcFileHeader *h);

/* -------------------------------------------------------------------
 * dhc_hdr_calc_size
 *   计算序列化后的完整头部字节数, 包含:
 *     固定段 + para[] + para_v[] + block_sizes[]
 *   编码侧在实际写入前调用, 用返回值预留文件头空间 (seek 占位). */
size_t dhc_hdr_calc_size(const DhcFileHeader *h);

/* -------------------------------------------------------------------
 * dhc_hdr_pack
 *   将 header + block_sizes[] 序列化到 buf.
 *
 *   参数:
 *     h            源 header (has_param[] 决定输出哪些参数)
 *     block_sizes  长度 h->n_blocks 的数组, n_blocks==0 时可传 NULL
 *     buf          输出缓冲区
 *     buf_cap      buf 容量, 应 >= dhc_hdr_calc_size(h)
 *
 *   返回: 实际写入字节数; 失败返回 0 (缓冲区不足 / 头非法). */
size_t dhc_hdr_pack(const DhcFileHeader *h,
                    const uint32_t *block_sizes,
                    uint8_t *buf, size_t buf_cap);

/* 在当前位置写入完整的 v0 头部，分批打包索引。 */
DhcStatus dhc_hdr_write(FILE *output, const DhcFileHeader *h, const uint32_t *sizes);

/* -------------------------------------------------------------------
 * dhc_hdr_read_meta
 *   从 fin 读取: 固定段 + para[] + para_v[].
 *   读完后 fin 文件指针停在 block_sizes[] 起始位置,
 *   便于紧接着调用 dhc_hdr_read_block_sizes.
 *
 *   返回: DHC_OK 或负错误码 (DHC_ERR_*). */
int dhc_hdr_read_meta(FILE *fin, DhcFileHeader *h);

/* -------------------------------------------------------------------
 * dhc_hdr_read_block_sizes
 *   紧接 read_meta 之后调用, 从 fin 读取 block_sizes[] 到调用方缓冲区.
 *
 *   参数:
 *     fin               输入文件, 位置应在 block_sizes[] 起始
 *     h                 read_meta 得到的 header (提供 n_blocks / bits)
 *     block_sizes_buf   输出缓冲区
 *     cap               缓冲区容量 (元素数), 必须 >= h->n_blocks
 *
 *   返回: DHC_OK 或负错误码. */
int dhc_hdr_read_block_sizes(FILE *fin, const DhcFileHeader *h,
                             uint32_t *block_sizes_buf, uint32_t cap);


#endif /* DHC_FILE_FORMAT_H */
