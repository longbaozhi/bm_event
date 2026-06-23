# 设计文档

## 1. 概述

面向 Cortex-M 裸机的轻量级事件驱动框架。核心理念：所有功能单元建模为 Actor，通过消息投递通信，调度器遍历链表分发事件。

## 2. Actor 模型

每个 actor 拥有独立 FIFO 消息队列和处理回调。actor 之间无共享状态，仅通过消息通信。

**调度机制**：单一链表串联所有 actor。调度器遍历链表，对每个 actor **一次性处理完其 queue 中所有消息**后再处理下一个 actor。`high_priority` 字段预留后续双链表（高/低优先级）调度扩展。

**消息投递**：调用 `bm_actor_send_msg()` 传入 event_id 和数据指针，框架从 slab 自动分配 `bm_msg_t`。小数据（≤64B）从 slab 分配并拷贝，设置 `BM_MSG_FLAG_FROM_SLAB`；大数据（>64B）仅保存指针，由用户管理生命周期。`bm_actor_send_msg` 内部临界区保护队列插入与 `pending_msgs` 计数更新。

**调度分发**：`bm_event_dispatch()` 中 `bm_queue_get` 与 `pending_msgs` 递减在同一临界区内，防 ISR 并发投递竞态。每条消息由 handler 处理后在临界区外 `bm_msg_free` 归还。

**Actor 销毁**：`bm_actor_delete` 先从调度链表和 ID 查找表摘除，再逐条释放残余消息（不调 handler）。携带 `BM_MSG_FLAG_FROM_SLAB` 的小数据自动释放，未标记的大数据告警后跳过，由用户负责。销毁后置 `handler=NULL`，dispatch 内层循环检查此标记安全退出（防 use-after-free）。

**回调签名**：
```c
void handler(void *user_data, bm_msg_t *msg)
{
    switch (msg->event_id) {
        case EVENT_1: break;
        // ...
    }
}
```

## 3. 消息结构

```c
typedef struct bm_msg {
    bm_list_node_t node;     // 队列链表节点
    uint16_t       event_id; // 事件 ID
    uint16_t       len;      // 附加数据有效字节数
    uint8_t        flags;    // BM_MSG_FLAG_FROM_SLAB：data 由 slab 分配
    void          *data;     // 附加数据指针（≤64B slab 分配，>64B 用户管理）
} bm_msg_t;
```

## 4. 定时器

倒计数模型，每个定时器维护独立的 `remaining` 字段。tick ISR 逐 tick 递减（每次减 1）。

**到期处理流程**（统一在 ISR 中）：
1. `remaining--`
2. 到期 (`remaining == 0`) → 先重载：`remaining = reload`
3. 执行回调：
   - HW 定时器 (`BM_TIMER_FLAG_HW`)：原地回调 + 回调后立即清理
   - SW 定时器（`BM_TIMER_FLAG_SW`，即未设 `BM_TIMER_FLAG_HW`）：复制回调副本 post 到 work_queue FIFO，清理推迟到主循环
4. HW 回调后 / SW 主循环回调后：检查 `remaining == 0` → 从 active 链表清理（单次定时器）

**SW work slab 耗尽**：当 `bm_slab_alloc(&g_timer_work_slab)` 返回 NULL 时，单次定时器在 ISR 中直接 `bm_list_remove` 清理避免僵尸，同时输出 `BM_LOG`。

**重装载机制**：`reload` 值控制：
- `reload == 0`：单次定时器，到期后 remaining=0，回调后立即清理
- `reload > 0`：周期定时器，到期后 remaining=reload，回调后继续运行

**定时器标志**：
```c
#define BM_TIMER_FLAG_SW  0x00  // 软件定时器（主循环延迟回调）
#define BM_TIMER_FLAG_HW  0x01  // 硬件定时器（ISR 原地回调）
```

**模式裁剪**：
| 宏 | 默认 | 说明 |
|---|---|---|
| `BM_TIMER_HW_ENABLE` | 1 | 硬件定时器，关掉后 ISR 原地回调代码不编译 |
| `BM_TIMER_SW_ENABLE` | 1 | 软件定时器，关掉后 work_queue、work_slab、timer_process 不编译 |

**主循环** (`bm_timer_process`)：仅消费 work_queue FIFO（`bm_list_pop_front`），执行回调副本，检查 cleanup，`bm_slab_free` 归还 work 项。

## 5. 内存管理

框架使用两层分配器：

**Mempool** — 固定大小对象池，空闲对象自身首字串联为 free list。O(1) 分配/释放，临界区保护。调试模式（`BM_ASSERT_ENABLE`）下释放时写入魔数 `0xDEADBEEF`，分配时检查以检测双重释放。用于 actor / timer 等编译期大小确定的固定结构体。

**Slab** — 多级 size-class 分配器（8/16/32/64B），从统一 4KB 内存池按需取 128B 页。每页 4 字节头部（free_count + size_class + bitmap[2]），对象紧随头部排列。位图追踪分配状态，整页空闲时归还页面池。用于 msg 和 msg data 等变长小对象。

框架在 `bm_event_init()` 中调用 `bm_actor_init()` / `bm_timer_init()` 自动创建各模块池：

| 池 | 分配器 | 对象类型 | 所属模块 |
|----|--------|---------|---------|
| g_actor_pool | mempool | bm_actor_t | actor.c |
| (slab 池) | slab | bm_msg_t / data | actor.c（全局单例） |
| g_timer_pool | mempool | bm_timer_t | timer.c |
| g_timer_work_pool | mempool | bm_timer_work_t | timer.c（SW 使能时） |

所有 pool 内存为各模块内部 `static` 数组，编译期确定，不暴露 extern。

## 6. 调度主循环

```
bm_event_run()
  ├── bm_timer_process()     // 消费 work_queue FIFO，执行 SW 定时器回调
  └── bm_event_dispatch()    // 遍历 actor_list，每个 actor 处理完所有消息
        ├── for each actor in actor_list (safe 遍历)
        │     └── for (;;):
        │           ├── [临界区] dequeue msg + pending_msgs--
        │           ├── handler(user_data, msg)
        │           ├── bm_msg_free(msg)
        │           └── if handler==NULL break  // 防自删除 UAF
        └── return processed（已处理消息数）
```

`bm_event_systick_handler(inc)` 由 SysTick ISR 调用，驱动定时器逐 tick 递减并累计 `g_tick_count`。`bm_event_run` 中 dispatch 返回 0 时调用 `bm_event_on_idle()` 进入低功耗（用户需覆盖实现 `__WFI()` 等）。

## 7. 平台移植

`bm_port.h` 抽象平台相关操作：临界区进入/退出（保存 PRIMASK）、日志输出、断言处理。默认实现适配 ARM Cortex-M GCC。

## 8. 未来扩展

- **双链表调度** — 使用 `high_priority` 字段，分离高/低优先级 actor 链表
- **Event Bus** — pub/sub 模式，event_id → hash bucket → 订阅者链表
- **更多 size class** — 按需扩展至 128B 等更大规格
