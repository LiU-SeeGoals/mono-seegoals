#include "kicker.h"

/*
 * Concurrency
 *
 * The kicker state machine is owned by the kicker task (KICKER_Task), which
 * runs every KICKER_TASK_PERIOD_MS: it runs the charge loop, fires queued
 * kicks on IR break and finishes kicks. Other tasks (motion, UI) call the
 * public functions below, which all take the recursive kicker_lock.
 *
 * Two ISRs touch the kicker, and neither takes the lock:
 *  - TIM3 (NVIC priority 2, hard real-time): KICKER_KickPulseEndISR() ends
 *    the discharge pulse and raises kick_pulse_done.
 *  - SPI5 (priority 6): the ADC transfer callbacks store the reading and
 *    raise kicker_adc_ready / kicker_spi_error.
 */

/* Private includes */
#include "FreeRTOS.h"
#include "common.h"
#include "semphr.h"
#include "task.h"
#include "log.h"
#include "stm32h7xx_hal_adc.h"
#include "stm32h7xx_hal_def.h"
#include "stm32h7xx_hal_gpio.h"
#include "stm32h7xx_hal_spi.h"
#include <stdbool.h>
#include <stdint.h>

/* Private defines */

#define DISCHARGE_STRAIGHT_PASS_US 88
#define DISCHARGE_STRAIGHT_GOAL_US 120
#define DISCHARGE_CHIP_PASS_US 500

#define KICKER_ADC_CHARGE_VALUE 2600 // On very large discharge wait times won't straight shoot past 6.50 m/s (No dribbler)
#define KICKER_BOARD_ADC_CODE 0x08
#define KICKER_BOARD_SPI_SIZE 2
#define KICKER_ADC_MARGIN 2

#define KICKER_LOOKUP_MIN_SPEED_MPS 0.75f
#define KICKER_LOOKUP_MAX_SPEED_MPS 6.27f

#define KICKER_LOOKUP_SIZE (sizeof(kicker_speed_lookup) / sizeof(kicker_speed_lookup[0]))

#define KICKER_TASK_PERIOD_MS 1

#define KICKER_LOCK()                                              \
    do {                                                           \
        if (kicker_lock != NULL) {                                 \
            (void)xSemaphoreTakeRecursive(kicker_lock, portMAX_DELAY); \
        }                                                          \
    } while (0)
#define KICKER_UNLOCK()                               \
    do {                                              \
        if (kicker_lock != NULL) {                    \
            (void)xSemaphoreGiveRecursive(kicker_lock); \
        }                                             \
    } while (0)

typedef struct
{
    float speed_mps;
    uint16_t discharge_us;
} KICKER_SpeedLookupEntry;

/*
 * Generated from:
 *
 * speed = 6.70446264 * (1 - exp(-0.0180455941 * (discharge_us - 22.8447866)))
 *
 * The exponential is not evaluated by the STM32 at runtime.
 *
 * The table is limited to 6.27 m/s because that is the highest speed
 * supported by the current measurement data.
 */
static const KICKER_SpeedLookupEntry kicker_speed_lookup[] =
{
    {0.75f,  29U},
    {1.00f,  32U},
    {1.25f,  34U},
    {1.50f,  37U},
    {1.75f,  40U},
    {2.00f,  42U},
    {2.25f,  46U},
    {2.50f,  49U},
    {2.75f,  52U},
    {3.00f,  56U},
    {3.25f,  60U},
    {3.50f,  64U},
    {3.75f,  68U},
    {4.00f,  73U},
    {4.25f,  79U},
    {4.50f,  84U},
    {4.75f,  91U},
    {5.00f,  99U},
    {5.25f, 108U},
    {5.50f, 118U},
    {5.75f, 131U},
    {6.00f, 148U},
    {6.25f, 172U},
    {6.27f, 174U}
};

/* Private variables */
// Kicker tuning Chip discharge: 650000. Kicker tuning straight discharge: 650000
// Kicker tuning straight goal kick: 350000. kicker straight pass: 250000
static LOG_Module internal_log_mod;
static KICKER_Settings settings = {.safe_discharge_wait_us = 25U, .chipper_discharge_wait_us = DISCHARGE_CHIP_PASS_US, .charge_target_adc = KICKER_ADC_CHARGE_VALUE, .kick_mps_target = 2.00f};
static volatile KickerState kicker_state = KICKER_STATE_UNINITIALIZED;
static volatile bool kick_request_pending = false;
static volatile bool recharge_automatically = false;
static volatile bool kick_pulse_done = false;
static volatile bool kicker_spi_error = false;
static TIM_HandleTypeDef* htim_kicker_kick;     // One shot timer
static StaticSemaphore_t kicker_lock_buffer;
static SemaphoreHandle_t kicker_lock = NULL;
static SPI_HandleTypeDef* hspi5_kicker;
static volatile KickerMode kickerMode = KICKER_MODE_STRAIGHT;

static volatile float kick_mps_target = 2.00f;


static uint8_t kicker_spi_tx[KICKER_BOARD_SPI_SIZE] = {KICKER_BOARD_ADC_CODE, 0x00};
static uint8_t kicker_spi_rx[KICKER_BOARD_SPI_SIZE];

static volatile bool kicker_spi_busy = false;
static volatile bool kicker_adc_ready = false;

static volatile uint16_t kicker_adc_value = 0;


static ADC_HandleTypeDef* ir_adc;
const uint32_t ir_threshold = 2000;


/*
 * Private function declaration
 */
float KICKER_ADC_To_Voltage_Complex(uint16_t adc);
float KICKER_ADC_To_Voltage_Simple(uint16_t adc);
static void charge_step(void);
static void finish_kick(void);

/*
 * Public functions implementations
 */
void KICKER_Init(TIM_HandleTypeDef* htim_kick, SPI_HandleTypeDef* hspi5, ADC_HandleTypeDef* adc)
{
    LOG_InitModule(&internal_log_mod, "KICKER", LOG_LEVEL_INFO, 0);
    kicker_lock = xSemaphoreCreateRecursiveMutexStatic(&kicker_lock_buffer);
    htim_kicker_kick = htim_kick;
    hspi5_kicker = hspi5;
    ir_adc = adc;

    kicker_spi_busy = false;
    kicker_adc_ready = false;
    kicker_adc_value = 0;
    kicker_state = KICKER_STATE_IDLE;
    kick_request_pending = false;
    kick_pulse_done = false;
    kicker_spi_error = false;

    // CS actie low start at high
    HAL_GPIO_WritePin(KICKER_CS_GPIO_Port, KICKER_CS_Pin, GPIO_PIN_SET);

    htim_kicker_kick->Instance->EGR = TIM_EGR_UG;
}

void KICKER_Task(void* arg)
{
    (void)arg;
    TickType_t last_wake = xTaskGetTickCount();

    for (;;) {
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(KICKER_TASK_PERIOD_MS));

        KICKER_LOCK();
        if (kick_pulse_done) {
            kick_pulse_done = false;
            finish_kick();
        }
        if (kicker_spi_error) {
            kicker_spi_error = false;
            LOG_ERROR("Kicker board SPI transfer failed\r\n");
        }
        if (kicker_state == KICKER_STATE_CHARGING) {
            charge_step();
        }
        KICKER_Process();
        KICKER_UNLOCK();
    }
}

void KICKER_Process(void)
{
    KICKER_LOCK();
    if ((kicker_state == KICKER_STATE_ARMED) && kick_request_pending && IR_SensorOcluded())
    {
        KICKER_KickStartSpeed();
    }
    KICKER_UNLOCK();
}

void KICKER_ChargeStart(void)
{
    KICKER_LOCK();
    if ((kicker_state == KICKER_STATE_UNINITIALIZED) ||
        (kicker_state == KICKER_STATE_KICKING) ||
        (kicker_state == KICKER_STATE_FAULT))
    {
        LOG_DEBUG("Cannot start charging in state %u\r\n", (unsigned)kicker_state);
        KICKER_UNLOCK();
        return;
    }
    if ((kicker_state == KICKER_STATE_CHARGING) ||
        (kicker_state == KICKER_STATE_CHARGED) ||
        (kicker_state == KICKER_STATE_ARMED))
    {
        KICKER_UNLOCK();
        return;
    }

    LOG_INFO("Charging start\r\n");

    // The charge loop itself runs in charge_step(), called by the kicker task every ms
    HAL_GPIO_WritePin(KICKER_CHARGE_GPIO_Port, KICKER_CHARGE_Pin, GPIO_PIN_SET);
    kicker_state = KICKER_STATE_CHARGING;
    // Start getting ADC
    if (KICKER_StartVoltageMeasurement() < 0)
    {
        KICKER_ChargeStopForced(-1);
    }
    KICKER_UNLOCK();
}

/*
 * One iteration of the charge loop: stop charging once the capacitor voltage
 * reaches the target, otherwise keep a voltage measurement going.
 * Called by the kicker task with the lock held, while charging.
 */
static void charge_step(void)
{

    uint16_t current_charge_adc = 0U;
    if (!KICKER_TryGetADC(&current_charge_adc))
    {
        if (KICKER_StartVoltageMeasurement() < 0)
        {
            KICKER_ChargeStopForced(-1);
        }
        return;
    }


    uint16_t charge_threshold = settings.charge_target_adc > KICKER_ADC_MARGIN
                                    ? settings.charge_target_adc - KICKER_ADC_MARGIN
                                    : settings.charge_target_adc;
    if (current_charge_adc < charge_threshold)
    {
        if (KICKER_StartVoltageMeasurement() < 0)
        {
            KICKER_ChargeStopForced(-1);
        }
        return;
    }

    HAL_GPIO_WritePin(KICKER_CHARGE_GPIO_Port, KICKER_CHARGE_Pin, GPIO_PIN_RESET);
    kicker_state = kick_request_pending ? KICKER_STATE_ARMED : KICKER_STATE_CHARGED;
    LOG_INFO("Charging complete: ADC=%u, voltage=%.2f V\r\n",
             (unsigned)current_charge_adc,
             (double)KICKER_ADC_To_Voltage_Simple(current_charge_adc));
}

void KICKER_ChargeStopForced(int status)
{
    KICKER_LOCK();
    HAL_GPIO_WritePin(KICKER_CHARGE_GPIO_Port, KICKER_CHARGE_Pin, GPIO_PIN_RESET);
    kicker_state = KICKER_STATE_FAULT;
    kick_request_pending = false;
    LOG_ERROR("Charging aborted, status=%d\r\n", status);
    KICKER_UNLOCK();
}

bool KICKER_QueueKick(KickerMode mode, float speed_mps)
{
    KICKER_LOCK();
    if (((mode != KICKER_MODE_STRAIGHT) && (mode != KICKER_MODE_CHIPPER)) ||
        (kicker_state == KICKER_STATE_UNINITIALIZED) ||
        (kicker_state == KICKER_STATE_KICKING) ||
        (kicker_state == KICKER_STATE_FAULT))
    {
        KICKER_UNLOCK();
        return false;
    }

    kickerMode = mode;
    kick_mps_target = speed_mps;
    settings.kick_mps_target = speed_mps;
    kick_request_pending = true;
    if (kicker_state == KICKER_STATE_CHARGED)
    {
        kicker_state = KICKER_STATE_ARMED;
    }
    KICKER_UNLOCK();
    return true;
}

void KICKER_CancelQueuedKick(void)
{
    KICKER_LOCK();
    kick_request_pending = false;
    if (kicker_state == KICKER_STATE_ARMED)
    {
        kicker_state = KICKER_STATE_CHARGED;
    }
    KICKER_UNLOCK();
}

void KICKER_KickStartSpeed(void)
{
    KICKER_LOCK();
    if ((kicker_state != KICKER_STATE_ARMED) || !kick_request_pending)
    {
        LOG_DEBUG("Kick rejected: kicker is not armed\r\n");
        KICKER_UNLOCK();
        return;
    }

    uint16_t discharge_length;
    GPIO_TypeDef *discharge_port;
    uint16_t discharge_pin;
    if (kickerMode == KICKER_MODE_STRAIGHT)
    {
        discharge_length = (uint16_t)KICKER_GetDischargeUs(kick_mps_target);
        discharge_port = KICKER_DISCHARGE2_GPIO_Port;
        discharge_pin = KICKER_DISCHARGE2_Pin;
    }
    else
    {
        /* Chipper uses a fixed duration until a separate calibration table exists. */
        discharge_length = settings.chipper_discharge_wait_us;
        discharge_port = KICKER_DISCHARGE1_GPIO_Port;
        discharge_pin = KICKER_DISCHARGE1_Pin;
    }

    HAL_GPIO_WritePin(KICKER_CHARGE_GPIO_Port, KICKER_CHARGE_Pin, GPIO_PIN_RESET);

    kick_pulse_done = false;
    kicker_state = KICKER_STATE_KICKING;
    HAL_GPIO_WritePin(discharge_port, discharge_pin, GPIO_PIN_RESET);
    __HAL_TIM_SET_AUTORELOAD(htim_kicker_kick, discharge_length);
    __HAL_TIM_SET_COUNTER(htim_kicker_kick, 0U);
    htim_kicker_kick->Instance->EGR = TIM_EGR_UG;
    __HAL_TIM_CLEAR_FLAG(htim_kicker_kick, TIM_FLAG_UPDATE);

    if (HAL_TIM_Base_Start_IT(htim_kicker_kick) != HAL_OK)
    {
        HAL_GPIO_WritePin(discharge_port, discharge_pin, GPIO_PIN_SET);
        kicker_state = KICKER_STATE_FAULT;
        kick_request_pending = false;
        LOG_ERROR("Failed to start kick timeout timer\r\n");
    }
    KICKER_UNLOCK();
}

/*
 * TIM3 update interrupt (NVIC priority 2): ends the discharge pulse.
 * Hard real-time, so no kernel calls and no logging here. The kicker task
 * sees kick_pulse_done and finishes the kick in finish_kick().
 */
void KICKER_KickPulseEndISR(void)
{
    HAL_GPIO_WritePin(KICKER_DISCHARGE2_GPIO_Port, KICKER_DISCHARGE2_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(KICKER_DISCHARGE1_GPIO_Port, KICKER_DISCHARGE1_Pin, GPIO_PIN_SET);
    HAL_TIM_Base_Stop_IT(htim_kicker_kick);
    kick_pulse_done = true;
}

/* Called by the kicker task with the lock held, after the discharge pulse ended */
static void finish_kick(void)
{
    LOG_INFO("Kicking stop\r\n");
    if (kicker_state != KICKER_STATE_KICKING)
    {
        return;
    }

    kick_request_pending = false;
    kicker_state = KICKER_STATE_IDLE;
    if (recharge_automatically)
    {
        KICKER_ChargeStart();
    }
}

bool IR_SensorOcluded()
{
    // CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    // DWT->CYCCNT = 0;
    // DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    // uint32_t start = DWT->CYCCNT;

    HAL_StatusTypeDef status = HAL_ERROR;
    status = HAL_ADC_Start(ir_adc);
    if (status != HAL_OK) {
        LOG_ERROR("IR sensor ADC failed start.\r\n");
    }

    // Wait for conversion to complete, timeout 20ms
    status = HAL_ADC_PollForConversion(ir_adc, 20);
    if (status != HAL_OK) {
        LOG_ERROR("ADC poll wait failed.\r\n");
    }

    uint32_t raw = HAL_ADC_GetValue(ir_adc);

    status = HAL_ADC_Stop(ir_adc);
    if (status != HAL_OK) {
        LOG_ERROR("ADC stop failed.\r\n");
    }
    // LOG_INFO("IR measurement: %u\r\n", raw);

    /*
     * false => adc reading above threshold, the light is reaching the sensor
     * true  => adc reading bellow threshold, less light is reaching the sensor
     *          so it is probablly ocluded, possibly by ball
     */
    bool ball_status;
    if (raw > ir_threshold) {
        ball_status = false;
        // LOG_INFO("Ball?: No\r\n");
    } else {
        ball_status = true;
        // LOG_INFO("Ball?: Yes!\r\n");
    }
    // uint32_t end = DWT->CYCCNT;
    // uint32_t cycles = end - start;

    // LOG_INFO("IR sensor read clk cycles: %u \r\n", cycles);

    // LOG_INFO("IR sensor ball_status: %d\r\n", ball_status);

    return ball_status;
}

void KICKER_SetKickerMode(KickerMode mode)
{
    KICKER_LOCK();
    if ((mode == KICKER_MODE_STRAIGHT) || (mode == KICKER_MODE_CHIPPER))
    {
        kickerMode = mode;
    }
    KICKER_UNLOCK();
}

void KICKER_SetSpeedTarget(float speed_mps)
{
    KICKER_LOCK();
    kick_mps_target = speed_mps;
    settings.kick_mps_target = speed_mps;
    KICKER_UNLOCK();
}

void KICKER_SetKickOnIRBreak(bool value)
{
    KICKER_LOCK();
    if (value)
    {
        (void)KICKER_QueueKick(kickerMode, kick_mps_target);
    }
    else
    {
        KICKER_CancelQueuedKick();
    }
    KICKER_UNLOCK();
}

bool KICKER_GetKickOnIRBreak(void) { return kick_request_pending; }
KickerState KICKER_GetState(void) { return kicker_state; }
bool KICKER_IsKickQueued(void) { return kick_request_pending; }

void KICKER_KickSafe()
{
    KICKER_LOCK();
    if ((kicker_state == KICKER_STATE_CHARGING) || (kicker_state == KICKER_STATE_KICKING))
    {
        KICKER_UNLOCK();
        return;
    }
    // Kicks on low
    HAL_GPIO_WritePin(KICKER_DISCHARGE2_GPIO_Port, KICKER_DISCHARGE2_Pin, GPIO_PIN_RESET);
    COMMON_Wait(settings.safe_discharge_wait_us);
    HAL_GPIO_WritePin(KICKER_DISCHARGE2_GPIO_Port, KICKER_DISCHARGE2_Pin, GPIO_PIN_SET);
    KICKER_UNLOCK();
}

KICKER_Settings* KICKER_GetSettings() { return &settings; }

/* Called with the kicker lock held */
int KICKER_StartVoltageMeasurement(void)
{
    if (kicker_spi_busy)
    {
        return 1;
    }

    // If the SPI5 is busy then don't try to use it
    if (HAL_SPI_GetState(hspi5_kicker) != HAL_SPI_STATE_READY)
    {
        return 1;
    }

    kicker_spi_busy = true;

    // The message needs to be reset as well since it has gotten whatever the adc is
    kicker_spi_tx[0] = KICKER_BOARD_ADC_CODE;
    kicker_spi_tx[1] = 0x00;

    // Activate the chip by putting the pin low
    HAL_GPIO_WritePin(KICKER_CS_GPIO_Port, KICKER_CS_Pin, GPIO_PIN_RESET);

    // Start the SPI transfer non blocking
    HAL_StatusTypeDef status = HAL_SPI_TransmitReceive_IT(hspi5_kicker, kicker_spi_tx, kicker_spi_rx, KICKER_BOARD_SPI_SIZE);

    if (status != HAL_OK)
    {
        // Transfer didn't start. Put pin back high
        HAL_GPIO_WritePin(KICKER_CS_GPIO_Port, KICKER_CS_Pin, GPIO_PIN_SET);

        kicker_spi_busy = false;

        if (status == HAL_BUSY)
        {
            return 1;
        }

        return -1;
    }

    return 0;
}

void KICKER_SPI_TxRxCpltCallback(SPI_HandleTypeDef *hspi)
{
    if (hspi != hspi5_kicker)
    {
        return;
    }

    // SPI done release the pin
    HAL_GPIO_WritePin(KICKER_CS_GPIO_Port, KICKER_CS_Pin, GPIO_PIN_SET);

    uint16_t raw_adc = ((uint16_t)kicker_spi_rx[0] << 8) | (uint16_t)kicker_spi_rx[1];

    raw_adc &= 0x0FFF;

    kicker_adc_value = raw_adc;
    kicker_adc_ready = true;
    kicker_spi_busy = false;
}

void KICKER_SPI_ErrorCallback(SPI_HandleTypeDef *hspi)
{
    if (hspi != hspi5_kicker)
    {
        return;
    }

    // Logged by the kicker task, logging is not allowed in ISRs
    kicker_spi_error = true;

    HAL_GPIO_WritePin(KICKER_CS_GPIO_Port, KICKER_CS_Pin, GPIO_PIN_SET);
    kicker_spi_busy = false;
}

bool KICKER_TryGetADC(uint16_t *adc)
{
    if (adc == NULL)
    {
        LOG_DEBUG("adc is null\r\n");
        return false;
    }

    if (!kicker_adc_ready)
    {
        LOG_DEBUG("adc is not ready\r\n");
        return false;
    }

    // Getting the adc value has to be atomic with respect to the SPI5 ISR
    taskENTER_CRITICAL();
    *adc = kicker_adc_value;
    kicker_adc_ready = false;
    taskEXIT_CRITICAL();

    return true;
}

void KICKER_set_recharge_automatically(bool value)
{
    recharge_automatically = value;
}

bool KICKER_get_recharge_automatically()
{
    return recharge_automatically;
}

void KICKER_SetRechargeAutomatically(bool value) { recharge_automatically = value; }
bool KICKER_GetRechargeAutomatically(void) { return recharge_automatically; }

int KICKER_GetDischargeUs(float speed_mps)
{
    /*
     * Reject NaN.
     *
     * NaN is the only floating-point value for which:
     *     value != value
     * is true.
     */
    if (speed_mps != speed_mps)
    {
        LOG_ERROR("Requested kicker speed is NaN\r\n");
        return kicker_speed_lookup[0].discharge_us;
    }

    /*
     * Clamp values outside the calibrated lookup-table range.
     */
    if (speed_mps <= kicker_speed_lookup[0].speed_mps)
    {
        return kicker_speed_lookup[0].discharge_us;
    }

    if (speed_mps >= kicker_speed_lookup[KICKER_LOOKUP_SIZE - 1U].speed_mps)
    {
        return kicker_speed_lookup[KICKER_LOOKUP_SIZE - 1U].discharge_us;
    }

    /*
     * Find the two entries surrounding the requested speed.
     *
     * A linear search is appropriate here because the table contains
     * only 24 entries. The worst case is 23 comparisons.
     */
    for (size_t upper_index = 1U; upper_index < KICKER_LOOKUP_SIZE; ++upper_index)
    {
        const KICKER_SpeedLookupEntry *lower =
            &kicker_speed_lookup[upper_index - 1U];

        const KICKER_SpeedLookupEntry *upper =
            &kicker_speed_lookup[upper_index];

        if (speed_mps <= upper->speed_mps)
        {
            float speed_fraction =
                (speed_mps - lower->speed_mps) /
                (upper->speed_mps - lower->speed_mps);

            float interpolated_us =
                (float)lower->discharge_us +
                speed_fraction *
                (float)(upper->discharge_us - lower->discharge_us);

            /*
             * Round to the nearest whole microsecond.
             */
            return (uint16_t)(interpolated_us + 0.5f);
        }
    }

    /*
     * Defensive fallback. The upper clamp should make this unreachable.
     */
    return kicker_speed_lookup[KICKER_LOOKUP_SIZE - 1U].discharge_us;
}

/*
   Private function implementation
*/
float KICKER_ADC_To_Voltage_Complex(uint16_t adc)
{
    float adc_voltage = ((float) adc * 3.3f) / 4095.0f;

    return adc_voltage * ((10000000.0f + 133000.0f) / 133000.0f);
}

float KICKER_ADC_To_Voltage_Simple(uint16_t adc)
{
    return ((float) adc * 251.0f) / 4095.0f;
}
