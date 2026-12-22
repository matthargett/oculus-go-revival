// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Private, inherited SOCK_SEQPACKET pair. Index 0 is accelerometer, 1 gyro.
// Commands and samples share a flush cookie ordered by the producer.
struct SensorRate { int64_t period[2]; int flush; };
struct SensorSample { int64_t ns; float axis[3]; int kind,flush,ready; };
