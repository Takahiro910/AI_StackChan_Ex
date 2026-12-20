#include "ServoCustom.h"

// 首の可動範囲（中心からの ±度）。ビルドフラグで変えられる。
// 範囲外の指示は端で止める。機構に当てないための安全網で、視線追従（±15° / ±10°）には効かない。
#ifndef SERVO_PAN_LIMIT
#define SERVO_PAN_LIMIT 90
#endif
#ifndef SERVO_TILT_LIMIT
#define SERVO_TILT_LIMIT 90
#endif

static int clampDeg(int v, int limit){
  if(v > limit) return limit;
  if(v < -limit) return -limit;
  return v;
}

void ServoCustom::moveToOrigin(){
  moveXY(_init_param.servo[AXIS_X].start_degree, _init_param.servo[AXIS_Y].start_degree, 1000);
}

void ServoCustom::moveTo(int degX, int degY){
  moveTo(degX, degY, 1000);
}

void ServoCustom::moveTo(int degX, int degY, uint32_t millis_for_move){
  degX = clampDeg(degX, SERVO_PAN_LIMIT);
  degY = clampDeg(degY, SERVO_TILT_LIMIT);
  moveXY(_init_param.servo[AXIS_X].start_degree + degX, _init_param.servo[AXIS_Y].start_degree + degY, millis_for_move);
}
