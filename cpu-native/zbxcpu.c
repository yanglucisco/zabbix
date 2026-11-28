/*
** zbxcpu.c - embed Zabbix C agent CPU collection (Windows PDH path) into a DLL.
**
** Collection logic is reused verbatim from Zabbix:
**   zbx_init_collector_data()  src/libs/zbxsysinfo/common/stats.c:159
**   zbx_init_perf_collector()  src/libs/zbxsysinfo/win32/perfstat/perfstat.c:421
**   init_cpu_collector()       src/libs/zbxsysinfo/common/cpustat.c:117
**   collect_perfstat()         src/libs/zbxsysinfo/win32/perfstat/perfstat.c:495 (every 1 s)
**   get_cpu_perf_counter_value() src/libs/zbxsysinfo/common/cpustat.c:320
*/

#include "zbxsysinfo.h"
#include "zbxcommon.h"
#include "zbxwin32.h"
#include "zbxlog.h"

#include "common/stats.h"
#include "common/cpustat.h"
#include "win32/win32_cpu.h"
#include "win32/perfstat/perfstat.h"

#include "zbxcpu.h"

#define ZBXCPU_STATE_UNINIT	0
#define ZBXCPU_STATE_READY	1
#define ZBXCPU_STATE_CLOSED	2

static volatile LONG	g_state = ZBXCPU_STATE_UNINIT;
static volatile LONG	g_running = 0;
static HANDLE		g_thread = NULL;

/* resources acquired incrementally by zbxcpu_init() */
static int		g_collector_alloc = 0;
static int		g_cpu_counters = 0;

static DWORD WINAPI	zbxcpu_sampler(LPVOID arg)
{
	ZBX_UNUSED(arg);

	while (1 == InterlockedCompareExchange(&g_running, 1, 1))
	{
		collect_perfstat();
		Sleep(1000);
	}

	return 0;
}

/*
 * Releases everything acquired so far. Order matters: CPU counters are detached
 * from the PDH query before collector memory and the query itself are freed
 * (see the comment at src/zabbix_agent/zabbix_agentd.c:1730).
 */
static void	zbxcpu_cleanup(void)
{
	if (NULL != g_thread)
	{
		InterlockedExchange(&g_running, 0);
		WaitForSingleObject(g_thread, 5000);
		CloseHandle(g_thread);
		g_thread = NULL;
	}

	if (0 != g_cpu_counters)
	{
		if (NULL != get_collector())
			free_cpu_collector(&get_collector()->cpus);

		g_cpu_counters = 0;
	}

	if (0 != g_collector_alloc)
	{
		zbx_free_collector_data();
		g_collector_alloc = 0;
	}

	/* a no-op when the performance collector was not started */
	zbx_free_perf_collector();
}

int	zbxcpu_init(char **error)
{
	int	i;
	double	value;
	char	*err = NULL;

	if (NULL == error)
		return FAIL;

	if (ZBXCPU_STATE_READY == g_state)
		return SUCCEED;

	if (ZBXCPU_STATE_CLOSED == g_state)
	{
		*error = zbx_strdup(*error, "CPU collector is closed and cannot be reinitialized");
		return FAIL;
	}

	if (SUCCEED != zbx_init_collector_data(error))
		goto fail;

	g_collector_alloc = 1;

	if (SUCCEED != zbx_init_perf_collector(ZBX_MULTI_THREADED, error))
		goto fail;

	if (SUCCEED != init_cpu_collector(&get_collector()->cpus))
	{
		*error = zbx_strdup(*error, "cannot initialize CPU performance counters");
		goto fail;
	}

	g_cpu_counters = 1;

	InterlockedExchange(&g_running, 1);
	g_thread = CreateThread(NULL, 0, zbxcpu_sampler, NULL, 0, NULL);

	if (NULL == g_thread)
	{
		InterlockedExchange(&g_running, 0);
		*error = zbx_dsprintf(*error, "cannot create sampler thread: %lu",
				(unsigned long)GetLastError());
		goto fail;
	}

	/* PDH rate counters need at least two samples before they become active */
	for (i = 0; i < 50; i++)
	{
		if (SUCCEED == get_cpu_perf_counter_value(ZBX_CPUNUM_ALL, 1, &value, &err))
		{
			zbx_free(err);
			g_state = ZBXCPU_STATE_READY;
			return SUCCEED;
		}

		zbx_free(err);
		err = NULL;
		Sleep(100);
	}

	*error = zbx_strdup(*error, "CPU performance counters did not become ready");
fail:
	zbxcpu_cleanup();

	if (NULL == *error)
		*error = zbx_strdup(*error, "CPU collector initialization failed");

	g_state = ZBXCPU_STATE_CLOSED;

	return FAIL;
}

int	zbxcpu_cpu_num(void)
{
	if (ZBXCPU_STATE_READY == g_state)
		return get_collector()->cpus.count;

	return get_cpu_num_win32();
}

int	zbxcpu_util(int cpu_num, int interval_sec, double *value, char **error)
{
	if (NULL == value || NULL == error)
		return FAIL;

	if (ZBXCPU_STATE_READY != g_state)
	{
		*error = zbx_strdup(*error, "CPU collector is not initialized");
		return FAIL;
	}

	if (ZBXCPU_ALL_CPUS != cpu_num &&
			(0 > cpu_num || cpu_num >= get_collector()->cpus.count))
	{
		*error = zbx_strdup(*error, "invalid CPU number");
		return FAIL;
	}

	if (1 > interval_sec || ZBX_MAX_COLLECTOR_PERIOD < interval_sec)
	{
		*error = zbx_strdup(*error, "invalid interval");
		return FAIL;
	}

	return get_cpu_perf_counter_value(cpu_num, interval_sec, value, error);
}

void	zbxcpu_shutdown(void)
{
	if (ZBXCPU_STATE_CLOSED == g_state)
		return;

	if (ZBXCPU_STATE_UNINIT == g_state)
	{
		g_state = ZBXCPU_STATE_CLOSED;
		return;
	}

	zbxcpu_cleanup();
	g_state = ZBXCPU_STATE_CLOSED;
}

void	zbxcpu_free_error(char *error)
{
	zbx_free(error);
}
