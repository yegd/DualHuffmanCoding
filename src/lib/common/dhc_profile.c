/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_profile.c
 * @brief 编解码耗时统计与报告。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#include "dhc_profile.h"
#include "dhc_platform.h"
#include <string.h>

#ifdef _WIN32
  #include <windows.h>
#else
  #include <sys/time.h>
  #include <time.h>
#endif

/* ============================================================
 * 高精度计时器 (性能优化版)
 *
 * 优化点:
 *   1. 频率只查询一次 (缓存到 static)
 *   2. 除法改乘法 (缓存 1.0 / freq)
 *   3. Linux 用 clock_gettime(CLOCK_MONOTONIC), 避免 gettimeofday 开销
 * ============================================================ */

#ifdef _WIN32

static DHC_THREAD_LOCAL double g_qpc_scale = 0.0;   /* 1.0 / QPF, 惰性初始化 */

static void dhc_now_sec_init(void) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpc_scale = 1.0 / (double)f.QuadPart;
}

double dhc_now_sec(void) {
    if (g_qpc_scale == 0.0) dhc_now_sec_init();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * g_qpc_scale;
}

#else  /* POSIX */

double dhc_now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

#endif

#ifdef DHC_ENABLE_PROFILING
/* ============================================================
 * 线程本地统计 (时间 + 字节数)
 * ============================================================ */

typedef struct {
    /* ENCODE 4 部分 */
    double   t_enc_normalize;
    double   t_enc_build_dhc;
    double   t_enc_table;
    double   t_enc_stream;

    /* DECODE 3 部分 */
    double   t_dec_build_dhc;
    double   t_dec_table;
    double   t_dec_stream;

    /* build_dhc 3 子项 */
    double   t_bd_subchannels;
    double   t_bd_build_tree;
    uint64_t n_bd_calls;
} ProfStat;

static DHC_THREAD_LOCAL ProfStat g = {0};


/* ============================================================
 * 分阶段计时累加器
 * ============================================================ */

void dhc_prof_add_enc_normalize(double dt) { g.t_enc_normalize += dt; }
void dhc_prof_add_enc_build_dhc(double dt) { g.t_enc_build_dhc += dt; }
void dhc_prof_add_enc_table    (double dt) { g.t_enc_table     += dt; }
void dhc_prof_add_enc_stream   (double dt) { g.t_enc_stream    += dt; }

void dhc_prof_add_dec_build_dhc(double dt) { g.t_dec_build_dhc += dt; }
void dhc_prof_add_dec_table    (double dt) { g.t_dec_table     += dt; }
void dhc_prof_add_dec_stream   (double dt) { g.t_dec_stream    += dt; }

void dhc_prof_add_bd_subchannels(double dt) { g.t_bd_subchannels += dt; }
void dhc_prof_add_bd_build_tree (double dt) { g.t_bd_build_tree  += dt; }
void dhc_prof_inc_bd_calls      (void)      { g.n_bd_calls++;           }

/* ============================================================
 * Reset
 * ============================================================ */

void dhc_prof_reset(void) {
    memset(&g, 0, sizeof(g));
}

/* ============================================================
 * Print 主报告
 * ============================================================ */

void dhc_prof_print(const char *label) {
    double total_enc = g.t_enc_normalize + g.t_enc_build_dhc
                     + g.t_enc_table     + g.t_enc_stream;
    double total_dec = g.t_dec_build_dhc + g.t_dec_table + g.t_dec_stream;
    double total_bd  = g.t_bd_subchannels + g.t_bd_build_tree;

    printf("\n=== Profile: %s ===\n", label);

    if (total_enc > 0) {
        printf("  [ENCODE]  %.2f ms\n", total_enc * 1000.0);
        printf("    normalize      : %8.2f ms (%5.1f%%)\n",
               g.t_enc_normalize * 1000, g.t_enc_normalize / total_enc * 100);
        printf("    build_dhc      : %8.2f ms (%5.1f%%)\n",
               g.t_enc_build_dhc * 1000, g.t_enc_build_dhc / total_enc * 100);
        printf("    encode_table   : %8.2f ms (%5.1f%%)\n",
               g.t_enc_table * 1000, g.t_enc_table / total_enc * 100);
        printf("    encode_stream  : %8.2f ms (%5.1f%%)\n",
               g.t_enc_stream * 1000, g.t_enc_stream / total_enc * 100);
    }

    if (total_dec > 0) {
        printf("  [DECODE]  %.2f ms\n", total_dec * 1000.0);
        printf("    build_dhc      : %8.2f ms (%5.1f%%)\n",
               g.t_dec_build_dhc * 1000, g.t_dec_build_dhc / total_dec * 100);
        printf("    decode_table   : %8.2f ms (%5.1f%%)\n",
               g.t_dec_table * 1000, g.t_dec_table / total_dec * 100);
        printf("    decode_stream  : %8.2f ms (%5.1f%%)\n",
               g.t_dec_stream * 1000, g.t_dec_stream / total_dec * 100);
    }

    if (total_bd > 0 && g.n_bd_calls > 0) {
        printf("  [BUILD_DHC]  %llu calls, %.2f us/call, %.2f ms\n",
               (unsigned long long)g.n_bd_calls,
               total_bd * 1e6 / (double)g.n_bd_calls,
               total_bd * 1000.0);
        printf("    subchannels    : %8.2f ms (%5.1f%%)\n",
               g.t_bd_subchannels * 1000, g.t_bd_subchannels / total_bd * 100);
        printf("    build_tree     : %8.2f ms (%5.1f%%)\n",
               g.t_bd_build_tree * 1000, g.t_bd_build_tree / total_bd * 100);
    }

    printf("===========================\n\n");
}

#endif /* DHC_ENABLE_PROFILING */
