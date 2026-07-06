#ifndef MAX30102_ALGORITHM_H
#define MAX30102_ALGORITHM_H

#include <stdint.h>

#define MAX30102_FS             100
#define MAX30102_BUFFER_SIZE    (MAX30102_FS * 5)
#define MAX30102_MA4_SIZE         4
#define MAX30102_HAMMING_SIZE     5

#ifndef max30102_min
#define max30102_min(x, y) ((x) < (y) ? (x) : (y))
#endif

void maxim_heart_rate_and_oxygen_saturation(uint32_t *pun_ir_buffer,
                                            int32_t n_ir_buffer_length,
                                            uint32_t *pun_red_buffer,
                                            int32_t *pn_spo2,
                                            int8_t *pch_spo2_valid,
                                            int32_t *pn_heart_rate,
                                            int8_t *pch_hr_valid);

#endif
