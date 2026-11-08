#pragma once

#ifndef MODULES_PID_HPP
#define MODULES_PID_HPP
namespace Control
{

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
    float update(float measurement);                          // calculate
    void Reset();                                             // 清积分，算微分用的东西
    void setTarget(float target) { state.target = target; };  // 设置目标值

   private:
    float Clamp(float value, float limit);
};
}  // namespace Control

#endif  // MODULES_PID_HPP