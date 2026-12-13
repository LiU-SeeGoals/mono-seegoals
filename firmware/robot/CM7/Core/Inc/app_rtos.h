#ifndef APP_RTOS_H
#define APP_RTOS_H

/*
 * FreeRTOS task layout for the robot CM7 core.
 *
 * Every piece of state has exactly one owner task. Other tasks and ISRs reach
 * it only through the mechanism listed in the "Hand-off" column.
 *
 *  Task    Prio  Woken by                          Owns                                  Hand-off
 *  ------  ----  --------------------------------  ------------------------------------  -----------------------------------
 *  motor   6     TIM7 (500 Hz) notification        wheel PI state, motor PWM (TIM1)      wheel setpoint mailbox (from motion)
 *  motion  5     TIM12 (1 kHz) notification        robot_cmd, EKF, controllers, IMU      command queue (from radio),
 *                                                  (I2C4)                                nav lock (UI test commands)
 *  radio   4     NRF / user button EXTI            nRF24L01 (SPI1), link timeout         notification bits (UI requests)
 *  kicker  3     1 ms period                       kicker state machine, SPI5, ADC1      kicker lock (radio via motion, UI)
 *  ui      2     USART3 RX stream buffer           serial menu                           -
 *  log     1     log ring buffer not empty         USART3 TX                             LOG_* from any task
 *  init    4     runs once at boot, then deletes itself
 *
 * Hard real-time ISRs (NVIC priority 0..4, never call the kernel):
 *  TIM4  200 kHz encoder sampling (stm32h7xx_it.c)
 *  TIM3  end of the kick discharge pulse (kicker.c)
 */

#include "FreeRTOS.h"
#include "task.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    APP_TASK_LOG = 0,
    APP_TASK_INIT,
    APP_TASK_MOTOR,
    APP_TASK_MOTION,
    APP_TASK_RADIO,
    APP_TASK_KICKER,
    APP_TASK_UI,
    APP_TASK_COUNT
} AppTask;

/* Notification array indices, see configTASK_NOTIFICATION_ARRAY_ENTRIES */
#define APP_NOTIFY_EVENT 0 /* Periodic wake-ups and event bits */
#define APP_NOTIFY_IO 1    /* Completion of a driver transfer (I2C, UART TX) */

/**
 * Starts the scheduler with the log and init tasks. Never returns.
 * Called from main() after the CubeMX peripheral initialisation.
 */
void APP_RTOS_Start(void);

/**
 * Creates the application tasks. Called by the init task once the
 * hardware start-up sequence is done.
 */
void APP_RTOS_CreateTasks(void);

/**
 * Handle of a task, or NULL if it has not been created yet.
 */
TaskHandle_t APP_GetTask(AppTask task);

/**
 * ISR helpers. Safe to call before the task exists (they do nothing then).
 * Only for ISRs with NVIC priority >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY.
 */
void APP_NotifyGiveFromISR(AppTask task);
void APP_NotifyBitsFromISR(AppTask task, uint32_t bits);

bool APP_SchedulerRunning(void);

/**
 * Puts all actuators in a safe state: motor PWM to zero, dribbler off,
 * kicker not charging and discharge switches open. Safe to call from any
 * context, including fault handlers.
 */
void APP_SafeState(void);

/**
 * Loop timing, measured with the DWT cycle counter.
 */
typedef struct
{
    const char* name;
    uint32_t last_start;   /* DWT cycles */
    uint32_t max_exec;     /* DWT cycles */
    uint32_t max_period;   /* DWT cycles */
    uint32_t missed_wakes; /* Wake-ups that arrived while the previous iteration ran */
    uint32_t runs;
} APP_LoopStats;

void APP_LoopBegin(APP_LoopStats* stats, uint32_t pending_wakes);
void APP_LoopEnd(APP_LoopStats* stats);

/**
 * Makes a loop's timing show up in APP_PrintStats().
 */
void APP_RegisterLoopStats(APP_LoopStats* stats);

/**
 * Prints stack high-water marks and loop timing of every task (UI command).
 */
void APP_PrintStats(void);

/* Implemented in main.c: the hardware start-up sequence run by the init task. */
void MAIN_Startup(void);

#endif /* APP_RTOS_H */
