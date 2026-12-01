// scaler: fits a core's frame to the screen. NEON assembly for the integer
// scales, plain C for the rest.

#include "platform.h"
#include "scaler.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SCALER_SRC_W_MAX ((uint32_t) INT16_MAX)

static void scale1x_c16(void *__restrict src_arg, void *__restrict dst_arg, uint32_t sw, uint32_t sh_arg,
                        uint32_t sp_arg, uint32_t dp_arg, uint32_t ymul)
{
    if ((sw != 0U) && (sh_arg != 0U) && (ymul != 0U))
    {
        void *__restrict src = src_arg;
        void *__restrict dst = dst_arg;
        uint32_t sh = sh_arg;
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t swl = sw * sizeof(uint16_t);
        if (sp == 0U)
        {
            sp = swl;
        }
        if (dp == 0U)
        {
            dp = swl;
        }
        if ((ymul == 1U) && (swl == sp) && (sp == dp))
        {
            (void) memcpy(dst, src, sp * sh);
        }
        else
        {
            if (swl > dp)
            {
                swl = dp;
            }
            while (sh > 0U)
            {
                for (uint32_t i = ymul; i > 0U; i--)
                {
                    (void) memcpy(dst, src, swl);
                    dst = &((uint8_t *) dst)[dp];
                }
                sh--;
                src = &((uint8_t *) src)[sp];
            }
        }
    }
}

static void scale1x1_c16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp, uint32_t dp)
{
    scale1x_c16(src, dst, sw, sh, sp, dp, 1);
}

static void scale2x_c16(void *__restrict src_arg, void *__restrict dst_arg, uint32_t sw, uint32_t sh_arg,
                        uint32_t sp_arg, uint32_t dp_arg, uint32_t ymul)
{
    if ((sw != 0U) && (sh_arg != 0U) && (ymul != 0U))
    {
        void *__restrict src = src_arg;
        void *__restrict dst = dst_arg;
        uint32_t sh = sh_arg;
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t x;
        uint32_t swl = sw * sizeof(uint16_t);
        if (sp == 0U)
        {
            sp = swl;
        }
        swl *= 2U;
        if (dp == 0U)
        {
            dp = swl;
        }
        while (sh > 0U)
        {
            const uint32_t *s = (const uint32_t *__restrict) src;
            uint32_t *d = (uint32_t *__restrict) dst;
            uint32_t dx = 0;
            for (x = 0; x < (sw / 2U); x++)
            {
                uint32_t pix = s[x];
                uint32_t dpix1 = (pix & 0x0000FFFFU) | (pix << 16U);
                uint32_t dpix2 = (pix & 0xFFFF0000U) | (pix >> 16U);
                d[dx] = dpix1;
                d[dx + 1U] = dpix2;
                dx += 2U;
            }
            if ((sw & 1U) != 0U)
            {
                const uint16_t *s16 = (const uint16_t *) s;
                uint16_t pix16 = s16[x * 2U];
                d[dx] = (uint32_t) pix16 | ((uint32_t) pix16 << 16U);
            }
            const void *__restrict dstsrc = dst;
            dst = &((uint8_t *) dst)[dp];
            for (uint32_t i = ymul - 1U; i > 0U; i--)
            {
                (void) memcpy(dst, dstsrc, swl);
                dst = &((uint8_t *) dst)[dp];
            }
            sh--;
            src = &((uint8_t *) src)[sp];
        }
    }
}

static void scale2x2_c16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp, uint32_t dp)
{
    scale2x_c16(src, dst, sw, sh, sp, dp, 2);
}

static void scale3x_c16(void *__restrict src_arg, void *__restrict dst_arg, uint32_t sw, uint32_t sh_arg,
                        uint32_t sp_arg, uint32_t dp_arg, uint32_t ymul)
{
    if ((sw != 0U) && (sh_arg != 0U) && (ymul != 0U))
    {
        void *__restrict src = src_arg;
        void *__restrict dst = dst_arg;
        uint32_t sh = sh_arg;
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t x;
        uint32_t dpix1;
        uint32_t swl = sw * sizeof(uint16_t);
        if (sp == 0U)
        {
            sp = swl;
        }
        swl *= 3U;
        if (dp == 0U)
        {
            dp = swl;
        }
        while (sh > 0U)
        {
            const uint32_t *s = (const uint32_t *__restrict) src;
            uint32_t *d = (uint32_t *__restrict) dst;
            uint32_t dx = 0;
            for (x = 0; x < (sw / 2U); x++)
            {
                uint32_t pix = s[x];
                dpix1 = (pix & 0x0000FFFFU) | (pix << 16U);
                uint32_t dpix2 = (pix & 0xFFFF0000U) | (pix >> 16U);
                d[dx] = dpix1;
                d[dx + 1U] = pix;
                d[dx + 2U] = dpix2;
                dx += 3U;
            }
            if ((sw & 1U) != 0U)
            {
                const uint16_t *s16 = (const uint16_t *) s;
                uint16_t *d16 = (uint16_t *) d;
                uint16_t pix16 = s16[x * 2U];
                dpix1 = (uint32_t) pix16 | ((uint32_t) pix16 << 16U);
                d[dx] = dpix1;
                d16[(dx + 1U) * 2U] = pix16;
            }
            const void *__restrict dstsrc = dst;
            dst = &((uint8_t *) dst)[dp];
            for (uint32_t i = ymul - 1U; i > 0U; i--)
            {
                (void) memcpy(dst, dstsrc, swl);
                dst = &((uint8_t *) dst)[dp];
            }
            sh--;
            src = &((uint8_t *) src)[sp];
        }
    }
}

static void scale3x3_c16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp, uint32_t dp)
{
    scale3x_c16(src, dst, sw, sh, sp, dp, 3);
}

static void scale4x_c16(void *__restrict src_arg, void *__restrict dst_arg, uint32_t sw, uint32_t sh_arg,
                        uint32_t sp_arg, uint32_t dp_arg, uint32_t ymul)
{
    if ((sw != 0U) && (sh_arg != 0U) && (ymul != 0U))
    {
        void *__restrict src = src_arg;
        void *__restrict dst = dst_arg;
        uint32_t sh = sh_arg;
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t x;
        uint32_t dpix1;
        uint32_t swl = sw * sizeof(uint16_t);
        if (sp == 0U)
        {
            sp = swl;
        }
        swl *= 4;
        if (dp == 0U)
        {
            dp = swl;
        }
        while (sh > 0U)
        {
            const uint32_t *s = (const uint32_t *__restrict) src;
            uint32_t *d = (uint32_t *__restrict) dst;
            uint32_t dx = 0;
            for (x = 0; x < (sw / 2U); x++)
            {
                uint32_t pix = s[x];
                dpix1 = (pix & 0x0000FFFFU) | (pix << 16U);
                uint32_t dpix2 = (pix & 0xFFFF0000U) | (pix >> 16U);
                d[dx] = dpix1;
                d[dx + 1U] = dpix1;
                d[dx + 2U] = dpix2;
                d[dx + 3U] = dpix2;
                dx += 4U;
            }
            if ((sw & 1U) != 0U)
            {
                const uint16_t *s16 = (const uint16_t *) s;
                uint16_t pix16 = s16[x * 2U];
                dpix1 = (uint32_t) pix16 | ((uint32_t) pix16 << 16U);
                d[dx] = dpix1;
                d[dx + 1U] = dpix1;
            }
            const void *__restrict dstsrc = dst;
            dst = &((uint8_t *) dst)[dp];
            for (uint32_t i = ymul - 1U; i > 0U; i--)
            {
                (void) memcpy(dst, dstsrc, swl);
                dst = &((uint8_t *) dst)[dp];
            }
            sh--;
            src = &((uint8_t *) src)[sp];
        }
    }
}

static void scale4x4_c16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp, uint32_t dp)
{
    scale4x_c16(src, dst, sw, sh, sp, dp, 4);
}

static void scale5x_c16(void *__restrict src_arg, void *__restrict dst_arg, uint32_t sw, uint32_t sh_arg,
                        uint32_t sp_arg, uint32_t dp_arg, uint32_t ymul)
{
    if ((sw != 0U) && (sh_arg != 0U) && (ymul != 0U))
    {
        void *__restrict src = src_arg;
        void *__restrict dst = dst_arg;
        uint32_t sh = sh_arg;
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t x;
        uint32_t dpix1;
        uint32_t swl = sw * sizeof(uint16_t);
        if (sp == 0U)
        {
            sp = swl;
        }
        swl *= 5;
        if (dp == 0U)
        {
            dp = swl;
        }
        while (sh > 0U)
        {
            const uint32_t *s = (const uint32_t *__restrict) src;
            uint32_t *d = (uint32_t *__restrict) dst;
            uint32_t dx = 0;
            for (x = 0; x < (sw / 2U); x++)
            {
                uint32_t pix = s[x];
                dpix1 = (pix & 0x0000FFFFU) | (pix << 16U);
                uint32_t dpix2 = (pix & 0xFFFF0000U) | (pix >> 16U);
                d[dx] = dpix1;
                d[dx + 1U] = dpix1;
                d[dx + 2U] = pix;
                d[dx + 3U] = dpix2;
                d[dx + 4U] = dpix2;
                dx += 5U;
            }
            if ((sw & 1U) != 0U)
            {
                const uint16_t *s16 = (const uint16_t *) s;
                uint16_t *d16 = (uint16_t *) d;
                uint16_t pix16 = s16[x * 2U];
                dpix1 = (uint32_t) pix16 | ((uint32_t) pix16 << 16U);
                d[dx] = dpix1;
                d[dx + 1U] = dpix1;
                d16[(dx + 2U) * 2U] = pix16;
            }
            const void *__restrict dstsrc = dst;
            dst = &((uint8_t *) dst)[dp];
            for (uint32_t i = ymul - 1U; i > 0U; i--)
            {
                (void) memcpy(dst, dstsrc, swl);
                dst = &((uint8_t *) dst)[dp];
            }
            sh--;
            src = &((uint8_t *) src)[sp];
        }
    }
}

static void scale6x_c16(void *__restrict src_arg, void *__restrict dst_arg, uint32_t sw, uint32_t sh_arg,
                        uint32_t sp_arg, uint32_t dp_arg, uint32_t ymul)
{
    if ((sw != 0U) && (sh_arg != 0U) && (ymul != 0U))
    {
        void *__restrict src = src_arg;
        void *__restrict dst = dst_arg;
        uint32_t sh = sh_arg;
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t x;
        uint32_t dpix1;
        uint32_t swl = sw * sizeof(uint16_t);
        if (sp == 0U)
        {
            sp = swl;
        }
        swl *= 6;
        if (dp == 0U)
        {
            dp = swl;
        }
        while (sh > 0U)
        {
            const uint32_t *s = (const uint32_t *__restrict) src;
            uint32_t *d = (uint32_t *__restrict) dst;
            uint32_t dx = 0;
            for (x = 0; x < (sw / 2U); x++)
            {
                uint32_t pix = s[x];
                dpix1 = (pix & 0x0000FFFFU) | (pix << 16U);
                uint32_t dpix2 = (pix & 0xFFFF0000U) | (pix >> 16U);
                d[dx] = dpix1;
                d[dx + 1U] = dpix1;
                d[dx + 2U] = dpix1;
                d[dx + 3U] = dpix2;
                d[dx + 4U] = dpix2;
                d[dx + 5U] = dpix2;
                dx += 6U;
            }
            if ((sw & 1U) != 0U)
            {
                const uint16_t *s16 = (const uint16_t *) s;
                uint16_t pix16 = s16[x * 2U];
                dpix1 = (uint32_t) pix16 | ((uint32_t) pix16 << 16U);
                d[dx] = dpix1;
                d[dx + 1U] = dpix1;
                d[dx + 2U] = dpix1;
            }
            const void *__restrict dstsrc = dst;
            dst = &((uint8_t *) dst)[dp];
            for (uint32_t i = ymul - 1U; i > 0U; i--)
            {
                (void) memcpy(dst, dstsrc, swl);
                dst = &((uint8_t *) dst)[dp];
            }
            sh--;
            src = &((uint8_t *) src)[sp];
        }
    }
}

#ifdef HAS_NEON

static void memcpy_neon(void *dst, const void *src, uint32_t size)
{
    asm volatile("	bic r4, %[sz], #127	;"
                 "	add r3, %[s], %[sz]	;"
                 "	add r4, %[s], r4	;"
                 "	cmp %[s], r4		;"
                 "	beq 2f			;"
                 "1:	vldmia %[s]!, {q8-q15}	;"
                 "	vstmia %[d]!, {q8-q15}	;"
                 "	cmp %[s], r4		;"
                 "	bne 1b			;"
                 "2:	cmp %[s], r3		;"
                 "	beq 7f			;"
                 "	tst %[sz], #64		;"
                 "	beq 3f			;"
                 "	vldmia %[s]!, {q8-q11}	;"
                 "	vstmia %[d]!, {q8-q11}	;"
                 "	cmp %[s], r3		;"
                 "	beq 7f			;"
                 "3:	tst %[sz], #32		;"
                 "	beq 4f			;"
                 "	vldmia %[s]!, {q12-q13}	;"
                 "	vstmia %[d]!, {q12-q13}	;"
                 "	cmp %[s], r3		;"
                 "	beq 7f			;"
                 "4:	tst %[sz], #16		;"
                 "	beq 5f			;"
                 "	vldmia %[s]!, {q14}	;"
                 "	vstmia %[d]!, {q14}	;"
                 "	cmp %[s], r3		;"
                 "	beq 7f			;"
                 "5:	tst %[sz], #8		;"
                 "	beq 6f			;"
                 "	vldmia %[s]!, {d30}	;"
                 "	vstmia %[d]!, {d30}	;"
                 "	cmp %[s], r3		;"
                 "	beq 7f			;"
                 "6:	ldrh r4, [%[s]],#2	;"
                 "	strh r4, [%[d]],#2	;"
                 "	cmp %[s], r3		;"
                 "	bne 6b			;"
                 "7:				"
                 : [s] "+r"(src), [d] "+r"(dst)
                 : [sz] "r"(size)
                 : "r3", "r4", "q8", "q9", "q10", "q11", "q12", "q13", "q14", "q15", "memory", "cc");
}

void scale1x1_n16(void *__restrict src_arg, void *__restrict dst_arg, uint32_t sw, uint32_t sh_arg, uint32_t sp_arg,
                  uint32_t dw, uint32_t dh, uint32_t dp_arg)
{
    (void) dw;
    (void) dh;
    if ((sw != 0U) && (sh_arg != 0U))
    {
        void *__restrict src = src_arg;
        void *__restrict dst = dst_arg;
        uint32_t sh = sh_arg;
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t swl = sw * sizeof(uint16_t);
        if (sp == 0U)
        {
            sp = swl;
        }
        if (dp == 0U)
        {
            dp = swl;
        }
        if ((((uintptr_t) src & 3U) != 0U) || (((uintptr_t) dst & 3U) != 0U) || ((sp & 3U) != 0U) || ((dp & 3U) != 0U))
        {
            scale1x1_c16(src, dst, sw, sh, sp, dp);
        }
        else
        {
            if ((swl == sp) && (sp == dp))
            {
                memcpy_neon(dst, src, sp * sh);
            }
            else
            {
                if (swl > dp)
                {
                    swl = dp;
                }
                while (sh > 0U)
                {
                    memcpy_neon(dst, src, swl);
                    sh--;
                    src = &((uint8_t *) src)[sp];
                    dst = &((uint8_t *) dst)[dp];
                }
            }
        }
    }
}

void scale2x2_n16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp_arg, uint32_t dw,
                  uint32_t dh, uint32_t dp_arg)
{
    (void) dw;
    (void) dh;
    if ((sw != 0U) && (sh != 0U) && (sw <= SCALER_SRC_W_MAX))
    {
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t swl = sw * sizeof(uint16_t);
        if (sp == 0U)
        {
            sp = swl;
        }
        if (dp == 0U)
        {
            dp = swl * 2U;
        }
        if ((((uintptr_t) src & 3U) != 0U) || (((uintptr_t) dst & 3U) != 0U) || ((sp & 3U) != 0U) || ((dp & 3U) != 0U))
        {
            scale2x2_c16(src, dst, sw, sh, sp, dp);
        }
        else
        {
            uint32_t swl64 = swl & ~63U;
            uint32_t sadd = sp - swl;
            uint32_t dadd = (dp * 2U) - (swl * 2U);
            const uint8_t *finofs = &((const uint8_t *) src)[(sp * sh)];
            asm volatile("1:	add lr, %0, %2		;"
                         "	add r8, %0, %3		;"
                         "	add r9, %1, %7		;"
                         "	cmp %0, lr		;"
                         "	beq 3f			;"
                         "2:	vldmia %0!, {q8-q11}	;"
                         "	vdup.16 d0, d23[3]	;"
                         "	vdup.16 d1, d23[2]	;"
                         "	vext.16 d31, d1,d0,#2	;"
                         "	vdup.16 d0, d23[1]	;"
                         "	vdup.16 d1, d23[0]	;"
                         "	vext.16 d30, d1,d0,#2	;"
                         "	vdup.16 d0, d22[3]	;"
                         "	vdup.16 d1, d22[2]	;"
                         "	vext.16 d29, d1,d0,#2	;"
                         "	vdup.16 d0, d22[1]	;"
                         "	vdup.16 d1, d22[0]	;"
                         "	vext.16 d28, d1,d0,#2	;"
                         "	vdup.16 d0, d21[3]	;"
                         "	vdup.16 d1, d21[2]	;"
                         "	vext.16 d27, d1,d0,#2	;"
                         "	vdup.16 d0, d21[1]	;"
                         "	vdup.16 d1, d21[0]	;"
                         "	vext.16 d26, d1,d0,#2	;"
                         "	vdup.16 d0, d20[3]	;"
                         "	vdup.16 d1, d20[2]	;"
                         "	vext.16 d25, d1,d0,#2	;"
                         "	vdup.16 d0, d20[1]	;"
                         "	vdup.16 d1, d20[0]	;"
                         "	vext.16 d24, d1,d0,#2	;"
                         "	vdup.16 d0, d19[3]	;"
                         "	vdup.16 d1, d19[2]	;"
                         "	vext.16 d23, d1,d0,#2	;"
                         "	vdup.16 d0, d19[1]	;"
                         "	vdup.16 d1, d19[0]	;"
                         "	vext.16 d22, d1,d0,#2	;"
                         "	vdup.16 d0, d18[3]	;"
                         "	vdup.16 d1, d18[2]	;"
                         "	vext.16 d21, d1,d0,#2	;"
                         "	vdup.16 d0, d18[1]	;"
                         "	vdup.16 d1, d18[0]	;"
                         "	vext.16 d20, d1,d0,#2	;"
                         "	vdup.16 d0, d17[3]	;"
                         "	vdup.16 d1, d17[2]	;"
                         "	vext.16 d19, d1,d0,#2	;"
                         "	vdup.16 d0, d17[1]	;"
                         "	vdup.16 d1, d17[0]	;"
                         "	vext.16 d18, d1,d0,#2	;"
                         "	vdup.16 d0, d16[3]	;"
                         "	vdup.16 d1, d16[2]	;"
                         "	vext.16 d17, d1,d0,#2	;"
                         "	vdup.16 d0, d16[1]	;"
                         "	vdup.16 d1, d16[0]	;"
                         "	vext.16 d16, d1,d0,#2	;"
                         "	cmp %0, lr		;"
                         "	vstmia %1!, {q8-q15}	;"
                         "	vstmia r9!, {q8-q15}	;"
                         "	bne 2b			;"
                         "3:	cmp %0, r8		;"
                         "	beq 5f			;"
                         "	tst %3, #32		;"
                         "	beq 4f			;"
                         "	vldmia %0!,{q8-q9}	;"
                         "	vdup.16 d0, d19[3]	;"
                         "	vdup.16 d1, d19[2]	;"
                         "	vext.16 d23, d1,d0,#2	;"
                         "	vdup.16 d0, d19[1]	;"
                         "	vdup.16 d1, d19[0]	;"
                         "	vext.16 d22, d1,d0,#2	;"
                         "	vdup.16 d0, d18[3]	;"
                         "	vdup.16 d1, d18[2]	;"
                         "	vext.16 d21, d1,d0,#2	;"
                         "	vdup.16 d0, d18[1]	;"
                         "	vdup.16 d1, d18[0]	;"
                         "	vext.16 d20, d1,d0,#2	;"
                         "	vdup.16 d0, d17[3]	;"
                         "	vdup.16 d1, d17[2]	;"
                         "	vext.16 d19, d1,d0,#2	;"
                         "	vdup.16 d0, d17[1]	;"
                         "	vdup.16 d1, d17[0]	;"
                         "	vext.16 d18, d1,d0,#2	;"
                         "	vdup.16 d0, d16[3]	;"
                         "	vdup.16 d1, d16[2]	;"
                         "	vext.16 d17, d1,d0,#2	;"
                         "	vdup.16 d0, d16[1]	;"
                         "	vdup.16 d1, d16[0]	;"
                         "	vext.16 d16, d1,d0,#2	;"
                         "	cmp %0, r8		;"
                         "	vstmia %1!, {q8-q11}	;"
                         "	vstmia r9!, {q8-q11}	;"
                         "	beq 5f			;"
                         "4:	ldrh lr, [%0],#2	;"
                         "	orr lr, lr, lsl #16	;"
                         "	cmp %0, r8		;"
                         "	str lr, [%1],#4		;"
                         "	str lr, [r9],#4		;"
                         "	bne 4b			;"
                         "5:	add %0, %0, %4		;"
                         "	add %1, %1, %5		;"
                         "	cmp %0, %6		;"
                         "	bne 1b			"
                         : "+r"(src), "+r"(dst)
                         : "r"(swl64), "r"(swl), "r"(sadd), "r"(dadd), "r"(finofs), "r"(dp)
                         : "r8", "r9", "lr", "q0", "q8", "q9", "q10", "q11", "q12", "q13", "q14", "q15", "memory", "cc");
        }
    }
}

void scale3x3_n16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp_arg, uint32_t dw,
                  uint32_t dh, uint32_t dp_arg)
{
    (void) dw;
    (void) dh;
    if ((sw != 0U) && (sh != 0U) && (sw <= SCALER_SRC_W_MAX))
    {
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t swl = sw * sizeof(uint16_t);
        if (sp == 0U)
        {
            sp = swl;
        }
        if (dp == 0U)
        {
            dp = swl * 3U;
        }
        if ((((uintptr_t) src & 3U) != 0U) || (((uintptr_t) dst & 3U) != 0U) || ((sp & 3U) != 0U) || ((dp & 3U) != 0U))
        {
            scale3x3_c16(src, dst, sw, sh, sp, dp);
        }
        else
        {
            uint32_t swl32 = swl & ~31U;
            uint32_t sadd = sp - swl;
            uint32_t dadd = (dp * 3U) - (swl * 3U);
            const uint8_t *finofs = &((const uint8_t *) src)[(sp * sh)];
            asm volatile("1:	add lr, %0, %2		;"
                         "	add r8, %0, %3		;"
                         "	add r9, %1, %7		;"
                         "	add r10, r9, %7		;"
                         "	cmp %0, lr		;"
                         "	beq 3f			;"
                         "2:	vldmia %0!, {q8-q9}	;"
                         "	vdup.16 d31, d19[3]	;"
                         "	vdup.16 d30, d19[2]	;"
                         "	vdup.16 d29, d19[1]	;"
                         "	vdup.16 d28, d19[0]	;"
                         "	vext.16 d27, d30,d31,#3	;"
                         "	vext.16 d26, d29,d30,#2	;"
                         "	vext.16 d25, d28,d29,#1	;"
                         "	vdup.16 d31, d18[3]	;"
                         "	vdup.16 d30, d18[2]	;"
                         "	vdup.16 d29, d18[1]	;"
                         "	vdup.16 d28, d18[0]	;"
                         "	vext.16 d24, d30,d31,#3	;"
                         "	vext.16 d23, d29,d30,#2	;"
                         "	vext.16 d22, d28,d29,#1	;"
                         "	vdup.16 d31, d17[3]	;"
                         "	vdup.16 d30, d17[2]	;"
                         "	vdup.16 d29, d17[1]	;"
                         "	vdup.16 d28, d17[0]	;"
                         "	vext.16 d21, d30,d31,#3	;"
                         "	vext.16 d20, d29,d30,#2	;"
                         "	vext.16 d19, d28,d29,#1	;"
                         "	vdup.16 d31, d16[3]	;"
                         "	vdup.16 d30, d16[2]	;"
                         "	vdup.16 d29, d16[1]	;"
                         "	vdup.16 d28, d16[0]	;"
                         "	vext.16 d18, d30,d31,#3	;"
                         "	vext.16 d17, d29,d30,#2	;"
                         "	vext.16 d16, d28,d29,#1	;"
                         "	cmp %0, lr		;"
                         "	vstmia %1!, {q8-q13}	;"
                         "	vstmia r9!, {q8-q13}	;"
                         "	vstmia r10!, {q8-q13}	;"
                         "	bne 2b			;"
                         "3:	cmp %0, r8		;"
                         "	beq 5f			;"
                         "4:	ldrh lr, [%0],#2	;"
                         "	orr lr, lr, lsl #16	;"
                         "	cmp %0, r8		;"
                         "	str lr, [%1],#4		;"
                         "	strh lr, [%1],#2	;"
                         "	str lr, [r9],#4		;"
                         "	strh lr, [r9],#2	;"
                         "	str lr, [r10],#4	;"
                         "	strh lr, [r10],#2	;"
                         "	bne 4b			;"
                         "5:	add %0, %0, %4		;"
                         "	add %1, %1, %5		;"
                         "	cmp %0, %6		;"
                         "	bne 1b			"
                         : "+r"(src), "+r"(dst)
                         : "r"(swl32), "r"(swl), "r"(sadd), "r"(dadd), "r"(finofs), "r"(dp)
                         : "r8", "r9", "r10", "lr", "q8", "q9", "q10", "q11", "q12", "q13", "q14", "q15", "memory", "cc");
        }
    }
}

void scale4x4_n16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp_arg, uint32_t dw,
                  uint32_t dh, uint32_t dp_arg)
{
    (void) dw;
    (void) dh;
    if ((sw != 0U) && (sh != 0U) && (sw <= SCALER_SRC_W_MAX))
    {
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t swl = sw * sizeof(uint16_t);
        if (sp == 0U)
        {
            sp = swl;
        }
        if (dp == 0U)
        {
            dp = swl * 4U;
        }
        if ((((uintptr_t) src & 3U) != 0U) || (((uintptr_t) dst & 3U) != 0U) || ((sp & 3U) != 0U) || ((dp & 3U) != 0U))
        {
            scale4x4_c16(src, dst, sw, sh, sp, dp);
        }
        else
        {
            uint32_t swl32 = swl & ~31U;
            uint32_t sadd = sp - swl;
            uint32_t dadd = (dp * 4U) - (swl * 4U);
            const uint8_t *finofs = &((const uint8_t *) src)[(sp * sh)];
            asm volatile("1:	add lr, %0, %2		;"
                         "	add r8, %0, %3		;"
                         "	add r9, %1, %7		;"
                         "	add r10, r9, %7		;"
                         "	add r11, r10, %7	;"
                         "	cmp %0, lr		;"
                         "	beq 3f			;"
                         "2:	vldmia %0!,{q8-q9}	;"
                         "	vdup.16 d31,d19[3]	;"
                         "	vdup.16 d30,d19[2]	;"
                         "	vdup.16 d29,d19[1]	;"
                         "	vdup.16 d28,d19[0]	;"
                         "	vdup.16 d27,d18[3]	;"
                         "	vdup.16 d26,d18[2]	;"
                         "	vdup.16 d25,d18[1]	;"
                         "	vdup.16 d24,d18[0]	;"
                         "	vdup.16 d23,d17[3]	;"
                         "	vdup.16 d22,d17[2]	;"
                         "	vdup.16 d21,d17[1]	;"
                         "	vdup.16 d20,d17[0]	;"
                         "	vdup.16 d19,d16[3]	;"
                         "	vdup.16 d18,d16[2]	;"
                         "	vdup.16 d17,d16[1]	;"
                         "	vdup.16 d16,d16[0]	;"
                         "	cmp %0, lr		;"
                         "	vstmia %1!,{q8-q15}	;"
                         "	vstmia r9!,{q8-q15}	;"
                         "	vstmia r10!,{q8-q15}	;"
                         "	vstmia r11!,{q8-q15}	;"
                         "	bne 2b			;"
                         "3:	cmp %0, r8		;"
                         "	beq 5f			;"
                         "4:	ldrh lr, [%0],#2	;"
                         "	vdup.16 d16, lr		;"
                         "	cmp %0, r8		;"
                         "	vstmia %1!, {d16}	;"
                         "	vstmia r9!, {d16}	;"
                         "	vstmia r10!, {d16}	;"
                         "	vstmia r11!, {d16}	;"
                         "	bne 4b			;"
                         "5:	add %0, %0, %4		;"
                         "	add %1, %1, %5		;"
                         "	cmp %0, %6		;"
                         "	bne 1b			"
                         : "+r"(src), "+r"(dst)
                         : "r"(swl32), "r"(swl), "r"(sadd), "r"(dadd), "r"(finofs), "r"(dp)
                         : "r8", "r9", "r10", "r11", "lr", "q8", "q9", "q10", "q11", "q12", "q13", "q14", "q15", "memory",
                           "cc");
        }
    }
}

static void scale5x_n16line(const void *src, void *dst, uint32_t swl)
{
    asm volatile("	bic r4, %2, #15		;"
                 "	add r3, %0, %2		;"
                 "	add r4, %0, r4		;"
                 "	cmp %0, r4		;"
                 "	beq 2f			;"
                 "1:	vldmia %0!, {q8}	;"
                 "	vdup.16 d25, d17[3]	;"
                 "	vdup.16 d27, d17[2]	;"
                 "	vdup.16 d26, d17[1]	;"
                 "	vdup.16 d21, d17[0]	;"
                 "	vext.16 d24, d27,d25,#1	;"
                 "	vext.16 d23, d26,d27,#2	;"
                 "	vext.16 d22, d21,d26,#3	;"
                 "	vdup.16 d20, d16[3]	;"
                 "	vdup.16 d27, d16[2]	;"
                 "	vdup.16 d26, d16[1]	;"
                 "	vdup.16 d16, d16[0]	;"
                 "	vext.16 d19, d27,d20,#1	;"
                 "	vext.16 d18, d26,d27,#2	;"
                 "	vext.16 d17, d16,d26,#3	;"
                 "	cmp %0, r4		;"
                 "	vstmia %1!, {q8-q12}	;"
                 "	bne 1b			;"
                 "2:	cmp %0, r3		;"
                 "	beq 4f			;"
                 "3:	ldrh r4, [%0],#2	;"
                 "	orr r4, r4, lsl #16	;"
                 "	cmp %0, r3		;"
                 "	str r4, [%1],#4		;"
                 "	str r4, [%1],#4		;"
                 "	strh r4, [%1],#2	;"
                 "	bne 3b			;"
                 "4:				"
                 : "+r"(src), "+r"(dst)
                 : "r"(swl)
                 : "r3", "r4", "q8", "q9", "q10", "q11", "q12", "q13", "memory", "cc");
}

static void scale5x_n16(void *__restrict src_arg, void *__restrict dst_arg, uint32_t sw, uint32_t sh_arg,
                        uint32_t sp_arg, uint32_t dp_arg, uint32_t ymul)
{
    if ((sw != 0U) && (sh_arg != 0U) && (ymul != 0U))
    {
        void *__restrict src = src_arg;
        void *__restrict dst = dst_arg;
        uint32_t sh = sh_arg;
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t swl = sw * sizeof(uint16_t);
        uint32_t dwl = swl * 5U;
        if (sp == 0U)
        {
            sp = swl;
        }
        if (dp == 0U)
        {
            dp = dwl;
        }
        if ((((uintptr_t) src & 3U) != 0U) || (((uintptr_t) dst & 3U) != 0U) || ((sp & 3U) != 0U) || ((dp & 3U) != 0U))
        {
            scale5x_c16(src, dst, sw, sh, sp, dp, ymul);
        }
        else
        {
            const void *__restrict dstsrc;
            while (sh > 0U)
            {
                scale5x_n16line(src, dst, swl);
                dstsrc = dst;
                dst = &((uint8_t *) dst)[dp];
                for (uint32_t i = ymul - 1U; i > 0U; i--)
                {
                    memcpy_neon(dst, dstsrc, dwl);
                    dst = &((uint8_t *) dst)[dp];
                }
                sh--;
                src = &((uint8_t *) src)[sp];
            }
        }
    }
}

void scale5x5_n16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp, uint32_t dw,
                  uint32_t dh, uint32_t dp)
{
    (void) dw;
    (void) dh;
    scale5x_n16(src, dst, sw, sh, sp, dp, 5);
}

static void scale6x_n16line(const void *src, void *dst, uint32_t swl)
{
    asm volatile("	bic r4, %2, #15		;"
                 "	add r3, %0, %2		;"
                 "	add r4, %0, r4		;"
                 "	cmp %0, r4		;"
                 "	beq 2f			;"
                 "1:	vldmia %0!, {q8}	;"
                 "	vdup.16 d27, d17[3]	;"
                 "	vdup.16 d25, d17[2]	;"
                 "	vdup.16 d24, d17[1]	;"
                 "	vdup.16 d22, d17[0]	;"
                 "	vext.16 d26, d25,d27,#2	;"
                 "	vext.16 d23, d22,d24,#2	;"
                 "	vdup.16 d21, d16[3]	;"
                 "	vdup.16 d19, d16[2]	;"
                 "	vdup.16 d18, d16[1]	;"
                 "	vdup.16 d16, d16[0]	;"
                 "	vext.16 d20, d19,d21,#2	;"
                 "	vext.16 d17, d16,d18,#2	;"
                 "	cmp %0, r4		;"
                 "	vstmia %1!, {q8-q13}	;"
                 "	bne 1b			;"
                 "2:	cmp %0, r3		;"
                 "	beq 4f			;"
                 "3:	ldrh r4, [%0],#2	;"
                 "	orr r4, r4, lsl #16	;"
                 "	vdup.32 d16, r4		;"
                 "	cmp %0, r3		;"
                 "	vstmia %1!, {d16}	;"
                 "	str r4, [%1],#4		;"
                 "	bne 3b			;"
                 "4:				"
                 : "+r"(src), "+r"(dst)
                 : "r"(swl)
                 : "r3", "r4", "q8", "q9", "q10", "q11", "q12", "q13", "memory", "cc");
}

static void scale6x_n16(void *__restrict src_arg, void *__restrict dst_arg, uint32_t sw, uint32_t sh_arg,
                        uint32_t sp_arg, uint32_t dp_arg, uint32_t ymul)
{
    if ((sw != 0U) && (sh_arg != 0U) && (ymul != 0U))
    {
        void *__restrict src = src_arg;
        void *__restrict dst = dst_arg;
        uint32_t sh = sh_arg;
        uint32_t sp = sp_arg;
        uint32_t dp = dp_arg;
        uint32_t swl = sw * sizeof(uint16_t);
        uint32_t dwl = swl * 6U;
        if (sp == 0U)
        {
            sp = swl;
        }
        if (dp == 0U)
        {
            dp = dwl;
        }
        if ((((uintptr_t) src & 3U) != 0U) || (((uintptr_t) dst & 3U) != 0U) || ((sp & 3U) != 0U) || ((dp & 3U) != 0U))
        {
            scale6x_c16(src, dst, sw, sh, sp, dp, ymul);
        }
        else
        {
            const void *__restrict dstsrc;
            while (sh > 0U)
            {
                scale6x_n16line(src, dst, swl);
                dstsrc = dst;
                dst = &((uint8_t *) dst)[dp];
                for (uint32_t i = ymul - 1U; i > 0U; i--)
                {
                    memcpy_neon(dst, dstsrc, dwl);
                    dst = &((uint8_t *) dst)[dp];
                }
                sh--;
                src = &((uint8_t *) src)[sp];
            }
        }
    }
}

void scale6x6_n16(void *__restrict src, void *__restrict dst, uint32_t sw, uint32_t sh, uint32_t sp, uint32_t dw,
                  uint32_t dh, uint32_t dp)
{
    (void) dw;
    (void) dh;
    scale6x_n16(src, dst, sw, sh, sp, dp, 6);
}

#endif
