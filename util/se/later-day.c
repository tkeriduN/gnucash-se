/* SPDX-License-Identifier: AGPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 Isak Adamssvärd
 *
 * The wall clock of a process, so many seconds later than it is: loaded before
 * the C library by util/se/later-day, to run the tests as if on another day.
 * The seconds are in LATER_DAY_SECONDS, or in /etc/later-day-seconds for the
 * processes that are started with an environment of their own.
 *
 * Only the clock that tells the time of day is moved. The times of files are
 * the real ones. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>

static long
later (void)
{
    static long seconds = -1;
    if (seconds >= 0)
        return seconds;
    long found = 0;
    const char* given = getenv ("LATER_DAY_SECONDS");
    if (given)
        found = atol (given);
    else
    {
        FILE* file = fopen ("/etc/later-day-seconds", "r");
        if (file)
        {
            if (fscanf (file, "%ld", &found) != 1)
                found = 0;
            fclose (file);
        }
    }
    seconds = found > 0 ? found : 0;
    return seconds;
}

int
clock_gettime (clockid_t clock, struct timespec* spec)
{
    static int (*real) (clockid_t, struct timespec*);
    if (!real)
        real = (int (*) (clockid_t, struct timespec*)) dlsym (RTLD_NEXT, "clock_gettime");
    int result = real (clock, spec);
    if (result == 0 && (clock == CLOCK_REALTIME || clock == CLOCK_REALTIME_COARSE))
        spec->tv_sec += later ();
    return result;
}

int
gettimeofday (struct timeval* restrict value, void* restrict zone)
{
    static int (*real) (struct timeval*, void*);
    if (!real)
        real = (int (*) (struct timeval*, void*)) dlsym (RTLD_NEXT, "gettimeofday");
    int result = real (value, zone);
    if (result == 0 && value)
        value->tv_sec += later ();
    return result;
}

time_t
time (time_t* where)
{
    struct timespec spec;
    if (clock_gettime (CLOCK_REALTIME, &spec) != 0)
        return (time_t) -1;
    if (where)
        *where = spec.tv_sec;
    return spec.tv_sec;
}
