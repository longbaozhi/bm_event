# bm_event — 裸机事件驱动框架

基于 Actor 模型的轻量级事件驱动框架，面向 Cortex-M 裸机环境。

## 特性

- **Actor 模型** — 每个 actor 独立消息队列，遍历链表调度，销毁时直接释放残余消息
- **软件定时器** — 倒计数，HW/SW 双模式可裁剪，reload 值控制单次/周期
- **Mempool 分配器** — O(1) 固定大小对象池，actor/timer 专用，临界区保护
- **Slab 分配器** — 多级 size-class (8/16/32/64B)，位图管理，按需取页/回收
- **侵入式链表** — 头哨兵 + 尾指针，O(1) 入队/出队
- **list FIFO 工作队列** — SW 定时器回调在 ISR 中 post 到链表，主循环消费
- **竞态保护** — 临界区覆盖所有 ISR/主循环共享数据的访问路径

## 目录结构

```
bm_event/
├── include/
│   ├── bm_event.h   # 框架入口
│   ├── bm_cfg.h     # 裁剪配置
│   ├── bm_port.h    # 平台移植（临界区、日志、断言）
│   ├── actor.h      # Actor 模型
│   ├── timer.h      # 定时器
│   ├── slab.h       # Slab 分配器（多级 size-class，msg/data 用）
│   ├── mempool.h    # Mempool 分配器（固定大小对象池，actor/timer 用）
│   ├── list.h       # 侵入式链表
│   └── queue.h      # FIFO 队列
├── src/
│   ├── bm_event.c
│   ├── actor.c
│   ├── timer.c
│   ├── slab.c
│   ├── mempool.c
│   └── list.c
└── docs/
    └── design.md
```

## 快速开始

下面是一个按键消抖 + LED 闪烁的完整示例，展示 Actor 间通信、软件定时器和低功耗空闲。

```c
#include "bm_event.h"

/* ---- 事件 ID ---- */
enum {
    EVENT_BTN_PRESSED = 1,   /* 按键按下（带消抖） */
    EVENT_LED_ON,             /* 开 LED */
    EVENT_LED_OFF,            /* 关 LED */
    EVENT_LED_BLINK,          /* LED 闪烁 tick */
};

/* ---- Actor ID ---- */
enum {
    ACTOR_BTN = 0,
    ACTOR_LED = 1,
};

/* ================================================================
 * LED Actor — 接收开/关/闪烁指令
 * ================================================================ */
static void led_handler(void *user_data, bm_msg_t *msg)
{
    (void)user_data;

    switch (msg->event_id) {
    case EVENT_LED_ON:
        led_on();
        break;

    case EVENT_LED_OFF:
        led_off();
        break;

    case EVENT_LED_BLINK:
        led_toggle();
        break;
    }
}

/* ================================================================
 * 按键 Actor — 消抖后通知 LED Actor
 * ================================================================ */
static void btn_handler(void *user_data, bm_msg_t *msg)
{
    (void)user_data;

    if (msg->event_id == EVENT_BTN_PRESSED) {
        /* 按一次：LED 翻转亮灭 */
        static int led_is_on;
        led_is_on = !led_is_on;
        bm_actor_send_msg_by_id(ACTOR_LED,
                                led_is_on ? EVENT_LED_ON : EVENT_LED_OFF,
                                NULL, 0);
    }
}

/* ================================================================
 * 周期定时器回调 — 每秒让 LED 闪烁一次
 * ================================================================ */
static void blink_timer_cb(bm_timer_t *tmr)
{
    (void)tmr;
    bm_actor_send_msg_by_id(ACTOR_LED, EVENT_LED_BLINK, NULL, 0);
}

/* ================================================================
 * 空闲回调 — 无任务时进入低功耗
 * ================================================================ */
void bm_event_on_idle(void)
{
    __WFI();   /* Cortex-M 等待中断，SysTick 唤醒 */
}

/* ================================================================
 * SysTick 中断服务例程
 * ================================================================ */
void SysTick_Handler(void)
{
    bm_event_systick_handler(1);   /* 每个 tick 驱动一次 */
}

/* ================================================================
 * 主函数
 * ================================================================ */
int main(void)
{
    /* 1. 初始化框架 */
    bm_event_init();

    /* 2. 创建 Actor */
    bm_actor_create(ACTOR_BTN, BM_ACTOR_PRIO_NORMAL, btn_handler, NULL);
    bm_actor_create(ACTOR_LED, BM_ACTOR_PRIO_NORMAL, led_handler, NULL);

    /* 3. 创建软件周期定时器（每秒闪烁），启动 */
    bm_timer_t *blink_tmr = bm_timer_create(BM_TIMER_FLAG_SW, 1000, 1000, blink_timer_cb);
    bm_timer_start(blink_tmr);

    /* 4. 运行调度循环（永不返回） */
    for (;;) {
        bm_event_run();
    }
}

/* ================================================================
 * GPIO 中断 — 按键按下，通知按键 Actor 消抖
 *
 * 实际项目中用硬件定时器做消抖更合适，这里演示 ISR 中
 * 调用 bm_actor_send_msg_by_id 的用法。
 * ================================================================ */
void EXTI0_IRQHandler(void)
{
    static uint32_t last_tick;

    /* 软件消抖：距上次触发 ≥ 50ms 才响应 */
    uint32_t now = bm_event_tick_get();
    if (now - last_tick < 50) {
        return;
    }
    last_tick = now;

    bm_actor_send_msg_by_id(ACTOR_BTN, EVENT_BTN_PRESSED, NULL, 0);
    exti_clear_flag(0);
}
```

**要点说明：**

| 要点 | 说明 |
|---|---|
| Actor 间通信 | handler 中通过 `bm_actor_send_msg_by_id` 向其他 Actor 发消息 |
| 定时器用法 | `bm_timer_create(BM_TIMER_FLAG_SW, ticks, reload, callback)`，reload>0 为周期 |
| ISR 中发消息 | 临界区保护，安全；用 `bm_event_tick_get()` 获取系统 tick 做消抖 |
| 低功耗 | 覆盖 `bm_event_on_idle()` 弱函数，无消息时自动调用 |
| SysTick 驱动 | `SysTick_Handler` 中调 `bm_event_systick_handler(1)`，驱动定时器递减 |
| 生命周期 | Actor/Timer 用 mempool 分配，msg/data 用 slab 分配，框架自动管理内存 |

## 配置

编辑 `include/bm_cfg.h` 或通过编译器 `-D` 覆盖：

| 宏 | 默认 | 说明 |
|---|---|---|
| `BM_ACTOR_POOL_SIZE` | 8 | actor 最大数量（mempool） |
| `BM_TIMER_POOL_SIZE` | 8 | 定时器最大数量（mempool） |
| `BM_SLAB_POOL_SIZE` | 4096 | slab 内存池总大小（字节） |
| `BM_SLAB_PAGE_SIZE` | 128 | slab 每页字节数，共 32 页 |
| `BM_TIMER_HW_ENABLE` | 1 | 硬件定时器（`BM_TIMER_FLAG_HW` 控制） |
| `BM_TIMER_SW_ENABLE` | 1 | 软件定时器（延迟到主循环回调） |
| `BM_LOG_ENABLE` | 0 | 运行时日志 |
| `BM_ASSERT_ENABLE` | 0 | 断言 + mempool 双重释放检测 |

## 移植

修改 `include/bm_port.h`：
- `bm_enter_critical()` / `bm_exit_critical()` — 临界区保护
- `bm_log_printf()` — 日志输出（弱函数，用户覆盖）
- `bm_assert_handler()` — 断言处理（弱函数）

默认适配 ARM Cortex-M (GCC)。

## API

### Actor

| 函数 | 说明 |
|------|------|
| `bm_actor_create(id, high_prio, handler, user_data)` | 创建 actor（priority: `BM_ACTOR_PRIO_NORMAL` / `BM_ACTOR_PRIO_HIGH`） |
| `bm_actor_delete(actor)` | 销毁 actor（从调度链表摘除，直接释放残余消息，归还 mempool） |
| `bm_actor_send_msg(actor, event_id, data, len)` | 向 actor 发送消息 |
| `bm_actor_send_msg_by_id(id, event_id, data, len)` | 按 ID 发送消息 |

### Timer

| 函数 | 说明 |
|------|------|
| `bm_timer_create(flags, ticks, reload, callback)` | 创建定时器（flags: `BM_TIMER_FLAG_SW` / `BM_TIMER_FLAG_HW`） |
| `bm_timer_delete(tmr)` | 销毁定时器 |
| `bm_timer_start(tmr)` | 启动 |
| `bm_timer_stop(tmr)` | 停止 |
| `bm_timer_restart(tmr)` | 重启 |
| `bm_timer_is_active(tmr)` | 查询是否运行中 |
| `bm_timer_remaining(tmr)` | 查询剩余 tick |

### Slab（多级 size-class，msg/data 用）

| 函数 | 说明 |
|------|------|
| `bm_slab_init()` | 初始化 slab 池 |
| `bm_slab_alloc(size)` | 分配（1~64B，向上取整到 8/16/32/64） |
| `bm_slab_free(ptr)` | 释放（位图追踪，整页空闲时归还） |
| `bm_slab_free_pages()` | 查询空闲页数 |

### Mempool（固定大小对象池，actor/timer 用）

| 函数 | 说明 |
|------|------|
| `bm_mempool_init(pool, size, count, buf)` | 初始化池 |
| `bm_mempool_alloc(pool)` | 分配对象（O(1)，临界区保护） |
| `bm_mempool_free(pool, ptr)` | 释放对象（临界区保护 + 调试魔数） |
| `bm_mempool_free_count(pool)` | 查询空闲数量 |

### 框架入口

| 函数 | 说明 |
|------|------|
| `bm_event_init()` | 初始化框架（调度器 + slab + timer） |
| `bm_event_run()` | 阻塞运行调度循环 |
| `bm_event_dispatch()` | 遍历所有 actor，分发消息，返回已处理消息数 |
| `bm_event_has_work()` | 检查是否有待分发消息（O(1)） |
| `bm_event_systick_handler(n)` | SysTick ISR 入口 |
| `bm_event_tick_get()` | 获取系统累计 tick 数 |
