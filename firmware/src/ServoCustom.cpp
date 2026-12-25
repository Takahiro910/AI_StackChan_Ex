#include "ServoCustom.h"

// 首の可動範囲（中心からの ±度）。ビルドフラグで変えられる。
// 範囲外の指示は端で止める。機構に当てないための安全網で、視線追従（±15° / ±10°）には効かない。
#ifndef SERVO_PAN_LIMIT
#define SERVO_PAN_LIMIT 90
#endif
#ifndef SERVO_TILT_LIMIT
#define SERVO_TILT_LIMIT 90
#endif

// チルトの向き。moveTo の degY は＋を下向きとする。取り付けの向きで上下が逆になる機体では -1 にする。
#ifndef SERVO_TILT_SIGN
#define SERVO_TILT_SIGN 1
#endif

static int clampDeg(int v, int limit){
  if(v > limit) return limit;
  if(v < -limit) return -limit;
  return v;
}

void ServoCustom::setTrim(int pan, int tilt){
  _init_param.servo[AXIS_X].offset += pan - _trim_pan;
  _init_param.servo[AXIS_Y].offset += SERVO_TILT_SIGN * (tilt - _trim_tilt);
  _trim_pan = pan;
  _trim_tilt = tilt;
}

int ServoCustom::trimOffsetX() const { return _trim_pan; }
int ServoCustom::trimOffsetY() const { return SERVO_TILT_SIGN * _trim_tilt; }

void ServoCustom::moveToOrigin(){
  moveXY(_init_param.servo[AXIS_X].start_degree, _init_param.servo[AXIS_Y].start_degree, 1000);
}

void ServoCustom::moveTo(int degX, int degY){
  moveTo(degX, degY, 1000);
}

void ServoCustom::moveTo(int degX, int degY, uint32_t millis_for_move){
  degX = clampDeg(degX, SERVO_PAN_LIMIT);
  degY = clampDeg(degY, SERVO_TILT_LIMIT);
  moveXY(_init_param.servo[AXIS_X].start_degree + degX, _init_param.servo[AXIS_Y].start_degree + SERVO_TILT_SIGN * degY, millis_for_move);
}
