/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_async_io.h
 * @brief 跨平台异步 I/O。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 支持: Windows (WinAPI) / POSIX (pthread)
 *
 * 使用范式 (AsyncReader):
 *   AsyncReader ar;
 *   dhc_async_reader_init(&ar, fin, block_cap, first, second);
 *   dhc_async_reader_request(&ar, first_size);
 *   for (b = 0; b < n; b++) {
 *       size_t got;
 *       int    err = 0;
 *       uint8_t *cur = dhc_async_reader_wait(&ar, &got, &err);
 *       if (err) { ... 处理 I/O 错误 ... }
 *       if (b + 1 < n) dhc_async_reader_request(&ar, next_size);
 *       process(cur, got);
 *   }
 *   dhc_async_reader_close(&ar);
 *
 * 使用范式 (AsyncWriter):
 *   AsyncWriter aw;
 *   dhc_async_writer_init(&aw, fout);
 *   for (...) {
 *       compress into out_bufs[pp];
 *       if (dhc_async_writer_submit(&aw, out_bufs[pp], len) < 0) {
 *           ... 处理 I/O 错误 ...
 *       }
 *       pp ^= 1;
 *   }
 *   if (dhc_async_writer_close(&aw) < 0) { ... flush 阶段错误 ... }
 *
 * 契约:
 *   - init 返回 -1 时, 结构体保持"未初始化", 禁止再调 close
 *   - init 返回  0 时, 必须配对调用一次 close
 *   - submit / request 在 close 之后调用属于 UB
 */

#ifndef DHC_ASYNC_IO_H
#define DHC_ASYNC_IO_H

#include <stdio.h>
#include <stdint.h>
#include <stddef.h>

/* ---- 平台检测 ---- */
#if defined(_WIN32)
  #define DHC_ASYNC_WIN32 1
  #include <windows.h>
#elif defined(__unix__) || defined(__APPLE__)
  #define DHC_ASYNC_POSIX 1
  #include <pthread.h>
#else
  #error "AsyncIO: unsupported platform"
#endif

/* ===================================================================
 * 极简原子抽象 (内联, 不新增文件)
 * -------------------------------------------------------------------
 * 只提供本项目需要的 3 个操作: 初始化 / release store / acquire load.
 * 后端优先级:
 *   1) C11 <stdatomic.h>       — 现代 GCC/Clang, VS 2022 17.5+
 *   2) GCC/Clang __atomic 内建 — 老版本 GCC/Clang
 *   3) Win32 Interlocked       — MSVC 无 C11 原子时兜底
 * =================================================================== */
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L \
    && !defined(__STDC_NO_ATOMICS__)
  /* ---- 后端 1: C11 stdatomic ---- */
  #include <stdatomic.h>
  typedef _Atomic int dhc_atomic_int;
  #define dhc_atomic_int_init(p, v) \
      atomic_store_explicit((p), (v), memory_order_relaxed)
  #define dhc_atomic_int_store(p, v) \
      atomic_store_explicit((p), (v), memory_order_release)
  #define dhc_atomic_int_load(p) \
      atomic_load_explicit((p), memory_order_acquire)

#elif defined(__GNUC__) || defined(__clang__)
  /* ---- 后端 2: GCC/Clang __atomic 内建 ---- */
  typedef volatile int dhc_atomic_int;
  #define dhc_atomic_int_init(p, v)  __atomic_store_n((p), (v), __ATOMIC_RELAXED)
  #define dhc_atomic_int_store(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
  #define dhc_atomic_int_load(p)     __atomic_load_n((p),        __ATOMIC_ACQUIRE)

#elif defined(_WIN32)
  /* ---- 后端 3: Win32 Interlocked (MSVC 兜底) ----
   * InterlockedExchange 天然带全内存屏障, 满足 release 语义;
   * 读侧用 volatile 读 + MemoryBarrier 组合模拟 acquire. */
  typedef volatile LONG dhc_atomic_int;
  #define dhc_atomic_int_init(p, v)  ((void)(*(p) = (LONG)(v)))
  #define dhc_atomic_int_store(p, v) ((void)InterlockedExchange((p), (LONG)(v)))
  static __forceinline int dhc_atomic_int_load_impl(dhc_atomic_int *p) {
      LONG v = *p;
      MemoryBarrier();
      return (int)v;
  }
  #define dhc_atomic_int_load(p)     dhc_atomic_int_load_impl(p)

#else
  #error "No atomic backend available for this compiler"
#endif

/* =================================================================
 * DhcEvent — 内部事件原语 (auto-reset)
 * ================================================================= */
typedef struct {
#if DHC_ASYNC_WIN32
    HANDLE          h;
#else
    pthread_mutex_t mu;
    pthread_cond_t  cv;
    int             signaled;
#endif
} DhcEvent;

/* =================================================================
 * DhcThread — 线程句柄
 * ================================================================= */
typedef struct {
#if DHC_ASYNC_WIN32
    HANDLE    h;
#else
    pthread_t t;
#endif
} DhcThread;

/* =================================================================
 * AsyncWriter — 单槽异步顺序写
 * -----------------------------------------------------------------
 * 主线程 submit → worker fwrite → 主线程下一次 submit 前 wait
 * stop / io_err 为原子, 跨线程可见; 内部 job 只在握手窗口内被访问,
 * 不需要原子保护.
 * ================================================================= */
typedef struct {
    FILE            *fout;
    dhc_atomic_int   stop;
    dhc_atomic_int   io_err;
    DhcEvent         evt_ready;
    DhcEvent         evt_done;
    DhcThread        thread;
    struct {
        uint8_t *buf;
        size_t   len;
    } job;
} AsyncWriter;

/* =================================================================
 * AsyncReader — 双缓冲异步预读
 * -----------------------------------------------------------------
 * 主线程 request → worker fread 到 bufs[fetch_idx]
 *                → 主线程 wait 后取 bufs[consume_idx]
 * 每轮结束两个索引各翻转, 实现乒乓.
 * ================================================================= */
typedef struct {
    FILE            *fin;
    dhc_atomic_int   stop;
    dhc_atomic_int   io_err;
    DhcEvent         evt_go;
    DhcEvent         evt_ready;
    DhcThread        thread;
    uint8_t         *bufs[2];
    size_t           bufs_cap;
    int              fetch_idx;
    int              consume_idx;
    struct {
        uint8_t *buf;
        size_t   want;
        size_t   got;
    } job;
} AsyncReader;

/* =================================================================
 * 对外 API
 *   init   : 返回 0 成功 / -1 失败 (失败后禁止再调 close)
 *   submit : 返回 0 成功 / -1 writer 已积累 I/O 错误
 *   close  : 返回 0 成功 / -1 期间有 I/O 错误 (数据可能未完整落盘)
 *   wait   : io_err_out 可传 NULL 表示不关心细节
 * ================================================================= */
/** 绑定已打开的输出流，启动单槽写线程。成功后必须关闭一次。 */
int dhc_async_writer_init(AsyncWriter *aw, FILE *fout);
/** 等待上次提交完成后借用 buf 的 len 字节，直到下次提交返回或关闭。 */
int dhc_async_writer_submit(AsyncWriter *aw, uint8_t *buf, size_t len);
/** 完成待写任务并回收线程，不关闭 fout。延迟写错误返回 -1。 */
int dhc_async_writer_close(AsyncWriter *aw);

/** 借用 fin 和两个不重叠的 cap 字节读缓冲，直到读线程关闭。 */
int dhc_async_reader_init(AsyncReader *ar, FILE *fin, size_t cap,
                          uint8_t *first, uint8_t *second);
/** 提交一次不超过 cap 字节的预读。上次请求必须已由 wait 消费。 */
void dhc_async_reader_request(AsyncReader *ar, size_t want);
/** 返回内部缓冲，至下一次 wait 或关闭前有效。两个输出参数可为 NULL。 */
uint8_t *dhc_async_reader_wait(AsyncReader *ar, size_t *got_out, int *io_err_out);
/** 停止预读线程并归还缓冲，不关闭 fin。读取错误返回 -1。 */
int dhc_async_reader_close(AsyncReader *ar);

#endif /* DHC_ASYNC_IO_H */
