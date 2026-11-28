# Zabbix CPU 监控源码定位笔记

> 生成时间：2026-11-26　仓库：E:\study\zabbix（branch master, ZBXNEXT-826 / 8.2.0alpha1）

CPU 监控的采集逻辑全部在 **Agent 侧**（Zabbix Server 和前端只负责存储与展示），代码分两套：C 语言 agent（`zabbix_agentd`）和 Go 语言 agent2。

## 1. C Agent：核心实现

| 作用 | 文件 |
|---|---|
| 指标注册表（Linux） | `src/libs/zbxsysinfo/linux/linux.c:50-60` |
| Linux 各 CPU 指标入口 | `src/libs/zbxsysinfo/linux/cpu.c` |
| **CPU 采集器 + 利用率计算（核心）** | `src/libs/zbxsysinfo/common/cpustat.c` |
| 采集器数据结构/接口 | `src/libs/zbxsysinfo/common/cpustat.h` |
| CPU 低级别自动发现 LLD | `src/libs/zbxsysinfo/common/cpu.c:39` (`system_cpu_discovery`) |
| 采集线程调度 | `src/libs/zbxsysinfo/common/stats.c:444-459` |
| 其他平台实现 | `src/libs/zbxsysinfo/{win32,solaris,aix,freebsd,hpux,netbsd,openbsd,osx}/cpu.c` |

Linux 对应的几个 item key（`linux/cpu.c`）：

- `system.cpu.num` — `cpu.c:22`，走 `sysconf(_SC_NPROCESSORS_ONLN/CONF)`
- `system.cpu.util` — `cpu.c:57`，解析参数后交给 `get_cpustat()` 计算
- `system.cpu.load` — `cpu.c:125`，走 `getloadavg()`
- `system.cpu.switches` / `system.cpu.intr` — `cpu.c:187` / `cpu.c:222`，读 `/proc/stat` 的 `ctxt`、`intr` 行
- `system.cpu.discovery` — `common/cpu.c:39`，输出 `{#CPU.NUMBER}`、`{#CPU.STATUS}`

### 核心采集逻辑 `cpustat.c`

- `init_cpu_collector()` `cpustat.c:117` — 初始化每个 CPU 的统计结构
- `collect_cpustat()` `cpustat.c:745` — 采集线程每秒调用一次
- `update_cpustats()` `cpustat.c:376` — 平台分支；Linux 分支在 `cpustat.c:386` 打开 `/proc/stat` 解析 `cpu` / `cpuN` 行
- `get_cpustat()` `cpustat.c:1069` — 从环形历史缓冲中取当前时刻与 avg1/avg5/avg15 之前的基线，做差值后算出 `100 * counter / total`

历史数据保存在 `ZBX_SINGLE_CPU_STAT_DATA`（`cpustat.h`）的 `h_counter[状态][历史槽]` 里，是按 8 字节对齐的定长环形数组。Windows 不用这套，走 PDH 性能计数器（`cpustat.c` 的 `#ifdef _WINDOWS` 分支，`get_cpu_perf_counter_value`）。

## 2. Go Agent2：插件实现

| 作用 | 文件 |
|---|---|
| 插件框架、历史缓冲、参数解析 | `src/go/plugins/system/cpu/cpu.go` |
| Linux：读 `/proc/stat` | `cpu_linux.go` |
| Linux 计数器枚举 | `cpucounters_linux.go` |
| Windows：PDH 采集 | `cpu_windows.go`、`cpucounters_windows.go`、`pdhcollector_windows.go` |
| 插件注册/挂载 | `src/go/plugins/plugins_linux.go:34` |

关键位置：

- 指标注册 `cpu_linux.go:44`（`system.cpu.discovery` / `system.cpu.num` / `system.cpu.util`）
- 周期采集 `cpu_linux.go:65`（`Collect()`，由 SDK 每秒回调）
- 参数与计算 `cpu.go:79` / `cpu.go:96` / `cpu.go:138`
- Linux 上 `system.cpu.load` 仍复用 C 实现：`src/go/pkg/zbxlib/checks_linux.go:40`；Windows 才由 Go 插件实现（`cpu_windows.go:202`）

## 3. 进程级 CPU（`proc.cpu.util`）

- Linux C：`src/libs/zbxsysinfo/linux/proc.c:1711`
- Go agent2：`src/go/plugins/proc/proc_linux.go:84`
- Solaris：`src/libs/zbxsysinfo/solaris/proc.c:960`

## 4. 测试代码

- `tests/libs/zbxsysinfo/common/cpus_test.c` + `.yaml`
- `tests/libs/zbxsysinfo/linux/system_cpu_intr.c` / `system_cpu_switches.c`
- `src/go/plugins/system/cpu/cpu_linux_test.go`

## 数据流

```
collector 线程(每秒) → update_cpustats() 读 /proc/stat → 写入每个 CPU 的环形历史
                                                              ↓
agent 收到 system.cpu.util[all,user,avg1] → get_cpustat() 取差值 → 百分比返回
```

如果要改 CPU 利用率算法，主要看 `cpustat.c:1069 get_cpustat()`；要加新的 CPU 指标，在 `linux/cpu.c` 实现并在 `linux.c` 注册表加一行（同时 agent2 要改 `src/go/plugins/system/cpu/`）。
