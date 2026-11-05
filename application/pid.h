#ifndef __PID_H
#define __PID_H

typedef struct
{
  float kp;
  float ki;
  float kd;
  float err;
  float err_last;
  float integral;
  float output;
}PID_TypeDef;

void PID_Init(PID_TypeDef *pid, float kp, float ki, float kd);
int16_t PID_Calc(PID_TypeDef *pid, float target, float feedback);

#endif