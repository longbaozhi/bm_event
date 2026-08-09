/**
 * @file    bm_port.h
 * @brief   平台移植层 — 临界区、日志、断言
 *
 * 默认适配 ARM Cortex-M (GCC)。移植只需修改此文件。
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-05-30     longboazhi   Initial version
 * 2026-08-06     ciscnc       add BM_ALIGNED cross-platform alignment macro
 */

#ifndef BM_PORT_H__
#define BM_PORT_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "bm_cfg.h"

/* ---- 编译器检测 ---- */

#if defined(__GNUC__) || defined(__clang__)
#define BM_COMPILER_GCC
#elif defined(__ICCARM__)
#define BM_COMPILER_IAR
#elif defined(__CC_ARM) || defined(__ARMCC_VERSION)
#define BM_COMPILER_ARMCC
#endif

/* ---- 内存对齐 ---- */

/**
 * @brief 变量对齐属性，用于 mempool/slab 缓冲区防止非对齐访问 fault
 *
 * GCC / Clang / ARMCC 均原生支持 __attribute__((aligned))。
 * 不支持此语法的编译器可在此添加对应实现。
 */
#if defined(BM_COMPILER_GCC) || defined(BM_COMPILER_ARMCC) || defined(BM_COMPILER_IAR)
#define BM_ALIGNED(n) __attribute__((aligned(n)))
#else
#define BM_ALIGNED(n)
#endif

/* ---- 临界区 ---- */

#if defined(BM_COMPILER_GCC) || defined(BM_COMPILER_ARMCC)

/**
 * @brief 进入临界区（关全局中断）
 * @return 原 PRIMASK 值，用于 bm_exit_critical()
 */
static inline uint32_t bm_enter_critical(void)
{
    uint32_t primask;
    __asm volatile("mrs %0, primask" : "=r"(primask));
    __asm volatile("cpsid i" ::: "memory");
    return primask;
}

/**
 * @brief 退出临界区，恢复原中断状态
 * @param primask bm_enter_critical() 返回值
 */
static inline void bm_exit_critical(uint32_t primask)
{
    if ((primask & 1) == 0) {
        __asm volatile("cpsie i" ::: "memory");
    }
}

#elif defined(BM_COMPILER_IAR)

/**
 * @brief 进入临界区（IAR）
 * @return 原 PRIMASK 值
 */
static inline uint32_t bm_enter_critical(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_interrupt();
    return primask;
}

/**
 * @brief 退出临界区（IAR）
 * @param primask bm_enter_critical() 返回值
 */
static inline void bm_exit_critical(uint32_t primask)
{
    __set_PRIMASK(primask);
}

#else
#error "Unsupported compiler. Define custom bm_enter_critical() / bm_exit_critical()."
#endif

/* ---- 日志 & 断言 ---- */

/**
 * @brief 日志输出（弱函数，用户可覆盖）
 * @param fmt 格式字符串
 * @param ... 变参
 */
void bm_log_printf(const char *fmt, ...);

#if BM_LOG_ENABLE
#define BM_LOG(fmt, ...)  bm_log_printf("bm_event: " fmt "\r\n", ##__VA_ARGS__)
#else
#define BM_LOG(fmt, ...)  ((void)0)
#endif

/**
 * @brief 断言回调（弱函数，用户可覆盖）
 * @param file 文件名
 * @param line 行号
 */
void bm_assert_handler(const char *file, int line);

#if BM_ASSERT_ENABLE
#define BM_ASSERT(expr) \
    do { if (!(expr)) { bm_assert_handler(__FILE__, __LINE__); } } while (0)
#else
#define BM_ASSERT(expr)  ((void)0)
#endif

#ifdef __cplusplus
}
#endif

#endif /* BM_PORT_H__ */
