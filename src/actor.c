/**
 * @file    actor.c
 * @brief   Actor 实现 — 创建、销毁、消息发送
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 * 2026-08-06     ciscnc       add 4-byte alignment to pool buffers
 */

#include "actor.h"
#include "bm_event.h"
#include "mempool.h"
#include "slab.h"
#include "bm_port.h"
#include <string.h>

/* ---- Actor 内存池（固定大小对象，用 mempool）---- */

static char g_actor_buf[sizeof(bm_actor_t) * BM_ACTOR_POOL_SIZE] BM_ALIGNED(4);
static bm_mempool_t g_actor_pool;

/* ---- 初始化 ---- */

void bm_actor_init(void)
{
    bm_mempool_init(&g_actor_pool, sizeof(bm_actor_t), BM_ACTOR_POOL_SIZE, g_actor_buf);
    bm_slab_init();

    BM_LOG("actor init pool=%d slab=%dB",
           BM_ACTOR_POOL_SIZE, BM_SLAB_POOL_SIZE);
}

/* ---- msg 分配 / 释放 ---- */

bm_msg_t *bm_msg_alloc(uint16_t event_id, const void *data, uint16_t data_len)
{
    bm_msg_t *msg;

    msg = (bm_msg_t *)bm_slab_alloc(sizeof(bm_msg_t));
    if (msg == NULL) {
        BM_LOG("msg alloc fail event=%d len=%d", event_id, data_len);
        return NULL;
    }

    msg->event_id = event_id;
    msg->data     = NULL;
    msg->len      = 0;
    msg->flags    = 0;

    if (data_len > 0 && data != NULL) {
        if (data_len <= 64) {
            /* 小数据：slab 分配并复制 */
            msg->data = bm_slab_alloc(data_len);
            if (msg->data == NULL) {
                BM_LOG("msg data alloc fail len=%d", data_len);
                bm_slab_free(msg);
                return NULL;
            }
            memcpy(msg->data, data, data_len);
            msg->len = data_len;
            msg->flags = BM_MSG_FLAG_FROM_SLAB;
        } else {
            /* 大数据：用户自管理，框架只保存指针。
             * const cast 是设计选择：接收方可通过 msg->data 修改数据，
             * 发送方应确保数据在消息处理期间有效且可写（若接收方需写入）。 */
            msg->data = (void *)data;
            msg->len  = data_len;
            /* flags=0，bm_msg_free 不会释放 data */
        }
    }

    return msg;
}

void bm_msg_free(bm_msg_t *msg)
{
    if (msg == NULL) {
        return;
    }

    /* 仅释放框架从 slab 分配的数据，用户自管理的 data 不释放 */
    if (msg->data != NULL && (msg->flags & BM_MSG_FLAG_FROM_SLAB)) {
        bm_slab_free(msg->data);
    }

    bm_slab_free(msg);
}

/* ---- Actor 创建 ---- */

bm_actor_t *bm_actor_create(uint16_t id, uint8_t high_priority,
                             void (*handler)(void *user_data, bm_msg_t *msg),
                             void *user_data)
{
    bm_actor_t *actor;
    uint32_t    primask;

    if (id >= BM_ACTOR_POOL_SIZE || handler == NULL) {
        return NULL;
    }
    BM_ASSERT(g_actor_sched.actor_table[id] == NULL);  /* 重复 ID 注册是框架使用错误 */

    actor = (bm_actor_t *)bm_mempool_alloc(&g_actor_pool);
    if (actor == NULL) {
        BM_LOG("actor alloc fail id=%d", id);
        return NULL;
    }

    actor->id            = id;
    actor->high_priority = high_priority;
    actor->handler       = handler;
    actor->user_data     = user_data;
    actor->sched_node.next = NULL;
    bm_queue_init(&actor->queue);

    /* 注册 ID 查找表 + 加入调度链表 */
    primask = bm_enter_critical();
    g_actor_sched.actor_table[id] = actor;
    bm_list_push_back(&g_actor_sched.actor_list, &actor->sched_node);
    bm_exit_critical(primask);

    BM_LOG("actor create id=%d priority=%s", id,
           high_priority ? "high" : "normal");
    return actor;
}

/* ---- Actor 销毁（直接释放残余消息）---- */

void bm_actor_delete(bm_actor_t *actor)
{
    bm_list_node_t *node;
    bm_msg_t       *msg;
    uint32_t        primask;
    unsigned int    processed;

    if (actor == NULL) {
        return;
    }

    BM_LOG("actor delete id=%d", actor->id);

    /* 先从调度链表中摘除，防止 dispatch 再次调度到本 actor */
    primask = bm_enter_critical();

    bm_list_remove(&g_actor_sched.actor_list, &actor->sched_node);

    if (actor->id < BM_ACTOR_POOL_SIZE) {
        g_actor_sched.actor_table[actor->id] = NULL;
    }

    bm_exit_critical(primask);

    /* 直接释放队列中所有残余消息（销毁阶段无需再分发给 handler）。
     *
     * 注意 1：ISR 不应在 drain 期间向本 actor 发消息（通过直接指针），
     * 否则 processed 偏高，pending_msgs 可能下溢。在 bm_actor_delete 调用前
     * 应确保 ISR 已停止对本 actor 的消息投递。
     *
     * 注意 2：消息携带的大数据（>64B，flags=0）由用户管理生命周期，
     * bm_msg_free 不会释放其 data，如有残留应视为用户侧泄漏。 */
    processed = 0;
    for (;;) {
        node = bm_queue_get(&actor->queue);
        if (node == NULL) {
            break;
        }
        msg = BM_LIST_ENTRY(node, bm_msg_t, node);

        /* 检测并告警：用户自管理的大数据残留 */
        if (msg->data != NULL && !(msg->flags & BM_MSG_FLAG_FROM_SLAB)) {
            BM_LOG("actor delete id=%d orphaned user data len=%d", actor->id, msg->len);
        }

        bm_msg_free(msg);
        processed++;
    }

    if (processed > 0) {
        primask = bm_enter_critical();
        g_actor_sched.pending_msgs -= (uint16_t)processed;
        bm_exit_critical(primask);
    }

    /* 置空 handler 标记已销毁，dispatch 中检查此字段防 UAF */
    actor->handler = NULL;
    bm_mempool_free(&g_actor_pool, actor);
}

/* ---- 消息发送 ---- */

void bm_actor_send_msg(bm_actor_t *actor, uint16_t event_id,
                        const void *data, uint16_t data_len)
{
    bm_msg_t  *msg;
    uint32_t   primask;

    if (actor == NULL) {
        return;
    }

    msg = bm_msg_alloc(event_id, data, data_len);
    if (msg == NULL) {
        BM_LOG("send fail actor=%d event=%d len=%d", actor->id, event_id, data_len);
        return;
    }

    primask = bm_enter_critical();
    bm_queue_put(&actor->queue, &msg->node);
    g_actor_sched.pending_msgs++;
    bm_exit_critical(primask);
}

void bm_actor_send_msg_by_id(uint16_t actor_id, uint16_t event_id,
                           const void *data, uint16_t data_len)
{
    bm_actor_t *actor;
    uint32_t    primask;

    if (actor_id >= BM_ACTOR_POOL_SIZE) {
        return;
    }

    primask = bm_enter_critical();
    actor = g_actor_sched.actor_table[actor_id];
    bm_exit_critical(primask);

    /*
     * 注意：actor 指针退出临界区后可能被 ISR 中的 bm_actor_delete 置为无效。
     * 避免在 HW 定时器回调（ISR 上下文）中删除 Actor；
     * SW 定时器回调运行于主循环，不存在此抢占窗口。
     */
    if (actor != NULL) {
        bm_actor_send_msg(actor, event_id, data, data_len);
    }
}

/* ---- 诊断 ---- */

void bm_actor_diagnose(void)
{
    BM_LOG("actor used=%u total=%u",
           (unsigned)(BM_ACTOR_POOL_SIZE - g_actor_pool.free_count),
           (unsigned)BM_ACTOR_POOL_SIZE);
}
