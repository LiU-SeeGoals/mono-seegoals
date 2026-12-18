#include "app_rtos.h"

#include "com.h"
#include "imu.h"
#include "kicker.h"
#include "log.h"
#include "log_sink.h"
#include "main.h"
#include "nav.h"
#include "ui.h"

#include <reent.h>
#include <stdio.h>
#include <string.h>

/*
 * Task table. Stack sizes are in words (4 bytes). LOG_Printf keeps a
 * LOG_MSG_SIZE byte buffer on the stack and snprintf with %f needs about
 * 1 KB more, so every task that logs needs at least ~3 KB.
 */
#define STACK_LOG 384
#define STACK_INIT 1536
#define STACK_MOTOR 768
#define STACK_MOTION 1536
#define STACK_RADIO 1024
#define STACK_KICKER 1024
#define STACK_UI 1024

#define PRIO_LOG 1
#define PRIO_UI 2
#define PRIO_KICKER 3
#define PRIO_RADIO 4
#define PRIO_INIT 4
#define PRIO_MOTION 5
#define PRIO_MOTOR 6

#define MAX_LOOP_STATS 4

typedef struct
{
    const char* name;
    TaskFunction_t entry;
    UBaseType_t priority;
    uint32_t stack_words;
    StackType_t* stack;
} TaskDef;

static StackType_t stack_log[STACK_LOG];
static StackType_t stack_init[STACK_INIT];
static StackType_t stack_motor[STACK_MOTOR];
static StackType_t stack_motion[STACK_MOTION];
static StackType_t stack_radio[STACK_RADIO];
static StackType_t stack_kicker[STACK_KICKER];
static StackType_t stack_ui[STACK_UI];

static void init_task(void* arg);

static const TaskDef task_defs[APP_TASK_COUNT] = {
    [APP_TASK_LOG] = {"log", LOGSINK_Task, PRIO_LOG, STACK_LOG, stack_log},
    [APP_TASK_INIT] = {"init", init_task, PRIO_INIT, STACK_INIT, stack_init},
    [APP_TASK_MOTOR] = {"motor", NAV_MotorTask, PRIO_MOTOR, STACK_MOTOR, stack_motor},
    [APP_TASK_MOTION] = {"motion", NAV_MotionTask, PRIO_MOTION, STACK_MOTION, stack_motion},
    [APP_TASK_RADIO] = {"radio", COM_RadioTask, PRIO_RADIO, STACK_RADIO, stack_radio},
    [APP_TASK_KICKER] = {"kicker", KICKER_Task, PRIO_KICKER, STACK_KICKER, stack_kicker},
    [APP_TASK_UI] = {"ui", UI_Task, PRIO_UI, STACK_UI, stack_ui},
};

static StaticTask_t task_tcbs[APP_TASK_COUNT];
static TaskHandle_t volatile task_handles[APP_TASK_COUNT];

static APP_LoopStats* loop_stats[MAX_LOOP_STATS];
static int loop_stats_count = 0;

static LOG_Module internal_log_mod;

/* Implemented by the FreeRTOS port */
extern void xPortSysTickHandler(void);

/*
 * Task creation
 */

static void create_task(AppTask task)
{
    const TaskDef* def = &task_defs[task];
    task_handles[task] = xTaskCreateStatic(def->entry, def->name, def->stack_words, NULL, def->priority, def->stack, &task_tcbs[task]);
    configASSERT(task_handles[task] != NULL);
}

static void enable_cycle_counter(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55; // Cortex-M7 needs the DWT unlocked before it can be enabled
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

void APP_RTOS_Start(void)
{
    enable_cycle_counter();
    LOGSINK_Init();

    create_task(APP_TASK_LOG);
    create_task(APP_TASK_INIT);

    vTaskStartScheduler();

    /* Only reached if the scheduler could not start */
    configASSERT(0);
    for (;;) {
    }
}

void APP_RTOS_CreateTasks(void)
{
    create_task(APP_TASK_MOTOR);
    create_task(APP_TASK_MOTION);
    create_task(APP_TASK_RADIO);
    create_task(APP_TASK_KICKER);
    create_task(APP_TASK_UI);
}

static void init_task(void* arg)
{
    (void)arg;
    LOG_InitModule(&internal_log_mod, "RTOS", LOG_LEVEL_INFO, 0);

    MAIN_Startup();
    APP_RTOS_CreateTasks();

    LOG_INFO("All tasks started\r\n");
    task_handles[APP_TASK_INIT] = NULL;
    vTaskDelete(NULL);
}

TaskHandle_t APP_GetTask(AppTask task)
{
    if (task >= APP_TASK_COUNT) {
        return NULL;
    }
    return task_handles[task];
}

bool APP_SchedulerRunning(void) { return xTaskGetSchedulerState() == taskSCHEDULER_RUNNING; }

/*
 * ISR helpers
 */

void APP_NotifyGiveFromISR(AppTask task)
{
    TaskHandle_t handle = APP_GetTask(task);
    if (handle == NULL) {
        return;
    }
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveIndexedFromISR(handle, APP_NOTIFY_EVENT, &woken);
    portYIELD_FROM_ISR(woken);
}

void APP_NotifyBitsFromISR(AppTask task, uint32_t bits)
{
    TaskHandle_t handle = APP_GetTask(task);
    if (handle == NULL) {
        return;
    }
    BaseType_t woken = pdFALSE;
    xTaskNotifyIndexedFromISR(handle, APP_NOTIFY_EVENT, bits, eSetBits, &woken);
    portYIELD_FROM_ISR(woken);
}

/*
 * Kernel and HAL glue
 */

/**
 * SysTick drives both the HAL tick (HAL_GetTick, HAL timeouts) and the
 * FreeRTOS tick. Before the scheduler starts only the HAL tick runs.
 * Routed from the vector table in startup_stm32h755xx_CM7.s.
 */
void RTOS_SysTick_Handler(void)
{
    HAL_IncTick();
    if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
        xPortSysTickHandler();
    }
}

/**
 * Overrides the weak HAL_Delay so that code shared with the pre-RTOS world
 * (drivers, start-up sequences) blocks the calling task instead of spinning.
 */
void HAL_Delay(uint32_t Delay)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING && __get_IPSR() == 0U) {
        /* HAL_Delay guarantees at least Delay ms, so wait one extra tick */
        vTaskDelay((TickType_t)Delay + 1U);
        return;
    }

    uint32_t start = HAL_GetTick();
    uint32_t wait = Delay;
    if (wait < HAL_MAX_DELAY) {
        wait += (uint32_t)uwTickFreq;
    }
    while ((HAL_GetTick() - start) < wait) {
    }
}

/* newlib calls these around malloc/free, which snprintf uses for %f */
void __malloc_lock(struct _reent* r)
{
    (void)r;
    if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
        vTaskSuspendAll();
    }
}

void __malloc_unlock(struct _reent* r)
{
    (void)r;
    if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
        (void)xTaskResumeAll();
    }
}

/*
 * Faults
 */

void APP_SafeState(void)
{
    /* Kicker: stop charging and open both discharge switches (they kick on low) */
    HAL_GPIO_WritePin(KICKER_CHARGE_GPIO_Port, KICKER_CHARGE_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(KICKER_DISCHARGE1_GPIO_Port, KICKER_DISCHARGE1_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(KICKER_DISCHARGE2_GPIO_Port, KICKER_DISCHARGE2_Pin, GPIO_PIN_SET);

    /* Motors: all four wheels are driven from TIM1 channels 1-4 */
    TIM1->CCR1 = 0;
    TIM1->CCR2 = 0;
    TIM1->CCR3 = 0;
    TIM1->CCR4 = 0;

    HAL_GPIO_WritePin(DRIBBLER_GPIO_Port, DRIBBLER_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LED_RED_GPIO_Port, LED_RED_Pin, GPIO_PIN_SET);
}

static void panic(const char* msg)
{
    __disable_irq();
    APP_SafeState();
    LOGSINK_PanicWrite("\r\n\r\n*** PANIC: ");
    LOGSINK_PanicWrite(msg);
    LOGSINK_PanicWrite(" ***\r\n");
    for (;;) {
    }
}

void RTOS_AssertFailed(const char* file, int line)
{
    char msg[96];
    const char* base = strrchr(file, '/');
    snprintf(msg, sizeof(msg), "assert failed at %s:%d", base ? base + 1 : file, line);
    panic(msg);
}

void vApplicationStackOverflowHook(TaskHandle_t task, char* name)
{
    (void)task;
    char msg[48];
    snprintf(msg, sizeof(msg), "stack overflow in task '%s'", name);
    panic(msg);
}

/*
 * Loop timing
 */

void APP_LoopBegin(APP_LoopStats* stats, uint32_t pending_wakes)
{
    uint32_t now = DWT->CYCCNT;
    if (stats->runs > 0) {
        uint32_t period = now - stats->last_start;
        if (period > stats->max_period) {
            stats->max_period = period;
        }
    }
    if (pending_wakes > 1) {
        stats->missed_wakes += pending_wakes - 1;
    }
    stats->last_start = now;
    stats->runs++;
}

void APP_LoopEnd(APP_LoopStats* stats)
{
    uint32_t exec = DWT->CYCCNT - stats->last_start;
    if (exec > stats->max_exec) {
        stats->max_exec = exec;
    }
}

void APP_RegisterLoopStats(APP_LoopStats* stats)
{
    taskENTER_CRITICAL();
    if (loop_stats_count < MAX_LOOP_STATS) {
        loop_stats[loop_stats_count++] = stats;
    }
    taskEXIT_CRITICAL();
}

void APP_PrintStats(void)
{
    const uint32_t cycles_per_us = SystemCoreClock / 1000000U;

    LOG_UI("\r\nTask     free stack (bytes)\r\n");
    for (int i = 0; i < APP_TASK_COUNT; i++) {
        TaskHandle_t handle = task_handles[i];
        if (handle == NULL) {
            continue;
        }
        LOG_UI("%-8s %lu\r\n", task_defs[i].name, (unsigned long)(uxTaskGetStackHighWaterMark(handle) * sizeof(StackType_t)));
    }

    LOG_UI("\r\nLoop     runs       max exec (us)  max period (us)  missed wake-ups\r\n");
    for (int i = 0; i < loop_stats_count; i++) {
        APP_LoopStats* s = loop_stats[i];
        LOG_UI("%-8s %-10lu %-14lu %-16lu %lu\r\n",
               s->name,
               (unsigned long)s->runs,
               (unsigned long)(s->max_exec / cycles_per_us),
               (unsigned long)(s->max_period / cycles_per_us),
               (unsigned long)s->missed_wakes);
    }

    LOG_UI("\r\nIMU failed reads: %lu\r\n", (unsigned long)IMU_GetFailedReads());
    LOG_UI("Dropped log messages: %lu\r\n", (unsigned long)LOGSINK_GetDropped());
}
