/* SPDX-License-Identifier: MIT */
/**
 * @file dhc.h
 * @brief DHC 无损文件压缩库的公共 C 接口。可在 C++ 中直接包含。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 所有调用均同步完成，路径字符串只在调用期间借用，编码遵循系统的
 * fopen 约定。输入须为可定位的普通文件。输入和输出应指向不同文件。
 * 成功后替换目标文件，失败时保留原目标。目标目录需要创建临时文件的权限。
 * 请使用可信且稳定的目录，协调同一路径的并发写入。替换会创建新的文件对象，
 * 支持权限控制时默认仅允许当前用户访问，原目标的共享权限不会保留。
 * 空路径参数返回 DHC_INVALID_ARGUMENT，
 * 找不到输入文件时返回 DHC_IO_ERROR。内存块接口见 dhc_block.h。
 *
 * @code{.c}
 * #include <dhc.h>
 * int main(void) {
 *     DhcStatus rc = dhc_compress_file("input.bin", "archive.dhc", NULL);
 *     if (rc != DHC_OK) return 1;
 *     return dhc_decompress_file("archive.dhc", "restored.bin", NULL) != DHC_OK;
 * }
 * @endcode
 */
#ifndef DHC_H
#define DHC_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 库的主版本号。0 表示公开 API 仍在演进。 */
#define DHC_VERSION_MAJOR 0
/** 库的次版本号。 */
#define DHC_VERSION_MINOR 0
/** 库的修订号。 */
#define DHC_VERSION_PATCH 0
/** 编译时版本，按 major × 10000 + minor × 100 + patch 排列。 */
#define DHC_VERSION_NUMBER (DHC_VERSION_MAJOR * 10000 + DHC_VERSION_MINOR * 100 + DHC_VERSION_PATCH)
/** 当前编码器写出的磁盘格式版本，独立于库版本。 */
#define DHC_FORMAT_VERSION 0

/** @brief 查询当前链接的 DHC 库版本。
 *  @return 只读版本字符串（例如 "0.0.0"），无需释放。
 */
const char *dhc_version_string(void);

/** @brief 查询库的数值版本。
 *  @return 与编译时 DHC_VERSION_NUMBER 使用相同编码的整数。
 */
unsigned dhc_version_number(void);

/** 编码块长指数。默认 17（128 KiB），12 为独立 4 KiB 页，26 为 64 MiB。 */
#ifndef DHC_DEFAULT_BLOCK_LOG2
#define DHC_DEFAULT_BLOCK_LOG2 17
#endif
#if DHC_DEFAULT_BLOCK_LOG2 == 12
/** 4 KiB 页采用 1024 个状态。默认编码预算支持 32 GiB 的分页输入。 */
#define DHC_DEFAULT_B 10
#elif DHC_DEFAULT_BLOCK_LOG2 >= 17 && DHC_DEFAULT_BLOCK_LOG2 <= 29
/** 大块沿用 16384 个状态。解码始终读取文件头中的 B。 */
#define DHC_DEFAULT_B 14
#else
#error "DHC_DEFAULT_BLOCK_LOG2 must be 12 or in [17, 29]"
#endif

/** 文件操作和块操作的状态。请比较具名常量，避免依赖错误编号。 */
typedef enum {
    DHC_OK = 0,                  /**< 操作成功。 */
    DHC_INVALID_ARGUMENT = -1,   /**< 路径、缓冲区或其他调用参数无效。 */
    DHC_IO_ERROR = -2,           /**< 找不到输入文件，或打开、定位、读写、关闭或替换失败。 */
    DHC_RESOURCE_ERROR = -3,     /**< 内存、工作区或后台线程资源不足。 */
    DHC_INVALID_FORMAT = -4,     /**< 数据截断、格式不合法或版本不支持。 */
    DHC_CHECKSUM_MISMATCH = -5,  /**< 解压后数据的 CRC32C 与文件头不匹配。 */
    DHC_SIZE_LIMIT = -6,         /**< 超过本地输入、输出、块数或解压倍率上限。 */
    DHC_ENCODE_ERROR = -7,       /**< 无法生成合法的压缩块或文件头。 */
    DHC_OUTPUT_TOO_SMALL = -8,   /**< 块操作的输出缓冲区容量不足。 */
    DHC_MODEL_MISMATCH = -9      /**< 直方图或复用表与当前块不匹配。 */
} DhcStatus;

/** 单次调用的统计结果，字节数按本次操作的读写方向计算。 */
typedef struct {
    uint64_t input_bytes;   /**< 输入字节数，解压时包含已读的文件头。 */
    uint64_t output_bytes;  /**< 输出字节数，压缩时包含文件头。 */
    uint32_t block_count;   /**< 数据块数量，空文件为 0。 */
    int precision_bits;     /**< 当前文件使用的 ANS 精度 B。 */
    int block_log2;         /**< 每块最大字节数的以 2 为底的对数。 */
    double codec_seconds;   /**< 逐块编解码耗时之和，不含文件 I/O 和 CRC 计算。 */
} DhcStats;

/**
 * @brief 使用默认参数将文件压缩为 DHC v0，写入原始数据的 CRC32C。
 * @param[in] input_path 待读取的非空路径，允许文件内容为空。
 * @param[in] output_path 压缩文件的非空路径，扩展名不限。
 * @param[out] stats 可传 NULL。成功时写入统计，失败时各字段清零。
 * @return 成功返回 DHC_OK，失败返回对应的 DhcStatus。
 */
DhcStatus dhc_compress_file(const char *input_path, const char *output_path,
                            DhcStats *stats);

/**
 * @brief 解压 DHC v0 文件，检查原始长度及头部声明的 CRC32C。
 * @param[in] input_path 压缩文件的非空路径。
 * @param[in] output_path 还原文件的非空路径。
 * @param[out] stats 可传 NULL。成功时写入统计，失败时各字段清零。
 * @return 成功返回 DHC_OK。格式或校验失败分别返回 DHC_INVALID_FORMAT
 *         或 DHC_CHECKSUM_MISMATCH。其他故障见 DhcStatus。
 */
DhcStatus dhc_decompress_file(const char *input_path, const char *output_path,
                              DhcStats *stats);

/**
 * @brief 获取状态说明，无需释放。
 * @param[in] status 任意 DhcStatus 值。
 * @return 只读的英文静态字符串，未知值返回 "Unknown DHC status"。
 */
const char *dhc_error_string(DhcStatus status);

#ifdef __cplusplus
}
#endif
#endif /* DHC_H */
