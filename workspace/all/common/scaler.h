// scaler: the scaler function type and the scalers scaler.c provides.

#ifndef SCALER_H
#define SCALER_H
#include <stdint.h>

typedef void scaler_t(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp, uint32_t dw,
                      uint32_t dh, uint32_t dp);

#ifdef HAS_NEON

void scale1x1_n16(void *__restrict src_arg, void *__restrict dst_arg, uint32_t sw, uint32_t sh_arg, uint32_t sp_arg,
                  uint32_t dw, uint32_t dh, uint32_t dp_arg);
void scale2x2_n16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp_arg, uint32_t dw,
                  uint32_t dh, uint32_t dp_arg);
void scale3x3_n16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp_arg, uint32_t dw,
                  uint32_t dh, uint32_t dp_arg);
void scale4x4_n16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp_arg, uint32_t dw,
                  uint32_t dh, uint32_t dp_arg);
void scale5x5_n16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp, uint32_t dw,
                  uint32_t dh, uint32_t dp);
void scale6x6_n16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp, uint32_t dw,
                  uint32_t dh, uint32_t dp);
#endif

#endif
