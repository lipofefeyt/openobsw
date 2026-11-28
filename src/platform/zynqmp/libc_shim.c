/**
 * @file libc_shim.c
 * @brief Minimal libc replacements for ZynqMP bare-metal.
 *
 * Provides memcpy, memset, strlen, sqrtf and errno stub.
 * acosf/sinf/cosf come from newlib libm (linked via -lm in CMakeLists).
 * No system headers - intentional reimplementation for bare-metal.
 */

/* Suppress missing-prototype warnings — intentional reimplementation */
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wstrict-prototypes"

#include <stdint.h>
#include <stddef.h>

/* Forward declarations */
void  *memcpy(void *dst, const void *src, size_t n);
void  *memset(void *dst, int c, size_t n);
size_t strlen(const char *s);
int   *__errno(void);
float  sqrtf(float x);
double sqrt(double x);

/* ------------------------------------------------------------------ */

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    uint8_t *d = dst;
    while (n--) *d++ = (uint8_t)c;
    return dst;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (*s++) n++;
    return n;
}

/* errno stub required by newlib math functions */
static int _errno_val = 0;
int *__errno(void) { return &_errno_val; }

/* Square root as the AArch64 FSQRT instruction; negative input gives NaN.
 * Not __builtin_sqrtf: with errno semantics GCC lowers it to a call to
 * sqrtf, i.e. to this function. At -O0 that recursed until the stack
 * overwrote the image; at -O2 it looped forever on negative or NaN
 * input (#147). */
float sqrtf(float x)
{
    float r;
    __asm__("fsqrt %s0, %s1" : "=w"(r) : "w"(x));
    return r;
}

double sqrt(double x)
{
    double r;
    __asm__("fsqrt %d0, %d1" : "=w"(r) : "w"(x));
    return r;
}
