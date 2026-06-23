/**
 * @file    actor.h
 * @brief   Actor 模型 — 事件驱动的执行单元
 *
 * 每个 actor 独立消息队列 + handler。调度器遍历 actor_list 链表，
 * 对每个 actor 一次性处理完所有队列消息后再处理下一个。
 * Actor / 定时器从 mempool 分配，消息从小对象 slab 分配。
 * 大数据（>64B）由用户自管理。
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 * 2026-06-10     longboazhi   msg 改用 slab，新增 flags 支持大数据自管理
 */

#ifndef BM_ACTOR_H__
#define BM_ACTOR_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "bm_cfg.h"
#include "list.h"
#include "queue.h"

/* ---- 优先级 ---- */

#define BM_ACTOR_PRIO_NORMAL    0       /**< 普通优先级 */
#define BM_ACTOR_PRIO_HIGH      1       /**< 高优先级（预留，当前仅 NORMAL 生效） */

/* ---- 消息标志 ---- */

#define BM_MSG_FLAG_FROM_SLAB  0x01   /**< data 由 slab 分配，bm_msg_free 时自动释放 */

/* ---- 消息结构 ---- */

typedef struct bm_msg {
    bm_list_node_t node;       /**< 队列链表节点 */
    uint16_t       event_id;   /**< 事件 ID */
    uint16_t       len;        /**< 附加数据有效字节数 */
    uint8_t        flags;      /**< BM_MSG_FLAG_* */
    void          *data;       /**< 附加数据指针（≤64B 走 slab，>64B 用户自管理） */
} bm_msg_t;

/* ---- Actor 控制块 ---- */

typedef struct bm_actor {
    bm_list_node_t  sched_node;     /**< 调度链表节点 */
    bm_queue_t      queue;          /**< 消息队列 */
    uint16_t        id;             /**< 全局唯一 ID */
    uint8_t         high_priority;  /**< 高优先级标记（1=高，0=普通），预留双链表调度 */
    void          *user_data;       /**< 透传给 handler 的用户上下文指针 */
    void          (*handler)(void *user_data, bm_msg_t *msg);
} bm_actor_t;

/* ---- 模块初始化（供 bm_event 调用）---- */

/**
 * @brief 初始化 actor 模块（slab 分配器）
 */
void bm_actor_init(void);

/* ---- msg 分配 / 释放 ---- */

/**
 * @brief 分配消息
 *
 * msg 自身从 slab 分配。data ≤ 64B 时自动从 slab 分配并复制数据，
 * 设置 BM_MSG_FLAG_FROM_SLAB；data > 64B 时由用户自行管理，
 * 仅保存指针（不设置 BM_MSG_FLAG_FROM_SLAB）。
 *
 * @param event_id 事件 ID
 * @param data     附加数据指针（NULL = 无数据）
 * @param data_len 数据长度（0 = 无数据）
 * @return 消息指针，失败返回 NULL
 */
bm_msg_t *bm_msg_alloc(uint16_t event_id, const void *data, uint16_t data_len);

/**
 * @brief 释放消息
 *
 * 若 flags & BM_MSG_FLAG_FROM_SLAB 则释放 data，
 * 然后释放 msg 自身。用户自管理的 data 不会被释放。
 *
 * @param msg 消息指针
 */
void bm_msg_free(bm_msg_t *msg);

/* ---- Actor 创建 / 销毁 ---- */

/**
 * @brief 创建 actor（从 g_actor_slab 分配）
 * @param id            全局唯一 ID（0 ~ BM_ACTOR_POOL_SIZE-1）
 * @param high_priority 高优先级标记
 * @param handler       消息处理回调
 * @param user_data     透传给 handler 的用户上下文
 * @return actor 指针，失败返回 NULL
 */
bm_actor_t *bm_actor_create(uint16_t id, uint8_t high_priority,
                             void (*handler)(void *user_data, bm_msg_t *msg),
                             void *user_data);

/**
 * @brief 销毁 actor
 *
 * 从调度链表摘除后直接释放残余消息（不调用 handler）。
 * 携带 BM_MSG_FLAG_FROM_SLAB 的小数据自动释放，大数据由用户管理。
 * @param actor actor 指针
 */
void bm_actor_delete(bm_actor_t *actor);

/* ---- 消息发送 ---- */

/**
 * @brief 向 actor 发送消息
 * @param actor    actor 指针
 * @param event_id 事件 ID
 * @param data     附加数据
 * @param data_len 数据长度
 */
void bm_actor_send_msg(bm_actor_t *actor, uint16_t event_id,
                        const void *data, uint16_t data_len);

/**
 * @brief 按 ID 向 actor 发送消息
 * @param actor_id actor ID
 * @param event_id 事件 ID
 * @param data     附加数据
 * @param data_len 数据长度
 */
void bm_actor_send_msg_by_id(uint16_t actor_id, uint16_t event_id,
                           const void *data, uint16_t data_len);

/**
 * @brief 诊断信息打印
 */
void bm_actor_diagnose(void);

#ifdef __cplusplus
}
#endif

#endif /* BM_ACTOR_H__ */
