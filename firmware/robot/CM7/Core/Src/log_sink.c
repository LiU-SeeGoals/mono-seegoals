#include "log_sink.h"

#include "FreeRTOS.h"
#include "app_rtos.h"
#include "log.h"
#include "task.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define RING_SIZE 8192U /* Must be a power of two */
#define TX_TIMEOUT_MS 2000U

static uint8_t ring[RING_SIZE];
static volatile uint32_t ring_head = 0; /* Next byte to write, only changed by writers in a critical section */
static volatile uint32_t ring_tail = 0; /* Next byte to send, only changed by the log task */
static volatile uint32_t dropped = 0;
static UART_HandleTypeDef* volatile uart = NULL;

static bool scheduler_started(void) { return xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED; }

static bool ring_push(const char* msg, size_t len)
{
    bool ok;
    bool started = scheduler_started();

    if (started) {
        taskENTER_CRITICAL();
    }

    uint32_t used = ring_head - ring_tail;
    ok = (len <= RING_SIZE - used);
    if (ok) {
        uint32_t start = ring_head & (RING_SIZE - 1U);
        uint32_t first = (len < RING_SIZE - start) ? (uint32_t)len : RING_SIZE - start;
        memcpy(&ring[start], msg, first);
        memcpy(&ring[0], msg + first, len - first);
        ring_head += (uint32_t)len;
    } else {
        dropped++;
    }

    if (started) {
        taskEXIT_CRITICAL();
    }
    return ok;
}

void LOGSINK_Init(void)
{
    ring_head = 0;
    ring_tail = 0;
    dropped = 0;
}

/*
 * Hooks overriding the weak defaults in shared/src/log.c
 */

bool LOG_IsContextAllowed(void)
{
    if (__get_IPSR() != 0U) {
        dropped++;
        return false;
    }
    return true;
}

void LOG_BackendWrite(UART_HandleTypeDef* handle, const char* msg, size_t len)
{
    uart = handle;
    if (len == 0) {
        return;
    }

    if (ring_push(msg, len) && APP_SchedulerRunning()) {
        TaskHandle_t log_task = APP_GetTask(APP_TASK_LOG);
        if (log_task != NULL) {
            xTaskNotifyGiveIndexed(log_task, APP_NOTIFY_EVENT);
        }
    }
}

/*
 * Log task
 */

static void report_dropped(void)
{
    static uint32_t reported = 0;
    uint32_t now = dropped;
    if (now == reported) {
        return;
    }

    char msg[64];
    int len = snprintf(msg, sizeof(msg), "[LOG-W] %lu log message(s) dropped\r\n", (unsigned long)(now - reported));
    if (len > 0 && ring_push(msg, (size_t)len)) {
        reported = now;
    }
}

static void drain(void)
{
    for (;;) {
        report_dropped();

        uint32_t tail = ring_tail;
        uint32_t head = ring_head;
        UART_HandleTypeDef* handle = uart;
        if (head == tail || handle == NULL) {
            return;
        }

        uint32_t start = tail & (RING_SIZE - 1U);
        uint32_t len = head - tail;
        if (len > RING_SIZE - start) {
            len = RING_SIZE - start; /* Send up to the end of the buffer, the rest next round */
        }

        (void)xTaskNotifyStateClearIndexed(NULL, APP_NOTIFY_IO);

        HAL_StatusTypeDef status;
        while ((status = HAL_UART_Transmit_IT(handle, &ring[start], (uint16_t)len)) == HAL_BUSY) {
            vTaskDelay(1);
        }

        if (status == HAL_OK) {
            if (ulTaskNotifyTakeIndexed(APP_NOTIFY_IO, pdTRUE, pdMS_TO_TICKS(TX_TIMEOUT_MS)) == 0) {
                (void)HAL_UART_AbortTransmit(handle);
            }
        }

        ring_tail = tail + len;
    }
}

void LOGSINK_Task(void* arg)
{
    (void)arg;
    for (;;) {
        drain();
        (void)ulTaskNotifyTakeIndexed(APP_NOTIFY_EVENT, pdTRUE, portMAX_DELAY);
    }
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef* huart)
{
    if (huart != uart) {
        return;
    }
    TaskHandle_t log_task = APP_GetTask(APP_TASK_LOG);
    if (log_task == NULL) {
        return;
    }
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveIndexedFromISR(log_task, APP_NOTIFY_IO, &woken);
    portYIELD_FROM_ISR(woken);
}

uint32_t LOGSINK_GetDropped(void) { return dropped; }

void LOGSINK_PanicWrite(const char* msg)
{
    USART_TypeDef* usart = (uart != NULL) ? uart->Instance : USART3;
    for (; *msg != '\0'; msg++) {
        while ((usart->ISR & USART_ISR_TXE_TXFNF) == 0U) {
        }
        usart->TDR = (uint8_t)*msg;
    }
    while ((usart->ISR & USART_ISR_TC) == 0U) {
    }
}
