#pragma once

namespace Control
{

float clamp(float value, float limit);

class Pid
{
   public:
    struct Config
    {
        float kp;
        float ki;
        float kd;
        float output_limit;    // 夹输出
        float integral_limit;  // 夹积分
        float dt;
    } config;  // 定义和创建变量

    struct State
    {
        float target      = 0.0f;
        float measurement = 0.0f;
        float error       = 0.0f;

        float last_measurement = 0.0f;
        float integral         = 0.0f;

        float p_output = 0.0f;
        float i_output = 0.0f;
        float d_output = 0.0f;
        float output   = 0.0f;
    } state;  // 定义和创建变量

    explicit Pid(float kp, float ki, float kd, float output_limit, float integral_limit, float dt)
        : config{kp, ki, kd, output_limit, integral_limit, dt}
    {
    }  // constructor
    float update(float measurement);
    void reset();
    void setTarget(float target) { state.target = target; };
    void updatePidConfig(float kp, float ki, float kd)
    {
        config.kp = kp;
        config.ki = ki;
        config.kd = kd;
    };
};
}  // namespace Control