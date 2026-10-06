/**
 * @file    timer.c
 * @brief   软件定时器实现
 *
 * 到期流程（统一在 ISR）：
 *   减 1 → 到期 → remaining = reload → 回调 → 单次(reload==0)则摘除
 *
 * 清理职责：HW 在 ISR 回调后，SW 在主循环回调后。
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 * 2026-07-25     longbaozhi   add new interface 'void bm_timer_change_period(bm_timer_t *tmr, uint32_t new_period)'
 * 2026-08-06     ciscnc       add 4-byte alignment to pool buffers
 * 2026-10-06     longbaozhi   fix SW timer work_queue race (ISR push & main pop)
 * 2026-10-06     longbaozhi   fix bm_timer_delete UAF: purge pending work before free
 * 2026-10-06     longbaozhi   fix bm_timer_change_period: take effect also when stopped
 */

#include "timer.h"
#include "bm_port.h"
#include "bm_event.h"
#include "mempool.h"

/* ---- 内部类型 ---- */

typedef struct {
    bm_list_t   active;                             /**< 活跃定时器链表 */
#if BM_TIMER_SW_ENABLE
    bm_list_t   work_queue;                         /**< SW 定时器延期回调 FIFO 链表 */
#endif
} bm_timer_mgr_t;

static bm_timer_mgr_t g_timer_mgr;

static char g_timer_buf[sizeof(bm_timer_t) * BM_TIMER_POOL_SIZE] BM_ALIGNED(4);
static bm_mempool_t g_timer_pool;

static volatile uint32_t g_tick_count;

#if BM_TIMER_SW_ENABLE
static char g_timer_work_buf[sizeof(bm_timer_work_t) * BM_TIMER_POOL_SIZE] BM_ALIGNED(4);
static bm_mempool_t g_timer_work_pool;
#endif

/* ---- 初始化 ---- */

void bm_timer_init(void)
{
    g_tick_count = 0;

    bm_list_init(&g_timer_mgr.active);
    bm_mempool_init(&g_timer_pool, sizeof(bm_timer_t), BM_TIMER_POOL_SIZE, g_timer_buf);

#if BM_TIMER_SW_ENABLE
    bm_list_init(&g_timer_mgr.work_queue);
    bm_mempool_init(&g_timer_work_pool, sizeof(bm_timer_work_t), BM_TIMER_POOL_SIZE, g_timer_work_buf);
#endif

    BM_LOG("timer init pool=%d hw=%d sw=%d", BM_TIMER_POOL_SIZE,
           BM_TIMER_HW_ENABLE, BM_TIMER_SW_ENABLE);
}

/* ---- 创建 / 销毁 ---- */

bm_timer_t *bm_timer_create(uint8_t flags, uint32_t ticks, uint32_t reload,
                             void (*callback)(bm_timer_t *timer))
{
    bm_timer_t *tmr;

    if (callback == NULL) {
        return NULL;
    }

    tmr = bm_mempool_alloc(&g_timer_pool);
    if (tmr == NULL) {
        BM_LOG("timer alloc fail flags=0x%02x", flags);
        return NULL;
    }

    tmr->node.next  = NULL;
    tmr->remaining  = 0;
    tmr->reload     = reload;
    tmr->init_ticks = ticks;
    tmr->flags      = flags;
    tmr->callback   = callback;

    BM_LOG("timer create ticks=%u reload=%u type=%s", ticks, reload,
           (flags & BM_TIMER_FLAG_HW) ? "hw" : "sw");
    return tmr;
}

void bm_timer_delete(bm_timer_t *tmr)
{
    if (tmr == NULL) {
        return;
    }

    bm_timer_stop(tmr);

    /* 释放前清理 work_queue 中仍指向该定时器的待处理 work 项：否则定时器内存
       被释放后，bm_timer_process 后续解引用 W.timer 即为 UAF。stop 已将定时器
       移出 active，ISR 不会再为其创建新 work 项，此处一次扫描即可清除残留。 */
    uint32_t primask = bm_enter_critical();
    bm_list_node_t *node = g_timer_mgr.work_queue.head.next;
    while (node != NULL) {
        bm_list_node_t *next = node->next;
        bm_timer_work_t *work = BM_LIST_ENTRY(node, bm_timer_work_t, node);
        if (work->timer == tmr) {
            bm_list_remove(&g_timer_mgr.work_queue, node);
            bm_mempool_free(&g_timer_work_pool, work);
        }
        node = next;
    }
    bm_exit_critical(primask);

    bm_mempool_free(&g_timer_pool, tmr);
}

/* ---- 启动 / 停止 ---- */

void bm_timer_start(bm_timer_t *tmr)
{
    uint32_t primask;

    if (tmr == NULL || tmr->init_ticks == 0) {
        return;
    }

    bm_timer_stop(tmr);

    tmr->remaining = tmr->init_ticks;

    primask = bm_enter_critical();
    bm_list_push_back(&g_timer_mgr.active, &tmr->node);
    bm_exit_critical(primask);
}

void bm_timer_stop(bm_timer_t *tmr)
{
    uint32_t primask;

    if (tmr == NULL) {
        return;
    }

    primask = bm_enter_critical();
    if (tmr->remaining > 0) {
        bm_list_remove(&g_timer_mgr.active, &tmr->node);
    }
    tmr->remaining = 0;
    bm_exit_critical(primask);
}

void bm_timer_restart(bm_timer_t *tmr)
{
    bm_timer_start(tmr);
}

/* ---- 查询 ---- */

int bm_timer_is_active(const bm_timer_t *tmr)
{
    if (tmr == NULL) return 0;
    return tmr->remaining > 0;
}

uint32_t bm_timer_remaining(const bm_timer_t *tmr)
{
    if (tmr == NULL) return 0;
    return tmr->remaining;
}

uint32_t bm_tick_get(void)
{
    return g_tick_count;
}

/* ---- 其他操作 ---- */

void bm_timer_change_period(bm_timer_t *tmr, uint32_t new_period)
{
    if (tmr == NULL) return;
    if (new_period == 0) return;      /* 非法周期 */

    /* 无论当前运行/停止都先 stop（running 态从 active 摘除；stopped 态为 no-op），
       再原地更新周期并(重)启动。这样 stopped 态调用也能生效，可作为“改周期并保活”使用。 */
    bm_timer_stop(tmr);

    tmr->init_ticks = new_period;
    tmr->reload     = new_period;

    bm_timer_start(tmr);
}

/* ---- ISR：逐 tick 递减，到期 → 重载 → 回调 → 清理 ---- */

void bm_timer_tick(uint32_t inc)
{
    g_tick_count += inc;

    while (inc--) {
        bm_list_node_t *node;
        bm_list_node_t *next;

        bm_list_for_each_safe(node, next, &g_timer_mgr.active) {
            bm_timer_t *tmr = BM_LIST_ENTRY(node, bm_timer_t, node);

            if (tmr->remaining == 0) {
                continue;
            }

            tmr->remaining--;

            if (tmr->remaining == 0) {
                tmr->remaining = tmr->reload;

#if BM_TIMER_HW_ENABLE
                if (tmr->flags & BM_TIMER_FLAG_HW) {
                    /* HW：原地回调 + 立即清理 */
                    tmr->callback(tmr);
                    if (tmr->reload == 0) {
                        uint32_t primask = bm_enter_critical();
                        bm_list_remove(&g_timer_mgr.active, node);
                        bm_exit_critical(primask);
                    }
                } else
#endif
#if BM_TIMER_SW_ENABLE
                {
                    /* SW：post 回调副本到 work_queue（ISR 与主循环共享，需临界区保护） */
                    bm_timer_work_t *work;
                    uint32_t        primask;
                    work = (bm_timer_work_t *)bm_mempool_alloc(&g_timer_work_pool);
                    if (work != NULL) {
                        work->callback = tmr->callback;
                        work->timer    = tmr;
                        primask = bm_enter_critical();
                        bm_list_push_back(&g_timer_mgr.work_queue, &work->node);
                        bm_exit_critical(primask);
                    } else {
                        /* work slab 耗尽，单次定时器直接清理避免僵尸 */
                        if (tmr->reload == 0) {
                            primask = bm_enter_critical();
                            bm_list_remove(&g_timer_mgr.active, node);
                            bm_exit_critical(primask);
                        }
                    }
                }
#else
                {
                    /* 降级为原地回调 */
                    tmr->callback(tmr);
                    if (tmr->remaining == 0) {
                        bm_list_remove(&g_timer_mgr.active, node);
                    }
                }
#endif
            }
        }
    }
}

/* ---- 主循环：消费 work_queue，回调后清理 ---- */

void bm_timer_process(void)
{
#if BM_TIMER_SW_ENABLE
    bm_list_node_t *node;

    /* work_queue 由 ISR 入队、主循环出队，必须用临界区保护 pop，否则会丢节点/链表损坏 */
    while (1) {
        uint32_t primask = bm_enter_critical();
        node = bm_list_pop_front(&g_timer_mgr.work_queue);
        bm_exit_critical(primask);

        if (node == NULL) {
            break;
        }

        bm_timer_work_t *work = BM_LIST_ENTRY(node, bm_timer_work_t, node);
        bm_timer_t      *tmr  = work->timer;

        work->callback(tmr);

        /* 仅单次定时器（reload==0）需要在此摘除；周期定时器保持活跃。
           用 reload 判定可避免“stop 时已有未消费的 work 项”被重复摘除（list.c:81 断言） */
        if (tmr->reload == 0) {
            primask = bm_enter_critical();
            bm_list_remove(&g_timer_mgr.active, &tmr->node);
            bm_exit_critical(primask);
        }

        bm_mempool_free(&g_timer_work_pool, work);
    }
#endif
}

/* ---- 诊断 ---- */

void bm_timer_diagnose(void)
{
    BM_LOG("timer used=%u total=%u",
           (unsigned)(BM_TIMER_POOL_SIZE - g_timer_pool.free_count),
           (unsigned)BM_TIMER_POOL_SIZE);
}
