/*
** test_zbxcpu.c - console smoke test for the native CPU collector.
*/

#include <stdio.h>
#include <windows.h>

#include "zbxcpu.h"

int	main(void)
{
	char	*error = NULL;
	double	value;
	int	i, cpu_num;

	if (0 != zbxcpu_init(&error))
	{
		printf("zbxcpu_init failed: %s\n", NULL != error ? error : "(no message)");
		zbxcpu_free_error(error);
		return 1;
	}

	cpu_num = zbxcpu_cpu_num();
	printf("logical CPUs: %d\n", cpu_num);

	for (i = 0; i < 5; i++)
	{
		if (0 != zbxcpu_util(ZBXCPU_ALL_CPUS, ZBXCPU_AVG1, &value, &error))
		{
			printf("zbxcpu_util(all, avg1) failed: %s\n",
					NULL != error ? error : "(no message)");
			zbxcpu_free_error(error);
			error = NULL;
		}
		else
			printf("all CPUs avg1: %.2f%%\n", value);

		if (0 < cpu_num)
		{
			if (0 != zbxcpu_util(0, 2, &value, &error))
			{
				printf("zbxcpu_util(cpu0, 2s) failed: %s\n",
						NULL != error ? error : "(no message)");
				zbxcpu_free_error(error);
				error = NULL;
			}
			else
				printf("cpu0 2s:       %.2f%%\n", value);
		}

		Sleep(2000);
	}

	zbxcpu_shutdown();

	/* calls after shutdown must fail cleanly */
	if (0 == zbxcpu_util(ZBXCPU_ALL_CPUS, ZBXCPU_AVG1, &value, &error))
	{
		printf("unexpected success after shutdown\n");
		return 1;
	}

	printf("after shutdown: %s\n", NULL != error ? error : "(no message)");
	zbxcpu_free_error(error);

	printf("OK\n");

	return 0;
}
