/* kos.h -- the names the game takes from KallistiOS's header, for the console: C's own headers and a few types. There is no KallistiOS here. */
#ifndef ARM_KOS_H
#define ARM_KOS_H
#include <malloc.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include "arm.h"

typedef uint8_t uint8;
typedef int sfxhnd_t;
typedef struct { char name[32]; int size; } dirent_t;   /* a save, in the menu's list */

#define dbgio_printf(...) arm_log(__VA_ARGS__)
#define rtc_unix_secs() ((int)time(NULL))
#define frsqrt(x) (1.0f / sqrtf(x))
#define fsqrt(x) sqrtf(x)
#define vec3f_length(x, y, z, w) ((w) = sqrtf((x) * (x) + (y) * (y) + (z) * (z)))
#define __used __attribute__((used))
#endif
