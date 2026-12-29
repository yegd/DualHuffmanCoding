/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_stream.h
 * @brief 文件接口和命令行基准共用的内部文件流入口。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 输入、输出分别从文件起点读写，压缩需要可定位的输入和输出。
 * 两个 FILE 均由调用者持有、刷新和关闭。输出流必须为空。
 * 返回 DHC_OK 时 stats 有效，错误时输出可能只有一部分。
 */
#ifndef DHC_STREAM_H
#define DHC_STREAM_H

#include <stdio.h>
#include "dhc.h"

/** 将 input 编码为完整的 DHC v0 文件，stats 必须非空。 */
DhcStatus dhc_encode_stream(FILE *input, FILE *output, DhcStats *stats);

/** 从 input 还原并校验原始数据，stats 必须非空。 */
DhcStatus dhc_decode_stream(FILE *input, FILE *output, DhcStats *stats);

#endif /* DHC_STREAM_H */
