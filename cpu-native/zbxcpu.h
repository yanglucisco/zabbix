/*
** zbxcpu.h - minimal C API exposing Zabbix C agent CPU (PDH) collection to Java.
**
** This file links against Zabbix agent sources (AGPLv3):
**   src/libs/zbxsysinfo/common/cpustat.c
**   src/libs/zbxsysinfo/win32/perfstat/perfstat.c
**   src/libs/zbxsysinfo/win32/cpu.c
**
** Windows only. The collector samples PDH counters once per second in a
** background thread inside the JVM process (no separate agent process).
*/

#ifndef ZBXCPU_H
#define ZBXCPU_H

/* same value as ZBX_CPUNUM_ALL in src/libs/zbxsysinfo/common/cpustat.h */
#define ZBXCPU_ALL_CPUS		(-2)

/* 60/300/900 seconds correspond to system.cpu.util[...,avg1/avg5/avg15] */
#define ZBXCPU_AVG1		60
#define ZBXCPU_AVG5		300
#define ZBXCPU_AVG15		900

/*
 * Initializes the PDH collector and starts the 1-second sampling thread.
 * Returns 0 on success, -1 on failure. On failure *error (if error != NULL)
 * receives a heap allocated message that must be released with zbxcpu_free_error().
 * One init per process; after zbxcpu_shutdown() re-initialization is refused.
 */
int	zbxcpu_init(char **error);

/* Number of logical CPUs. */
int	zbxcpu_cpu_num(void);

/*
 * Returns current CPU utilization in percent (0..100) averaged over the last
 * interval_sec one-second samples. cpu_num is ZBXCPU_ALL_CPUS or 0..cpu_num-1.
 * Returns 0 on success, -1 on failure (see *error).
 */
int	zbxcpu_util(int cpu_num, int interval_sec, double *value, char **error);

/* Stops the sampling thread and frees all collector resources. Idempotent. */
void	zbxcpu_shutdown(void);

/* Frees an error message returned by zbxcpu_init()/zbxcpu_util(). */
void	zbxcpu_free_error(char *error);

#endif /* ZBXCPU_H */
