#pragma once
#include <stdint.h>
#include <sys/time.h>

// One timestamp per history row; the boot clock starts near the Unix epoch.
static inline int64_t fabric_wall_time_ms(void)
{
    struct timeval tv;
    if (gettimeofday(&tv, NULL) != 0 || tv.tv_sec < 1577836800) { // 2020-01-01 UTC
        return 0;
    }
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}
