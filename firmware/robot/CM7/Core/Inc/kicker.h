#ifndef KICKER_H
#define KICKER_H

#include "main.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint16_t safe_discharge_wait_us;
    uint16_t chipper_discharge_wait_us;
    uint16_t charge_target_adc;
    float kick_mps_target;
} KICKER_Settings;

typedef enum
{
    KICKER_MODE_NONE = 0,
    KICKER_MODE_STRAIGHT,
    KICKER_MODE_CHIPPER
} KickerMode;

typedef enum
{
    KICKER_STATE_UNINITIALIZED = 0,
    KICKER_STATE_IDLE,
    KICKER_STATE_CHARGING,
    KICKER_STATE_CHARGED,
    KICKER_STATE_ARMED,
    KICKER_STATE_KICKING,
    KICKER_STATE_FAULT
} KickerState;

void KICKER_Init(TIM_HandleTypeDef *charge_timer, TIM_HandleTypeDef *kick_timer,
                 SPI_HandleTypeDef *kicker_spi, ADC_HandleTypeDef *ir_adc);
void KICKER_Process(void);
void KICKER_ChargeStart(void);
void KICKER_ChargeStop(void);
void KICKER_ChargeStopForced(int status);
bool KICKER_QueueKick(KickerMode mode, float speed_mps);
void KICKER_CancelQueuedKick(void);
void KICKER_KickStop(void);
void KICKER_KickStartSpeed(void);
void KICKER_KickSafe(void);
void KICKER_SafeDischarge(void);
void KICKER_Disarm(void);
void KICKER_SetKickerMode(KickerMode mode);
void KICKER_SetSpeedTarget(float speed_mps);
void KICKER_SetKickOnIRBreak(bool value);
bool KICKER_GetKickOnIRBreak(void);
KickerState KICKER_GetState(void);
bool KICKER_IsKickQueued(void);
KICKER_Settings *KICKER_GetSettings(void);
bool IR_SensorOcluded(void);
int KICKER_StartVoltageMeasurement(void);
void KICKER_SPI_TxRxCpltCallback(SPI_HandleTypeDef *hspi);
void KICKER_SPI_ErrorCallback(SPI_HandleTypeDef *hspi);
bool KICKER_TryGetADC(uint16_t *adc);
bool KICKER_GetRechargeAutomatically(void);
void KICKER_SetRechargeAutomatically(bool value);
bool KICKER_get_recharge_automatically(void);
void KICKER_set_recharge_automatically(bool value);
int KICKER_GetDischargeUs(float speed_mps);

#endif /* KICKER_H */
