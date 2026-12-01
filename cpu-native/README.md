# cpu-native

Java → JNI → Zabbix C agent CPU collection on Windows, without a resident
`zabbix_agentd` process.

The DLL reuses Zabbix's own Windows PDH implementation:

| Zabbix source | role |
|---|---|
| `src/libs/zbxsysinfo/common/stats.c` | collector allocation (`zbx_init_collector_data`) |
| `src/libs/zbxsysinfo/common/cpustat.c` | `init_cpu_collector`, `get_cpu_perf_counter_value` |
| `src/libs/zbxsysinfo/win32/perfstat/perfstat.c` | PDH query, 1-second samples, 900-slot history |
| `src/libs/zbxsysinfo/win32/cpu.c` | `get_cpu_num_win32`, processor group helpers |
| `src/libs/zbxwin32/perfmon.c` | PDH wrappers and built-in counter indexes |

`cpu-native/zbx_shims.c` supplies a few unrelated agent symbols
(`ZBX_IS_RUNNING`, `ZBX_DO_EXIT`, `zbx_add_alias`, `zbx_win_getversion`,
`zbx_strerror_from_system/module`) so that the whole agent does not need to be
linked in.

## Build

Requires MinGW-w64 gcc (64-bit) and JDK 17:

```bash
bash cpu-native/build-mingw.sh   # -> cpu-native/build/zbxcpu.dll + zbxcpu_test.exe
bash cpu-native/build-java.sh    # compiles Java wrapper and runs CpuSmokeTest
```

Test binaries first:

```bash
./cpu-native/build/zbxcpu_test.exe
```

## Java usage

```java
try (ZabbixCpu cpu = new ZabbixCpu().init()) {
    double total = cpu.cpuUtil(ZabbixCpu.AVG1);   // 60-second window
    double cpu0  = cpu.cpuUtil(0, 2);             // single CPU, 2-second window
    int    cpus  = cpu.cpuNum();
}
```

The library is resolved from `-Dzbxcpu.path` when set, otherwise
`zbxcpu.dll` in the working directory, otherwise
`cpu-native/build/zbxcpu.dll`. For a plain IDE project, put `zbxcpu.dll`
in the project root; see `PORTING.md`.

## Semantics

- Windows only. `system.cpu.util` on Windows is PDH `\Processor(_Total)\% Processor Time`;
  Zabbix supports only the `system` type there (total utilization).
- The first `init()` can block up to 5 seconds while PDH rate counters need two samples.
- `avg1/avg5/avg15` = 60/300/900 one-second samples; fewer samples are averaged as-is,
  matching `perfstat.c`.
- One `init()`/`close()` cycle per JVM process is supported; after `close()` the
  native collector cannot be re-initialized.

## License

Linking these sources makes the combined work subject to Zabbix's AGPLv3.
