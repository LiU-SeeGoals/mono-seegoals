#include "nav.h"
#include "common.h"
#include "kicker.h"
#include "pos_follow.h"
#include "state_estimator.h"

/*
 * Concurrency
 *
 * Two tasks run the navigation code (see app_rtos.h):
 *
 *  motor task (TIM7, 500 Hz)   Owns motors[] and the wheel PI loops. Reads wheel
 *                              setpoints from the setpoint mailbox.
 *  motion task (TIM12, 1 kHz)  Owns robot_cmd, the EKF and the position/velocity
 *                              controllers. Applies queued radio commands, runs
 *                              the controller and publishes wheel setpoints.
 *
 * Hand-offs:
 *  - radio task -> motion: NAV_PostCommand() puts RobotCommands in command_queue.
 *  - motion -> motor: NAV_steer() overwrites the length-1 setpoint mailbox.
 *  - UI task -> motion: the public setters take the recursive nav_lock, which
 *    the motion task holds for a whole cycle.
 *  - motor -> motion: NAV_wheelToBody() reads the wheel speed estimates written
 *    by the motor task. Each value is a single aligned word, so reads are
 *    atomic; the snapshot may be one motor cycle old.
 */

/*
 * Private includes
 */
#include "FreeRTOS.h"
#include "app_rtos.h"
#include "arm_math.h"
#include "imu.h"
#include "queue.h"
#include "semphr.h"
#include "stm32h7xx_it.h"
#include "log.h"
#include "motor.h"
#include "task.h"
#include <stdlib.h>

/*
 * Private variables
 */
static LOG_Module internal_log_mod;
static MotorPWM motors[4];
static robot_nav_command robot_cmd;
static float I_prevs[4]; // PI control I-parts
const float CLOCK_FREQ = 400000000;
const float CONTROL_TIM_FREQ = 200000000;
float CONTROL_FREQ; // set in init
static MovementType currentMovementType = NAV_POSITION_MOVEMENT;
static uint8_t dribblerRunning = false;
static bool software_connected = false;

#define COMMAND_QUEUE_LEN 4
#define WAKE_TIMEOUT_MS 10

typedef struct
{
    float speed[4];
} WheelSetpoints;

static StaticQueue_t command_queue_buffer;
static uint8_t command_queue_storage[COMMAND_QUEUE_LEN * sizeof(RobotCommand)];
static QueueHandle_t command_queue = NULL;

static StaticQueue_t setpoint_mailbox_buffer;
static uint8_t setpoint_mailbox_storage[sizeof(WheelSetpoints)];
static QueueHandle_t setpoint_mailbox = NULL;

static StaticSemaphore_t nav_lock_buffer;
static SemaphoreHandle_t nav_lock = NULL;

static volatile bool link_lost_request = false;
static volatile bool manual_motor_override = false;
static uint32_t imu_skipped_updates = 0;

static APP_LoopStats motor_stats = {.name = "motor"};
static APP_LoopStats motion_stats = {.name = "motion"};

#define NAV_LOCK()                                              \
    do {                                                        \
        if (nav_lock != NULL) {                                 \
            (void)xSemaphoreTakeRecursive(nav_lock, portMAX_DELAY); \
        }                                                       \
    } while (0)
#define NAV_UNLOCK()                               \
    do {                                           \
        if (nav_lock != NULL) {                    \
            (void)xSemaphoreGiveRecursive(nav_lock); \
        }                                          \
    } while (0)

/* Private functions declarations */
void set_motors(float m1, float m2, float m3, float m4);
uint8_t check_bit(int32_t val, uint8_t n);
static void publish_setpoints(float m0, float m1, float m2, float m3);

/*
 * Public function implementations
 */

void NAV_Init(TIM_HandleTypeDef* motor_tick_itr,
              TIM_HandleTypeDef* pwm_htim,
              TIM_HandleTypeDef* pwm15_htim)
{
    LOG_InitModule(&internal_log_mod, "NAV", LOG_LEVEL_INFO, 0);

    command_queue = xQueueCreateStatic(COMMAND_QUEUE_LEN, sizeof(RobotCommand), command_queue_storage, &command_queue_buffer);
    setpoint_mailbox = xQueueCreateStatic(1, sizeof(WheelSetpoints), setpoint_mailbox_storage, &setpoint_mailbox_buffer);
    nav_lock = xSemaphoreCreateRecursiveMutexStatic(&nav_lock_buffer);
    publish_setpoints(0.f, 0.f, 0.f, 0.f);

    HAL_TIM_Base_Start(pwm_htim);
    HAL_TIM_Base_Start(pwm15_htim);

    motors[0].pwm_htim = pwm_htim;
    motors[0].ticks = 0;
    motors[0].speed = 0.f;
    motors[0].prev_tick = 0;
    motors[0].channel = TIM_CHANNEL_1;
    motors[0].breakPinPort = MOTOR1_BREAK_GPIO_Port;
    motors[0].breakPin = MOTOR1_BREAK_Pin;
    motors[0].reversePinPort = MOTOR1_REVERSE_GPIO_Port;
    motors[0].reversePin = MOTOR1_REVERSE_Pin;
    motors[0].dir = 1;

    motors[1].pwm_htim = pwm_htim;
    motors[1].ticks = 0;
    motors[1].speed = 0.f;
    motors[1].prev_tick = 0;
    motors[1].channel = TIM_CHANNEL_2;
    motors[1].breakPinPort = MOTOR2_BREAK_GPIO_Port;
    motors[1].breakPin = MOTOR2_BREAK_Pin;
    motors[1].reversePinPort = MOTOR2_REVERSE_GPIO_Port;
    motors[1].reversePin = MOTOR2_REVERSE_Pin;
    motors[1].dir = 1;

    motors[2].pwm_htim = pwm_htim;
    motors[2].ticks = 0;
    motors[2].speed = 0.f;
    motors[2].prev_tick = 0;
    motors[2].channel = TIM_CHANNEL_3;
    motors[2].breakPinPort = MOTOR3_BREAK_GPIO_Port;
    motors[2].breakPin = MOTOR3_BREAK_Pin;
    motors[2].reversePinPort = MOTOR3_REVERSE_GPIO_Port;
    motors[2].reversePin = MOTOR3_REVERSE_Pin;
    motors[2].dir = 1;

    motors[3].pwm_htim = pwm_htim;
    motors[3].ticks = 0;
    motors[3].speed = 0.f;
    motors[3].prev_tick = 0;
    motors[3].channel = TIM_CHANNEL_4;
    motors[3].breakPinPort = MOTOR4_BREAK_GPIO_Port;
    motors[3].breakPin = MOTOR4_BREAK_Pin;
    motors[3].reversePinPort = MOTOR4_REVERSE_GPIO_Port;
    motors[3].reversePin = MOTOR4_REVERSE_Pin;
    motors[3].dir = 1;

    MOTOR_PWMStart(&motors[0]);
    MOTOR_PWMStart(&motors[1]);
    MOTOR_PWMStart(&motors[2]);
    MOTOR_PWMStart(&motors[3]);

    // memset did not work, idc
    for (int i = 0; i < 4; i++) {
        motors[i].cur_tick_idx = 0;
        motors[i].cur_tick_idx = 0;
        I_prevs[i] = 0.0f;
        for (int j = 0; j < MOTOR_TICK_BUF_SIZE; j++) {
            motors[i].motor_ticks[j] = 0;
        }
    }

    robot_cmd.x = 0;
    robot_cmd.y = 0;
    robot_cmd.w = 0;

    robot_cmd.movement_enabled = 1;
    float control_clock_prescaler = motor_tick_itr->Init.Prescaler + 1;
    float control_clock_period = motor_tick_itr->Init.Period + 1;
    CONTROL_FREQ = CONTROL_TIM_FREQ / (control_clock_prescaler * control_clock_period);
    HAL_TIM_Base_Start_IT(motor_tick_itr);
}

/*
 * Task bodies
 */

void NAV_MotorTask(void* arg)
{
    (void)arg;
    APP_RegisterLoopStats(&motor_stats);

    for (;;) {
        // Woken by TIM7 (500 Hz), see HAL_TIM_PeriodElapsedCallback in main.c
        uint32_t wakes = ulTaskNotifyTakeIndexed(APP_NOTIFY_EVENT, pdTRUE, pdMS_TO_TICKS(WAKE_TIMEOUT_MS));
        if (wakes == 0) {
            continue;
        }

        APP_LoopBegin(&motor_stats, wakes);
        NAV_update_motor_state();
        APP_LoopEnd(&motor_stats);
    }
}

static void handle_link_lost(void)
{
    if (!link_lost_request) {
        return;
    }
    link_lost_request = false;

    LOG_WARNING("Basestation link lost, stopping\r\n");
    robot_cmd.movement_enabled = 0;
    NAV_StopDribbler();
    KICKER_CancelQueuedKick();
}

void NAV_MotionTask(void* arg)
{
    (void)arg;
    APP_RegisterLoopStats(&motion_stats);

    for (;;) {
        // Woken by TIM12 (1 kHz), see HAL_TIM_PeriodElapsedCallback in main.c
        uint32_t wakes = ulTaskNotifyTakeIndexed(APP_NOTIFY_EVENT, pdTRUE, pdMS_TO_TICKS(WAKE_TIMEOUT_MS));
        if (wakes == 0) {
            continue;
        }

        APP_LoopBegin(&motion_stats, wakes);
        NAV_LOCK();

        handle_link_lost();

        RobotCommand cmd;
        while (xQueueReceive(command_queue, &cmd, 0) == pdTRUE) {
            NAV_HandleCommand(&cmd);
        }

        NAV_MovementUpdate();

        NAV_UNLOCK();
        APP_LoopEnd(&motion_stats);
    }
}

void NAV_PostCommand(const RobotCommand* cmd)
{
    if (command_queue == NULL) {
        return;
    }
    if (xQueueSend(command_queue, cmd, 0) != pdTRUE) {
        // Queue full: drop the oldest command, the newest one is the most relevant
        RobotCommand oldest;
        (void)xQueueReceive(command_queue, &oldest, 0);
        (void)xQueueSend(command_queue, cmd, 0);
    }
}

void NAV_RequestLinkLostStop(void) { link_lost_request = true; }

uint32_t NAV_GetImuSkippedUpdates(void) { return imu_skipped_updates; }

static void publish_setpoints(float m0, float m1, float m2, float m3)
{
    WheelSetpoints sp = {.speed = {m0, m1, m2, m3}};
    if (setpoint_mailbox != NULL) {
        (void)xQueueOverwrite(setpoint_mailbox, &sp);
    }
}

/* Runs in the motor task */
void NAV_update_motor_state()
{

    int* motor_ticks = ITR_GetMotorTicks();

    for (int i = 0; i < 4; i++) {
        int ticks_before = motors[i].prev_tick;
        int new_ticks = motor_ticks[i];
        MOTOR_update_motor_ticks(&motors[i], new_ticks - ticks_before);
        motors[i].ticks = new_ticks - ticks_before;
        motors[i].prev_tick = new_ticks;
    }

    // The UI tire test drives the PWM directly
    if (manual_motor_override) {
        return;
    }

    WheelSetpoints sp;
    if (setpoint_mailbox != NULL && xQueuePeek(setpoint_mailbox, &sp, 0) == pdTRUE) {
        for (int i = 0; i < 4; i++) {
            motors[i].speed = sp.speed[i];
        }
    }

    // Dont move this into the other for loop, we want motors to run simultanious!!
    for (int i = 0; i < 4; i++) { // do for all motor
        if (robot_cmd.movement_enabled == 1) {
            MOTOR_SetSpeed(&motors[i], motors[i].speed, &I_prevs[i]);
        } else {
            MOTOR_SetSpeed(&motors[i], 0, &I_prevs[i]);
        }
    }
}

// res is a 3x1 vector
void NAV_wheelToBody(float* res)
{

    // wheel to body psudeo inverse https://tdpsearch.com/#/tdp/soccer_smallsize__2020__RoboTeam_Twente__0?ref=list
    float r = 0.0275;
    float R = 0.09;

    float psi = PI * 31.f / 180.0f;
    float theta = PI * 45.f / 180.0f;

    float wrf = MOTOR_GetMotorSign(&motors[0]) * MOTOR_ReadTicksPerSecond(&motors[0]) / 48.f * 2.0f * PI;
    float wlf = MOTOR_GetMotorSign(&motors[1]) * MOTOR_ReadTicksPerSecond(&motors[1]) / 48.f * 2.0f * PI;
    float wlb = MOTOR_GetMotorSign(&motors[2]) * MOTOR_ReadTicksPerSecond(&motors[2]) / 48.f * 2.0f * PI;
    float wrb = MOTOR_GetMotorSign(&motors[3]) * MOTOR_ReadTicksPerSecond(&motors[3]) / 48.f * 2.0f * PI;

    // motors[0].speed = wrf;
    // motors[1].speed = wlf;
    // motors[2].speed = wlb;
    // motors[3].speed = wrb;

    float cos_psi = arm_cos_f32(psi);
    float cos_theta = arm_cos_f32(theta);
    float sin_psi = arm_sin_f32(psi);
    float sin_theta = arm_sin_f32(theta);

    float denom1 = 2.0f * (cos_psi * cos_psi + cos_theta * cos_theta);

    float m11 = r * cos_psi / denom1;
    float m12 = r * cos_theta / denom1;
    float m13 = r * -cos_theta / denom1;
    float m14 = r * -cos_psi / denom1;

    float denom2 = 2.0f * (sin_psi + sin_theta);

    float m21 = r * 1.f / denom2;
    float m22 = r * -1.f / denom2;
    float m23 = r * -1.f / denom2;
    float m24 = r * 1.f / denom2;

    float denom3 = 2 * R * (sin_psi + sin_theta);

    float m31 = sin_theta / denom3;
    float m32 = sin_psi / denom3;
    float m33 = sin_psi / denom3;
    float m34 = sin_theta / denom3;

    float u = wrf * m11 + wrb * m12 + wlb * m13 + wlf * m14;
    float v = wrf * m21 + wrb * m22 + wlb * m23 + wlf * m24;
    float w = wrf * m31 + wrb * m32 + wlb * m33 + wlf * m34;

    res[0] = u;
    res[1] = v;
    res[2] = w;
}

void NAV_steer(float u, float v, float w)
{
    // Ref: https://tdpsearch.com/#/tdp/soccer_smallsize__2020__RoboTeam_Twente__0?ref=list
    // wheels RF, RB, LB, LF
    // wheel direction is RF forward vector toward dribbler
    // u forward toward dribbler
    // v to the sides
    // w angle from LF to LB to RB to RF

    // u is x in robot frame
    // v is y in robot frame

    float psi = PI * 31.f / 180.0f;
    float theta = PI * 45.f / 180.0f;
    // r is wheel radius, R is chasis radius, currently 1 because idc and
    // our speeds are currently not a real unit i.e. ticks/second and not meter/second
    float r = 1.f;
    float R = 1.f;

    float wrf = 1.0 / r * (u * arm_cos_f32(psi) + v * arm_sin_f32(psi) + w * R);
    float wrb = 1.0 / r * (u * arm_cos_f32(theta) - v * arm_sin_f32(theta) + w * R);
    float wlb = 1.0 / r * (-u * arm_cos_f32(theta) - v * arm_sin_f32(theta) + w * R);
    float wlf = 1.0 / r * (-u * arm_cos_f32(psi) + v * arm_sin_f32(psi) + w * R);

    // Wheel-space saturation: scale all wheels proportionally to preserve velocity ratio
    const float WHEEL_MAX = 400.0f;
    float max_wheel = fabsf(wrf);
    if (fabsf(wrb) > max_wheel) max_wheel = fabsf(wrb);
    if (fabsf(wlb) > max_wheel) max_wheel = fabsf(wlb);
    if (fabsf(wlf) > max_wheel) max_wheel = fabsf(wlf);

    if (max_wheel > WHEEL_MAX) {
        float scale = WHEEL_MAX / max_wheel;
        wrf *= scale;
        wrb *= scale;
        wlb *= scale;
        wlf *= scale;
    }

    publish_setpoints(wrf, wlf, wlb, wrb);
}

void NAV_Direction(DIRECTION dir)
{
    switch (dir) {
    case UP:
        MOTOR_PWMStart(&motors[0]);
        break;
    case DOWN:
        MOTOR_PWMStart(&motors[1]);
        break;
    case LEFT:
        MOTOR_PWMStart(&motors[2]);
        break;
    case RIGHT:
        MOTOR_PWMStart(&motors[3]);
        break;
    }
}

void NAV_Stop()
{
    MOTOR_PWMStop(&motors[0]);
    MOTOR_PWMStop(&motors[1]);
    MOTOR_PWMStop(&motors[2]);
    MOTOR_PWMStop(&motors[3]);
}

float speed = 0;

void NAV_TestMovement() { NAV_steer(1, 0, 0); }

void NAV_DisableMovement()
{
    NAV_LOCK();
    robot_cmd.movement_enabled = 0;
    NAV_UNLOCK();
}

void NAV_EnableMovement()
{
    NAV_LOCK();
    robot_cmd.movement_enabled = 1;
    NAV_UNLOCK();
}

/* Runs in the motion task, with nav_lock held */
void NAV_HandleCommand(RobotCommand* cmd)
{
    // Enable auto charging on the first command from software,
    // so it doesn't have to be turned on by hand through the UI.
    if (!software_connected) {
        software_connected = true;
        LOG_INFO("First software command received, enabling automatic kicker charging\r\n");
        KICKER_SetRechargeAutomatically(true);
        KICKER_ChargeStart();
    }

    switch (cmd->action_type) {
    case ACTION_TYPE_STOP:
        NAV_DisableMovement();
        break;
    case ACTION_TYPE_MOVE_TO: {

        if(cmd->angular_vel == 1)
        {
            NAV_RunDribbler();
        }
        else
        {
            NAV_StopDribbler();
        }

        NAV_SetMovement(cmd, NAV_POSITION_MOVEMENT);
    } break;

    case ACTION_TYPE_MOVE: {

        NAV_SetMovement(cmd, NAV_VELOCITY_MOVEMENT);

    } break;
    case ACTION_TYPE_ROTATE:
        break;
    case ACTION_TYPE_KICK: ;

        /*
        // First bit is set -> hard/soft kick
        // if second bit -> chip/straight kick mode
        if(check_bit(cmd->kick_speed, 0u))
        {
            kickerSpeed = KICKER_SPEED_STRAIGHT_PASS;
        }
        else
        {
            kickerSpeed = KICKER_SPEED_STRAIGHT_GOAL;
        }

        if(check_bit(cmd->kick_speed, 1u))
        {
            KICKER_SetKickerMode(KICKER_CHIPPER);
            kickerSpeed = KICKER_SPEED_CHIP_PASS;
        }
        else
        {
            KICKER_SetKickerMode(KICKER_STRAIGHT);
        }
        */
        float speed_mps = (float)(cmd->kick_speed & 0x03FF) / 100.0f;
        KickerMode kickmode;

        if (check_bit(cmd->kick_speed, 10U))
        {
            kickmode = KICKER_MODE_CHIPPER;
        }
        else
        {
            kickmode = KICKER_MODE_STRAIGHT;
        }

        if (check_bit(cmd->kick_speed, 11U))
        {
            KICKER_QueueKick(kickmode, speed_mps);
        }
        else {
            KICKER_CancelQueuedKick();
        }

        NAV_SetMovement(cmd, NAV_POSITION_MOVEMENT);
        break;
    default:
        LOG_ERROR("Not known command: %i\r\n", cmd->action_type);
        break;
    }
}

/*
 * Private function implementations
 */

uint8_t check_bit(int32_t val, uint8_t n)
{
    uint8_t bit = (val & (1u << n)) != 0;

    return bit;
}

void NAV_SetMovement(RobotCommand* cmd, MovementType movementType)
{
    NAV_EnableMovement();
    NAV_SetMovementType(movementType);

    if (movementType == NAV_POSITION_MOVEMENT)
    {
        NAV_GoToAction(cmd);
    }
    else if (movementType == NAV_VELOCITY_MOVEMENT)
    {
        if(cmd->angular_vel == 1)
        {
            if (dribblerRunning)
            {
                NAV_StopDribbler();
            }
            else
            {
                NAV_RunDribbler();
            }
        }

        const int32_t speed = cmd->kick_speed;
        const int32_t vx = cmd->direction_x;
        const int32_t vy = cmd->direction_y;
        const int32_t angle = cmd->dest_w;

        robot_cmd.x = vx * speed;
        robot_cmd.y = vy * speed;
        robot_cmd.w = ((float)angle) / 1000.f;
    }
}

void NAV_GoToAction(RobotCommand* cmd)
{
    // Only initialised on first run since static
    // Large values to always respect first vision data received
    static int32_t prev_cam_x = 2147483647;
    static int32_t prev_cam_y = 2147483647;
    static int32_t prev_cam_w = 2147483647;

    const int32_t nav_x = cmd->dest_x;
    const int32_t nav_y = cmd->dest_y;
    const int32_t nav_w = cmd->dest_w;

    const int32_t cam_x = cmd->pos_x;
    const int32_t cam_y = cmd->pos_y;
    const int32_t cam_w = cmd->pos_w;

    // Within the robot we work in meters
    // Angle is scaled by 1000 before sent to robot.
    const float f_nav_x = ((float)nav_x) / 1000.f;
    const float f_nav_y = ((float)nav_y) / 1000.f;
    const float f_nav_w = ((float)nav_w) / 1000.f;

    const float f_cam_x = ((float)cam_x) / 1000.f;
    const float f_cam_y = ((float)cam_y) / 1000.f;
    const float f_cam_w = ((float)cam_w) / 1000.f;

    robot_cmd.x = f_nav_x;
    robot_cmd.y = f_nav_y;
    robot_cmd.w = f_nav_w;

    // -- Vision update --

    int32_t diff = prev_cam_x - cam_x + prev_cam_y - cam_y + prev_cam_w - cam_w;

    if (abs(diff) < 2) {
        // If the vision position is exactly the same as last time it is likely not updated information.
        // Ignore old information
        // LOG_INFO("ignoring vision %d\r\n", diff);
        return;
    }

    prev_cam_x = cam_x;
    prev_cam_y = cam_y;
    prev_cam_w = cam_w;

    STATE_FusionEKFVisionUpdate(f_cam_x, f_cam_y, f_cam_w);
}

/*
   Set position for robot to move to in (meter)

   Can be used in demos when there is no vision / software updates
*/
void NAV_SetCommandPosition(float nav_x, float nav_y, float nav_z)
{
    NAV_LOCK();
    robot_cmd.x = nav_x;
    robot_cmd.y = nav_y;
    robot_cmd.w = nav_z;
    NAV_UNLOCK();
}

/*
 * Drives each wheel directly, bypassing the PI loops. Runs in the UI task,
 * so the motor task is told to leave the PWM alone while it runs.
 */
void NAV_TEST_TireTest()
{
    const int us_to_sec = 50000;
    manual_motor_override = true;

    for (int i = 0; i < 4; i++) {
        LOG_INFO("Motor %d clockwise (forward)...\r\n", i);
        float zero = 0;
        setDirection(&motors[i], 80);
        MOTOR_SendPWM(&motors[i], 0.2);
        COMMON_Wait(us_to_sec);
        MOTOR_SendPWM(&motors[i], 0);
    }

    for (int i = 0; i < 4; i++) {
        LOG_INFO("Motor %d counterclockwise (backwards)...\r\n", i);
        float zero = 0;
        setDirection(&motors[i], -80);
        MOTOR_SendPWM(&motors[i], 0.2);
        COMMON_Wait(us_to_sec);
        MOTOR_SendPWM(&motors[i], 0);
    }

    manual_motor_override = false;
}

void set_motors(float m1, float m2, float m3, float m4)
{
    publish_setpoints(m1 * 100.f, m2 * 100.f, m3 * 100.f, m4 * 100.f);
}

void NAV_StopDribbler() {
    // LOG_DEBUG("stop dirbling\r\n");
    NAV_LOCK();
    dribblerRunning = false;
    HAL_GPIO_WritePin(DRIBBLER_GPIO_Port, DRIBBLER_Pin, GPIO_PIN_RESET);
    NAV_UNLOCK();
}

void NAV_RunDribbler() {
    // LOG_DEBUG("dirbling\r\n");
    NAV_LOCK();
    dribblerRunning = true;
    HAL_GPIO_WritePin(DRIBBLER_GPIO_Port, DRIBBLER_Pin, GPIO_PIN_SET);
    NAV_UNLOCK();
}

void NAV_TestDribbler()
{
    NAV_RunDribbler();
    HAL_Delay(2000);
    NAV_StopDribbler();
}

void NAV_TEST_pwm()
{
    float speed = 0.15;
    MOTOR_SendPWM(&motors[0], speed);
    MOTOR_SendPWM(&motors[1], speed);
    MOTOR_SendPWM(&motors[2], speed);
    MOTOR_SendPWM(&motors[3], speed);
}

void NAV_TEST_Set_robot_cmd(float x, float y, float w)
{
    NAV_LOCK();
    robot_cmd.x = x;
    robot_cmd.y = y;
    robot_cmd.w = w;
    NAV_UNLOCK();
}

void NAV_SetMovementType(MovementType type)
{
    NAV_LOCK();
    currentMovementType = type;
    NAV_UNLOCK();
}

/*
 * Reads the IMU and runs the EKF prediction step. If an IMU read fails the
 * prediction is skipped for this cycle (and counted), the controller still runs
 * on the current estimate.
 */
static void inertial_update(void)
{
    IMU_AccelVec3 acc = IMU_read_accel_mps2();
    bool ok = IMU_LastReadOk();
    IMU_GyroVec3 gyr = IMU_read_gyro_radps();
    ok = ok && IMU_LastReadOk();

    if (!ok) {
        imu_skipped_updates++;
        return;
    }
    STATE_FusionEKFIntertialUpdate(acc, gyr);
}

void NAV_VelocityMovementUpdate()
{
    if (STATE_is_calibrated() != 1)
    {
        return;
    }

    inertial_update();
    float x = NAV_GetNavX();
    float y = NAV_GetNavY();
    float w = NAV_GetNavW();

    POS_velocity_control(x,y,w);
    // NAV_steer(x, y, w);
}

void NAV_PositionMovementUpdate()
{
    if (STATE_is_calibrated() != 1)
    {
        return;
    }

    inertial_update();
    float x = NAV_GetNavX();
    float y = NAV_GetNavY();
    float w = NAV_GetNavW();

    POS_go_to_position_lqr(x,y,w);
}

void NAV_MovementUpdate()
{
    if (currentMovementType == NAV_POSITION_MOVEMENT)
    {
        NAV_PositionMovementUpdate();
    }
    else if (currentMovementType == NAV_VELOCITY_MOVEMENT)
    {
        NAV_VelocityMovementUpdate();
    }
}

float NAV_GetNavX() { return robot_cmd.x; }

float NAV_GetNavY() { return robot_cmd.y; }

float NAV_GetNavW() { return robot_cmd.w; }
