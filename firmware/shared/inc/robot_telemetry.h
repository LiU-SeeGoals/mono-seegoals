#ifndef ROBOT_TELEMETRY_H
#define ROBOT_TELEMETRY_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ROBOT_TELEMETRY_TYPE 2
#define ROBOT_TELEMETRY_SIZE 18

#define TELEMETRY_KICKER_UNINITIALIZED 0
#define TELEMETRY_KICKER_IDLE 1
#define TELEMETRY_KICKER_CHARGING 2
#define TELEMETRY_KICKER_CHARGED 3
#define TELEMETRY_KICKER_ARMED 4
#define TELEMETRY_KICKER_KICKING 5
#define TELEMETRY_KICKER_FAULT 6

#define TELEMETRY_FLAG_MOVEMENT_ENABLED 0x01
#define TELEMETRY_FLAG_IMU_CALIBRATED 0x02
#define TELEMETRY_FLAG_DRIBBLER_ON 0x04
#define TELEMETRY_FLAG_IR_KICK_ON 0x08

typedef struct {
    uint8_t robot_id;
    uint8_t kicker_state;
    uint8_t kick_count;
    uint8_t flags;
    int16_t pos_x;
    int16_t pos_y;
    int16_t angle;
    int16_t vel_x;
    int16_t vel_y;
    int16_t angular_vel;
    uint8_t last_action_type;
} RobotTelemetry;

bool robot_telemetry_encode(const RobotTelemetry* telemetry, uint8_t* buf);

#ifdef __cplusplus
}
#endif

#endif // ROBOT_TELEMETRY_H
