/*
** zbxcpu_prelude.h - force-included before every translation unit.
**
** Zabbix's Windows build defines _WINDOWS, which makes common/zbxtypes.h use
** MSVC-only typedefs (e.g. typedef int ssize_t) that conflict with MinGW-w64's
** CRT. We therefore let zbxtypes.h take its generic branch first and only then
** define _WINDOWS, so that cpustat.c/stats.c/perfstat.c select the PDH code
** paths while the type layer stays MinGW compatible.
*/

#ifndef ZBXCPU_PRELUDE_H
#define ZBXCPU_PRELUDE_H

#include "config.h"
#include "zbxsysinc.h"
#include "common/zbxtypes.h"

/* zbxtypes.h picks __thread because _WINDOWS was not defined yet; GCC wants
 * "static _Thread_local", not "__thread static". */
#undef ZBX_THREAD_LOCAL
#define ZBX_THREAD_LOCAL	_Thread_local

#ifndef _WINDOWS
#	define _WINDOWS 1
#endif

#endif /* ZBXCPU_PRELUDE_H */
