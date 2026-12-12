#include "robot_telemetry.h"
#include <string.h>

static inline void write_int16_le(uint8_t* buf, int16_t val)
{
    buf[0] = (uint8_t)(val & 0xFF);
    buf[1] = (uint8_t)((val >> 8) & 0xFF);
}

bool robot_telemetry_encode(const RobotTelemetry* telemetry, uint8_t* buf)
{
    if (telemetry == NULL || buf == NULL) {
        return false;
    }

    memset(buf, 0, ROBOT_TELEMETRY_SIZE);

    buf[0] = ROBOT_TELEMETRY_TYPE;
    buf[1] = telemetry->robot_id;
    buf[2] = telemetry->kicker_state;
    buf[3] = telemetry->kick_count;
    buf[4] = telemetry->flags;
    write_int16_le(&buf[5], telemetry->pos_x);
    write_int16_le(&buf[7], telemetry->pos_y);
    write_int16_le(&buf[9], telemetry->angle);
    write_int16_le(&buf[11], telemetry->vel_x);
    write_int16_le(&buf[13], telemetry->vel_y);
    write_int16_le(&buf[15], telemetry->angular_vel);
    buf[17] = telemetry->last_action_type;

    return true;
}
