/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_async_io.c
 * @brief 跨平台异步 I/O 实现。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 本文件提供两个后台线程组件:
 *   - AsyncWriter : 单槽、顺序落盘。主线程 submit → worker fwrite
 *   - AsyncReader : 双缓冲预取。   主线程 request → worker fread
 *
 * 设计目标:
 *   1) 跨平台: Win32 Event / pthread cond+mutex 一套抽象封装
 *   2) 极简同步: 一对 auto-reset event 组成生产-消费握手
 *   3) 错误可见: 初始化失败严格回滚, I/O 错误显式上报
 *   4) 内存序清晰: stop/io_err 用原子抽象层, 不再依赖 event 隐式同步
 *
 * 使用契约:
 *   - init 返回 -1 时, 结构体保持"未初始化"状态, 禁止再调 close
 *   - init 返回 0 时, 必须配对调用一次 close
 *   - submit / request 在 close 之后调用属于 UB
 */

#include "dhc_async_io.h"
#include <string.h>

/* =================================================================
 * Part 1: DhcEvent — 平台无关的 auto-reset 事件
 * -----------------------------------------------------------------
 * 语义等价于容量 1 的信号量:
 *   - wait  : 若已 signaled 则立即返回并清零; 否则阻塞
 *   - signal: 置为 signaled; 若有等待者则唤醒一个
 *
 * event_init / event_destroy 全部返回 int:
 *   0  成功
 *   -1 底层原语创建失败 (Win32 CreateEvent NULL / pthread 返回非 0)
 * ================================================================= */

static int event_init(DhcEvent *e, int initial_signaled)
{
#if DHC_ASYNC_WIN32
    e->h = CreateEvent(NULL, FALSE, initial_signaled ? TRUE : FALSE, NULL);
    return e->h ? 0 : -1;
#else
    /* pthread_*_init 成功返回 0, 失败返回 errno */
    if (pthread_mutex_init(&e->mu, NULL) != 0) {
        return -1;
    }
    if (pthread_cond_init(&e->cv, NULL) != 0) {
        pthread_mutex_destroy(&e->mu);
        return -1;
    }
    e->signaled = initial_signaled ? 1 : 0;
    return 0;
#endif
}

static void event_wait(DhcEvent *e)
{
#if DHC_ASYNC_WIN32
    WaitForSingleObject(e->h, INFINITE);
#else
    pthread_mutex_lock(&e->mu);
    while (!e->signaled) {
        pthread_cond_wait(&e->cv, &e->mu);
    }
    e->signaled = 0;   /* auto-reset */
    pthread_mutex_unlock(&e->mu);
#endif
}

static void event_signal(DhcEvent *e)
{
#if DHC_ASYNC_WIN32
    SetEvent(e->h);
#else
    pthread_mutex_lock(&e->mu);
    e->signaled = 1;
    pthread_cond_signal(&e->cv);
    pthread_mutex_unlock(&e->mu);
#endif
}

static void event_destroy(DhcEvent *e)
{
#if DHC_ASYNC_WIN32
    if (e->h) { CloseHandle(e->h); e->h = NULL; }
#else
    pthread_mutex_destroy(&e->mu);
    pthread_cond_destroy(&e->cv);
#endif
}

/* =================================================================
 * Part 2: DhcThread — 平台无关的线程创建/回收
 * -----------------------------------------------------------------
 * thread_start 返回 0/-1, 失败时 t 内部无残留句柄, 调用方无需 join
 * ================================================================= */

#if DHC_ASYNC_WIN32
typedef DWORD (WINAPI *dhc_thread_fn)(LPVOID);
static int thread_start(DhcThread *t, dhc_thread_fn fn, void *arg) {
    t->h = CreateThread(NULL, 0, fn, arg, 0, NULL);
    return t->h ? 0 : -1;
}
static void thread_join(DhcThread *t) {
    WaitForSingleObject(t->h, INFINITE);
    CloseHandle(t->h);
    t->h = NULL;
}
#else
typedef void *(*dhc_thread_fn)(void*);
static int thread_start(DhcThread *t, dhc_thread_fn fn, void *arg) {
    return pthread_create(&t->t, NULL, fn, arg) == 0 ? 0 : -1;
}
static void thread_join(DhcThread *t) {
    pthread_join(t->t, NULL);
}
#endif

/* =================================================================
 * Part 3: 平台无关的线程入口签名宏
 * ================================================================= */
#if DHC_ASYNC_WIN32
  #define DHC_THREAD_RET     DWORD WINAPI
  #define DHC_THREAD_RETVAL  0
#else
  #define DHC_THREAD_RET     void *
  #define DHC_THREAD_RETVAL  NULL
#endif

/* =================================================================
 * Part 4: AsyncWriter — 单槽异步写
 * -----------------------------------------------------------------
 * 握手协议:
 *   evt_ready: 主线程 submit 后 signal, worker 消费
 *   evt_done : worker 写完后 signal, 主线程等待下一次可提交
 *
 * 状态标志 (均为 dhc_atomic_int, 保证跨线程可见):
 *   stop   : 主线程置 1 → worker 退出循环
 *   io_err : worker 置 1 → 主线程 submit/close 时可感知
 * ================================================================= */

/* Worker 主循环: 等提交 → 写盘 → 回信 → 循环 */
static DHC_THREAD_RET async_writer_thread(void *arg)
{
    AsyncWriter *aw = (AsyncWriter*)arg;

    for (;;) {
        event_wait(&aw->evt_ready);

        /* 停止信号: 优先级最高, 保证 close 能确定性退出 */
        if (dhc_atomic_int_load(&aw->stop)) {
            break;
        }

        /* 执行写. 短写 = 错误 (stdio 语义), 记录以便主线程感知.
         * 不立刻退出循环: 让 close 走完整个握手, 避免死锁. */
        size_t n = fwrite(aw->job.buf, 1, aw->job.len, aw->fout);
        if (n != aw->job.len) {
            dhc_atomic_int_store(&aw->io_err, 1);
        }

        event_signal(&aw->evt_done);
    }
    return DHC_THREAD_RETVAL;
}

/* 初始化: 严格按"事件 → 事件 → 线程"顺序构造, 任一失败反序回滚.
 * 返回 0 成功 / -1 失败. 失败时 aw 保持未初始化, 禁止再 close. */
int dhc_async_writer_init(AsyncWriter *aw, FILE *fout)
{
    if (!aw || !fout) return -1;

    /* 标量字段先清零/赋值, 保证 worker 一启动看到一致视图 */
    memset(aw, 0, sizeof(*aw));
    aw->fout = fout;
    dhc_atomic_int_init(&aw->stop,   0);
    dhc_atomic_int_init(&aw->io_err, 0);

    /* 1. evt_ready: 初始未 signaled, worker 阻塞等提交 */
    if (event_init(&aw->evt_ready, 0) < 0) {
        return -1;
    }
    /* 2. evt_done: 初始 signaled, 首次 submit 可直通 */
    if (event_init(&aw->evt_done, 1) < 0) {
        event_destroy(&aw->evt_ready);
        return -1;
    }
    /* 3. 后台线程 (最后启动: 上面两个 event 必须已就绪) */
    if (thread_start(&aw->thread, async_writer_thread, aw) < 0) {
        event_destroy(&aw->evt_ready);
        event_destroy(&aw->evt_done);
        return -1;
    }
    return 0;
}

/* 提交一次写. 返回 0 成功 / -1 表示此前有 I/O 错误 (调用方应中止).
 * 即便返回 -1, 本次数据也不会被写入, 允许上层立即 close. */
int dhc_async_writer_submit(AsyncWriter *aw, uint8_t *buf, size_t len)
{
    /* 等上一次写完成 */
    event_wait(&aw->evt_done);

    /* 若 worker 已报错, 拒绝新提交 (但不改变 evt 状态, close 依然能走) */
    if (dhc_atomic_int_load(&aw->io_err)) {
        /* 复位 evt_done, 让 close 里的 wait 不会重复消费到同一 signal.
         * 注意: 这里不能 signal evt_ready, 否则 worker 会读到空 job. */
        event_signal(&aw->evt_done);
        return -1;
    }

    aw->job.buf = buf;
    aw->job.len = len;
    event_signal(&aw->evt_ready);
    return 0;
}

/* 关闭 writer: 等 pending 写完成 → 停 worker → join → 释放资源.
 * 返回 0 全部正常 / -1 存在 I/O 错误 (数据可能未完整落盘). */
int dhc_async_writer_close(AsyncWriter *aw)
{
    /* 1. 确保上一次 fwrite 已完成 (可能刚提交, 也可能空闲) */
    event_wait(&aw->evt_done);

    /* 2. 通知 worker 退出 */
    dhc_atomic_int_store(&aw->stop, 1);
    event_signal(&aw->evt_ready);

    /* 3. 等 worker 退出后, 才能安全销毁事件 */
    thread_join(&aw->thread);
    event_destroy(&aw->evt_ready);
    event_destroy(&aw->evt_done);

    /* 4. 返回累积的 I/O 错误状态 */
    return dhc_atomic_int_load(&aw->io_err) ? -1 : 0;
}

/* =================================================================
 * Part 5: AsyncReader — 双缓冲异步预读
 * -----------------------------------------------------------------
 * 双缓冲索引:
 *   fetch_idx   : worker 下一次 fread 写入的 buf 下标
 *   consume_idx : 主线程 wait 后取到的 buf 下标
 *   每完成一轮 request/wait, 两个索引各翻转一次, 实现乒乓.
 *
 * 状态标志:
 *   stop   : 主线程置 1 → worker 退出
 *   io_err : worker 遇 ferror 置 1 (纯 EOF 不算错误, 由长度不匹配上报)
 * ================================================================= */

/* Worker 主循环: 等请求 → 读盘 → 回信 → 循环 */
static DHC_THREAD_RET async_reader_thread(void *arg)
{
    AsyncReader *ar = (AsyncReader*)arg;

    for (;;) {
        event_wait(&ar->evt_go);

        if (dhc_atomic_int_load(&ar->stop)) {
            break;
        }

        /* 读入到 fetch_idx 指向的缓冲区.
         * fetch_idx 在主线程 wait 中翻转, evt_go 提供 happens-before. */
        ar->job.buf = ar->bufs[ar->fetch_idx];
        if (ar->job.want > ar->bufs_cap) {
            ar->job.got = 0;
            dhc_atomic_int_store(&ar->io_err, 1);
            event_signal(&ar->evt_ready);
            continue;
        }
        ar->job.got = fread(ar->job.buf, 1, ar->job.want, ar->fin);

        /* 区分 EOF (合法) vs 真错误 (记录).
         * ferror 是本线程内 stdio 状态, 无需原子. */
        if (ar->job.got != ar->job.want && ferror(ar->fin)) {
            dhc_atomic_int_store(&ar->io_err, 1);
        }

        event_signal(&ar->evt_ready);
    }
    return DHC_THREAD_RETVAL;
}

/* 缓冲由文件工作区持有。线程结束前，调用者不能释放或重用这两段内存。 */
int dhc_async_reader_init(AsyncReader *ar, FILE *fin, size_t cap,
                          uint8_t *first, uint8_t *second)
{
    if (!ar || !fin || !cap || !first || !second) return -1;
    const uintptr_t a = (uintptr_t)first, b = (uintptr_t)second;
    if ((a < b ? b - a : a - b) < cap) return -1;
    memset(ar, 0, sizeof(*ar));
    ar->fin = fin;
    ar->bufs_cap = cap;
    ar->bufs[0] = first;
    ar->bufs[1] = second;
    dhc_atomic_int_init(&ar->stop, 0);
    dhc_atomic_int_init(&ar->io_err, 0);
    if (event_init(&ar->evt_go, 0) < 0) return -1;
    if (event_init(&ar->evt_ready, 0) < 0) {
        event_destroy(&ar->evt_go);
        return -1;
    }
    if (thread_start(&ar->thread, async_reader_thread, ar) < 0) {
        event_destroy(&ar->evt_go);
        event_destroy(&ar->evt_ready);
        return -1;
    }
    return 0;
}

/* 请求预读 want 字节. want 必须 <= 初始化时的 cap.
 * 调用方保证同一时刻最多一个 request 未被 wait 消费. */
void dhc_async_reader_request(AsyncReader *ar, size_t want)
{
    ar->job.want = want;
    event_signal(&ar->evt_go);
}

/* 等待预读完成, 返回缓冲区指针 + 实际读到的字节数.
 * *io_err_out 可选, 传 NULL 表示不关心错误细节 (仅靠 got != want 判定).
 * evt_ready 的 signal/wait 天然提供 happens-before, 因此后续对索引和
 * job 字段的读取不需要额外的原子操作. */
uint8_t *dhc_async_reader_wait(AsyncReader *ar, size_t *got_out, int *io_err_out)
{
    event_wait(&ar->evt_ready);

    uint8_t *buf = ar->bufs[ar->consume_idx];
    if (got_out)    *got_out    = ar->job.got;
    if (io_err_out) *io_err_out = dhc_atomic_int_load(&ar->io_err);

    /* 翻转乒乓索引:
     *   下次 worker 用另一块 buf (fetch_idx^=1);
     *   下次主线程从另一块 buf 取 (consume_idx^=1). */
    ar->consume_idx ^= 1;
    ar->fetch_idx   ^= 1;
    return buf;
}

/* 关闭 reader: 通知 stop → join → 销毁事件 → 归还缓冲.
 * 返回 0 全部正常 / -1 存在未上报的 I/O 错误. */
int dhc_async_reader_close(AsyncReader *ar)
{
    dhc_atomic_int_store(&ar->stop, 1);
    event_signal(&ar->evt_go);
    thread_join(&ar->thread);

    event_destroy(&ar->evt_go);
    event_destroy(&ar->evt_ready);

    ar->bufs[0] = ar->bufs[1] = NULL;

    return dhc_atomic_int_load(&ar->io_err) ? -1 : 0;
}
