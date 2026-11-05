#include "pid.h"

void PID_Init(PID_TypeDef *pid, float kp, float ki, float kd)
{
  pid->kp = kp;
  pid->ki = ki;
  pid->kd = kd;
  pid->err = 0;
  pid->err_last =0;
  pid->integral =0;
  pid->output =0;
}

int16_t PID_Calc(PID_TypeDef *pid, float target, float feedback)
{
  pid->err = target - feedback;
  pid->integral += pid->err;
  pid->output = pid->kp * pid->err + pid->ki * pid->integral + pid->kd * (pid->err - pid->err_last);
  pid->err_last = pid->err;

  // M3508电流限幅，C620电流范围 -16384 ~ 16384
  if(pid->output > 16384) pid->output =16384;
  if(pid->output < -16384) pid->output =-16384;
  return (int16_t)pid->output;
}