#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/*
 * FreeRTOS configuration for the robot CM7 core.
 *
 * Interrupt priority rules (NVIC_PRIORITYGROUP_4, 4 priority bits, lower number = more urgent):
 *
 *   0 .. 4   Hard real-time ISRs. They are never masked by the kernel and must
 *            NEVER call a FreeRTOS API (not even ...FromISR) and must not log.
 *            Used by: TIM4 (encoder sampling), TIM3 (kick pulse end).
 *
 *   5 .. 15  ISRs that may call ...FromISR APIs to wake a task. They are masked
 *            during kernel critical sections, so keep them short.
 *
 * configASSERT is enabled, so a kernel-aware ISR configured with a priority
 * below 5 is caught on its first FromISR call (vPortValidateInterruptPriority).
 *
 * The NVIC priorities themselves live in robot.ioc (CubeMX) and the generated
 * stm32h7xx_hal_msp.c / main.c. Keep them in sync with the list above.
 */

#if defined(__GNUC__) && !defined(__ASSEMBLER__)
#include <stdint.h>
extern uint32_t SystemCoreClock;
void RTOS_AssertFailed(const char* file, int line);
#endif

/* Scheduler */
#define configUSE_PREEMPTION 1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 1
#define configUSE_TICKLESS_IDLE 0
#define configCPU_CLOCK_HZ (SystemCoreClock)
#define configTICK_RATE_HZ ((TickType_t)1000)
#define configMAX_PRIORITIES 8
#define configMINIMAL_STACK_SIZE ((uint16_t)256)
#define configMAX_TASK_NAME_LEN 12
#define configTICK_TYPE_WIDTH_IN_BITS TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD 1
#define configUSE_TIME_SLICING 1

/* Task notifications: index 0 = periodic wake-up / events, index 1 = I/O completion */
#define configUSE_TASK_NOTIFICATIONS 1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES 2

/* Synchronisation primitives */
#define configUSE_MUTEXES 1
#define configUSE_RECURSIVE_MUTEXES 1
#define configUSE_COUNTING_SEMAPHORES 0
#define configQUEUE_REGISTRY_SIZE 0
#define configUSE_QUEUE_SETS 0
#define configUSE_TIMERS 0
#define configTIMER_TASK_STACK_DEPTH configMINIMAL_STACK_SIZE /* Unused (no timer task), required by the kernel-provided static memory */
#define configUSE_CO_ROUTINES 0
#define configUSE_STREAM_BUFFERS 1

/* Memory: everything is statically allocated so RAM use is visible in robot_CM7.map */
#define configSUPPORT_STATIC_ALLOCATION 1
#define configSUPPORT_DYNAMIC_ALLOCATION 0
#define configKERNEL_PROVIDED_STATIC_MEMORY 1

/* newlib: snprintf with %f uses malloc and _reent, called from several tasks */
#define configUSE_NEWLIB_REENTRANT 1

/* Hooks and debugging */
#define configUSE_IDLE_HOOK 0
#define configUSE_TICK_HOOK 0
#define configUSE_MALLOC_FAILED_HOOK 0
#define configCHECK_FOR_STACK_OVERFLOW 2
#define configUSE_TRACE_FACILITY 1
#define configRECORD_STACK_HIGH_ADDRESS 1
#define configGENERATE_RUN_TIME_STATS 0
#define configUSE_STATS_FORMATTING_FUNCTIONS 0
#define configASSERT(x)                            \
    do {                                           \
        if ((x) == 0) {                            \
            RTOS_AssertFailed(__FILE__, __LINE__); \
        }                                          \
    } while (0)

/* Optional API functions */
#define INCLUDE_vTaskPrioritySet 0
#define INCLUDE_uxTaskPriorityGet 0
#define INCLUDE_vTaskDelete 1
#define INCLUDE_vTaskSuspend 1
#define INCLUDE_xTaskDelayUntil 1
#define INCLUDE_vTaskDelay 1
#define INCLUDE_xTaskGetSchedulerState 1
#define INCLUDE_xTaskGetCurrentTaskHandle 1
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define INCLUDE_xTaskGetIdleTaskHandle 0
#define INCLUDE_eTaskGetState 0

/* Cortex-M interrupt priorities */
#define configPRIO_BITS 4
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY 15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 5
#define configKERNEL_INTERRUPT_PRIORITY (configLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))

/*
 * The SVC, PendSV and SysTick vectors are routed to the kernel directly in
 * robot/Buildfiles/CM7/startup_stm32h755xx_CM7.s (vPortSVCHandler,
 * xPortPendSVHandler, RTOS_SysTick_Handler). The handlers CubeMX generates in
 * stm32h7xx_it.c are therefore unused, and regenerating code cannot break this.
 */

#endif /* FREERTOS_CONFIG_H */
