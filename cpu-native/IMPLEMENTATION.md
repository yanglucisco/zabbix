# Zabbix C Agent CPU 采集接入 Java：实现说明与调用文档

> 环境：Windows 11 / MinGW-w64 gcc 16.1 / JDK 17 / Zabbix 8.2.0alpha1 源码（`E:\study\zabbix`）
>
> 生成日期：2026-11-27

---

## 1. 背景与目标

CPU 监控的采集逻辑在 Agent 侧，C 语言实现位于：

- `src/libs/zbxsysinfo/common/cpustat.c`
- `src/libs/zbxsysinfo/win32/perfstat/perfstat.c`
- `src/libs/zbxsysinfo/win32/cpu.c`

目标：在 **Windows** 上的 Java 服务里复用这套 C 采集逻辑，且目标机 **不常驻 `zabbix_agentd` 进程**。

Java 不能直接调用 C 函数，所以最终方案是：

1. 把 CPU/PDH 相关的 Zabbix C 源文件编译成 `zbxcpu.dll`；
2. JVM 通过 **JNI** 加载该 DLL；
3. DLL 内在 JVM 进程里启动一个 1 秒采样线程（是线程，不是独立进程）；
4. Java 随时调用 `zbxcpu_util()` 获取 `avg1/avg5/avg15` 窗口的 CPU 利用率。

采集算法完整复用 Zabbix 源码，Java 只负责调用与结果封装。

---

## 2. 为什么不用现成的进程/协议方式

| 方式 | 结论 | 原因 |
|---|---|---|
| `zabbix_agentd -t "system.cpu.util[...]"` | 不可用 | `-t` 分支只做配置/模块/用户参数加载（`src/zabbix_agent/zabbix_agentd.c:1691-1728`），不调用 `zbx_init_collector_data()`。而 `system_cpu_util()` 先检查 `cpu_collector_started()`（`src/libs/zbxsysinfo/win32/cpu.c:241`），它要求 `collector->cpus.queue_counter != NULL`（`src/libs/zbxsysinfo/common/stats.c:44-47`），该指针只在 `init_cpu_collector()` 中创建（`cpustat.c:234`）。结果固定为 `ZBX_NOTSUPPORTED: Collector is not started.` |
| 被动检查（TCP 10050）/ `zabbix_get` | 不可用 | 必须有一个正在运行的 agent 进程 |
| `src/zabbix_java`（Java Gateway） | 不相关 | 它只是 JMX 代理，不调用 C agent 代码 |

另外注意 Windows 与 Linux 的差异：Windows 的 `system.cpu.util` 走 **PDH 性能计数器**（`cpustat.c:320` 的 `#ifdef _WINDOWS` 分支），不是 `/proc/stat`；并且 Zabbix 在 Windows 上只支持 `type=system`（总利用率），没有 user/system/idle 分解（`win32/cpu.c:266`）。

---

## 3. 架构与调用链

```
Java: ZabbixCpu.cpuUtil(intervalSeconds)
          │ JNI
          ▼
      zbxcpu.dll
        ├─ zbxcpu_init()
        │    zbx_init_collector_data()        // 分配 collector（stats.c:159）
        │    zbx_init_perf_collector(MULTI)   // 打开 PDH 查询（perfstat.c:421）
        │    init_cpu_collector()             // 注册 _Total 和每个 CPU 的 PDH 计数器（cpustat.c:117）
        │    CreateThread(sampler)            // 每 1 秒 collect_perfstat()（perfstat.c:495）
        ├─ sampler 线程 → PDH 历史环形缓冲（900 槽，ZBX_MAX_COLLECTOR_PERIOD）
        └─ zbxcpu_util(): get_cpu_perf_counter_value() → 60/300/900 秒窗口均值
```

### 复用的 Zabbix 源码

| 文件 | 作用 |
|---|---|
| `src/libs/zbxsysinfo/common/stats.c` | `zbx_init_collector_data()`、`zbx_free_collector_data()`、collector 结构 |
| `src/libs/zbxsysinfo/common/cpustat.c` | `init_cpu_collector()`、`get_cpu_perf_counter_value()` |
| `src/libs/zbxsysinfo/win32/perfstat/perfstat.c` | PDH 查询、每秒采样、900 槽历史缓冲 |
| `src/libs/zbxsysinfo/win32/cpu.c` | `get_cpu_num_win32()`、处理器组/NUMA 辅助函数 |
| `src/libs/zbxwin32/perfmon.c` | PDH 包装、内置计数器索引 |
| `src/libs/zbxcommon/`、`zbxstr/`、`zbxnum/`、`zbxmutexs/`、`zbxtime/`、`zbxthreads/`、`zbxalgo/vector.c`、`zbxalgo/algodefs.c` | 基础设施依赖 |

---

## 4. 本次新增的修改

### 4.1 文件清单

全部为新增文件，**没有修改任何 Zabbix 源码**：

```
cpu-native/
├── IMPLEMENTATION.md          # 本文档
├── README.md                  # 简要说明
├── .gitignore                 # 忽略 build/
├── zbxcpu.h                   # 对外 C API
├── zbxcpu.c                   # 初始化 / 采样线程 / 取数 / 清理
├── zbxcpu_prelude.h           # MinGW 兼容层（关键）
├── zbx_shims.c                # 补 Zabbix agent 的少量符号
├── zbxcpu_jni.c               # JNI 绑定
├── test_zbxcpu.c              # C 层冒烟测试
├── build-mingw.sh             # 编译 DLL + 测试程序
├── build-java.sh              # 编译 Java 封装并运行冒烟测试
├── build/                     # 构建产物（git 忽略）
└── java/com/zabbix/cpu/
    ├── ZabbixCpu.java         # Java 封装（AutoCloseable，线程安全）
    └── CpuSmokeTest.java      # Java 冒烟测试
```

### 4.2 C API（`zbxcpu.h`）

```c
#define ZBXCPU_ALL_CPUS  (-2)   /* 与 ZBX_CPUNUM_ALL 相同 */
#define ZBXCPU_AVG1      60
#define ZBXCPU_AVG5      300
#define ZBXCPU_AVG15     900

int  zbxcpu_init(char **error);           /* 0=成功, -1=失败 */
int  zbxcpu_cpu_num(void);                /* 逻辑 CPU 数 */
int  zbxcpu_util(int cpu_num, int interval_sec, double *value, char **error);
void zbxcpu_shutdown(void);
void zbxcpu_free_error(char *error);
```

- `cpu_num`：`ZBXCPU_ALL_CPUS` 或 `0..cpu_num-1`
- `interval_sec`：1..900；60/300/900 分别对应 `avg1/avg5/avg15`
- `error`：失败时为堆分配字符串，必须用 `zbxcpu_free_error()` 释放

### 4.3 初始化 / 采样 / 清理时序

初始化顺序照 agent（`zabbix_agentd.c:1366-1434`）：

1. `zbx_init_collector_data(&error)` — `stats.c:159`
2. `zbx_init_perf_collector(ZBX_MULTI_THREADED, &error)` — `perfstat.c:421`
3. `init_cpu_collector(&get_collector()->cpus)` — `cpustat.c:117`
4. `CreateThread` 启动采样线程：`while (running) { collect_perfstat(); Sleep(1000); }`
5. 返回前最多等待 5 秒，直到 `get_cpu_perf_counter_value(ZBX_CPUNUM_ALL, 1, ...)` 成功（PDH 速率计数器需要至少两次 `PdhCollectQueryData`）

清理顺序不能反（见 `zabbix_agentd.c:1730` 注释）：

```
停止采样线程
  → free_cpu_collector(&get_collector()->cpus)
  → zbx_free_collector_data()
  → zbx_free_perf_collector()
```

> 注意：`zbx_free_collector_data()` 的 Windows 分支只 `zbx_free(collector)`，不会把静态指针置空（`stats.c:250-253`）。因此 **一个进程只支持一次 init/shutdown**，`close()` 后不能重新初始化。

### 4.4 JNI 绑定（`zbxcpu_jni.c`）

导出 4 个函数，类名固定为 `com.zabbix.cpu.ZabbixCpu`：

```c
Java_com_zabbix_cpu_ZabbixCpu_nativeInit
Java_com_zabbix_cpu_ZabbixCpu_nativeCpuNum
Java_com_zabbix_cpu_ZabbixCpu_nativeCpuUtil
Java_com_zabbix_cpu_ZabbixCpu_nativeShutdown
```

失败时通过 `ThrowNew(java/lang/IllegalStateException, message)` 抛到 Java 层，并释放错误字符串。

### 4.5 Java 封装（`ZabbixCpu.java`）

- 类加载时按 `-Dzbxcpu.path` → 工作目录 `zbxcpu.dll` → `cpu-native/build/zbxcpu.dll` 的顺序解析并 `System.load(绝对路径)`
- `init()` 幂等，并注册 JVM shutdown hook 做兜底清理
- 所有 native 调用使用静态锁 `LOCK` 串行化，避免与 JVM 退出时的清理竞争
- `close()` 停止采集线程并移除 shutdown hook

### 4.6 与计划的实现差异

| 差异 | 原因 |
|---|---|
| 新增 `zbxcpu_prelude.h` | 直接加 `-D_WINDOWS` 会让 Zabbix 走 MSVC 分支：`typedef int ssize_t` 与 MinGW CRT 冲突，`__thread static` 语法不合法。该头文件先让 `zbxtypes.h` 走通用分支，再定义 `_WINDOWS`，并把 `ZBX_THREAD_LOCAL` 改为 `_Thread_local` |
| 不链接 `src/libs/zbxlog/log.c` | 它依赖 Windows SDK 的 `mc.exe` 生成 `messages.h`，仓库中没有。改为在 `zbx_shims.c` 实现 `zbx_strerror_from_system()`、`zbx_strerror_from_module()`、`__zbx_update_env()` |
| 增加 `zbx_shims.c` 的 `ZBX_DO_EXIT`、`ZBX_IS_RUNNING`、`zbx_add_alias`、`zbx_win_getversion` | 这些符号被 `stats.c`、`perfstat.c`、`perfmon.c` 引用，但属于无关的 agent 子系统；补空实现可避免链接整个 agent |
| 增加 `zbxalgo/vector.c`、`zbxalgo/algodefs.c` | `cpustat.c` 的 `get_cpus()` 在 Windows 上也会编译，需要 `zbx_vector_uint64_pair_append()` 及其内存函数 |
| 链接使用 `-static -static-libgcc` | 去掉对 `libwinpthread-1.dll` 的依赖，产物只依赖 Windows 系统 DLL |

---

## 5. 构建与运行

### 5.1 环境要求

- Windows 10/11 x64（UCRT 自带）
- MinGW-w64 gcc（64 位），本机路径 `C:\Users\hp\mingw64\bin\gcc`
- JDK 17（本机 `E:\java\jdk-17.0.0.1`）
- 位数必须一致：DLL 与 JVM 都是 64 位

### 5.2 编译

在仓库根目录执行：

```bash
bash cpu-native/build-mingw.sh
```

产物：

- `cpu-native/build/zbxcpu.dll` — JNI 原生库
- `cpu-native/build/zbxcpu_test.exe` — C 层测试程序

脚本行为：

1. 用 `-include cpu-native/zbxcpu_prelude.h` 编译最小对象集；
2. 链接 DLL（导出全部符号）；
3. 用同一套对象链接测试 exe；
4. 关键编译宏：`-DHAVE___VA_ARGS__=1`（启用按日志级别过滤）、`-DHAVE_IPV6` 等；
5. 关键链接参数：`-lpdh -lpsapi -lws2_32 -ladvapi32 -liphlpapi -luuid -lole32 -loleaut32 -lshlwapi`。

如果 MinGW 在个别 Windows 源文件上编译失败（官方 Windows 构建只支持 MSVC），可安装 VS Build Tools，沿用 `build/win32/project/Makefile_agent` 的对象列表 + `/DLL` 链接，C API 与本方案一致。

### 5.3 运行测试

```bash
# C 层
./cpu-native/build/zbxcpu_test.exe

# Java 层（会先 javac 再运行）
bash cpu-native/build-java.sh
```

---

## 6. Java 如何调用

### 6.1 最小示例

```java
import com.zabbix.cpu.ZabbixCpu;

public class Demo {
    public static void main(String[] args) {
        try (ZabbixCpu cpu = new ZabbixCpu().init()) {
            System.out.println("逻辑 CPU 数: " + cpu.cpuNum());

            double total = cpu.cpuUtil(ZabbixCpu.AVG1); // 最近 60 秒均值
            double core0 = cpu.cpuUtil(0, 2);           // 0 号 CPU，最近 2 秒均值

            System.out.printf("总利用率: %.2f%%%n", total);
            System.out.printf("CPU0:     %.2f%%%n", core0);
        }
    }
}
```

### 6.2 API 说明

| 方法 | 说明 |
|---|---|
| `new ZabbixCpu()` | 加载 DLL（`System.load`）；不会启动采集 |
| `init()` | 初始化 PDH + collector + 采样线程；最多阻塞 5 秒；幂等 |
| `cpuNum()` | 逻辑 CPU 数（例如 20） |
| `cpuUtil(int intervalSeconds)` | 总 CPU 利用率（百分比），窗口为 `intervalSeconds` 个 1 秒样本 |
| `cpuUtil(int cpuNum, int intervalSeconds)` | 单核利用率，`cpuNum` 从 0 开始 |
| `close()` | 停止采样线程、释放 collector；之后不能再 `init()` |
| `ZabbixCpu.ALL_CPUS` | -2，显式传给 `cpuUtil` 表示全部 CPU |
| `ZabbixCpu.AVG1/AVG5/AVG15` | 60/300/900 秒，对应 `system.cpu.util` 的 `avg1/avg5/avg15` |

错误都会以 `IllegalStateException` 抛出，消息来自原生层，例如：

- `call init() first`
- `invalid CPU number`
- `invalid interval`
- `CPU collector is closed and cannot be reinitialized`
- `CPU performance counters did not become ready`

### 6.3 生命周期与线程安全

```java
ZabbixCpu cpu = new ZabbixCpu().init();
try {
    // 可以被多个线程调用：
    // 内部用静态锁串行化，Zabbix 的 PDH 读取本身也有 perfstat_access 锁
    double v = cpu.cpuUtil(ZabbixCpu.AVG1);
} finally {
    cpu.close();
}
```

- **一个 JVM 进程只支持一次 `init()`/`close()` 周期**。如果需要重新初始化，重启 JVM。
- 忘记 `close()` 时，JVM 退出会通过 shutdown hook 调用 `nativeShutdown()`。
- 原生状态是进程级的，建议全局只创建一个 `ZabbixCpu` 实例。
- `init()` 返回前最多等 5 秒，是为了等 PDH 速率计数器拿到至少两个采样点；正常机器上约 1–2 秒。

### 6.4 接入现有 Java 工程

1. 把 `cpu-native/java/com/zabbix/cpu/ZabbixCpu.java` 复制到新工程的 `src/com/zabbix/cpu/`，
   **保持包名、类名和 4 个 native 方法签名不变**（JNI 符号已写死，见 6.5）。
2. 把 64 位 `zbxcpu.dll` 放到新工程根目录（即 IDEA 运行配置的默认工作目录），或任意位置后用
   `-Dzbxcpu.path` 指定。
3. 加载顺序：`-Dzbxcpu.path` → 工作目录下 `zbxcpu.dll` → 旧路径 `cpu-native/build/zbxcpu.dll`
   （兼容 `build-java.sh`）。`System.load` 只接受绝对路径，相对路径会先按工作目录转换；
   它不使用 `java.library.path`。
4. 显式指定路径：

```bash
java -Dzbxcpu.path=/absolute/path/to/zbxcpu.dll -cp ... your.Main
```

5. 若使用 JPMS，native 库访问需要额外的模块配置；本方案推荐保持非模块化。

完整步骤、目录结构、IDEA 配置和故障排查见 [`PORTING.md`](PORTING.md)。

### 6.5 改包名 / 类名怎么办

JNI 符号名由 `包名 + 类名 + 方法名` 决定。当前 C 文件写死为：

```c
Java_com_zabbix_cpu_ZabbixCpu_nativeInit
```

如果改了 Java 包名或类名，必须同步修改 `cpu-native/zbxcpu_jni.c` 中的函数名；也可以用 `javac -h` 生成头文件后按生成的名字实现。推荐保留 `com.zabbix.cpu.ZabbixCpu`。

---

## 7. 验证结果（本机实测）

| 项目 | 结果 |
|---|---|
| 逻辑 CPU 数 | 20 |
| 总 CPU `avg1` | 约 6%–26%（随负载波动） |
| 单核 2 秒窗口 | 约 0%–22% |
| 对照 `Get-Counter '\Processor(_Total)\% Processor Time'` | 6.20% / 6.84% / 20.62%，与 Zabbix 窗口均值同一区间 |
| JNI 导出符号 | 4 个全部存在（`nm -g` 验证） |
| DLL 依赖 | 仅 Windows 系统 DLL：`pdh.dll`、`KERNEL32.dll`、`ADVAPI32.dll`、UCRT `api-ms-win-crt-*`；无 MinGW 运行时 DLL |
| C 测试 | init → 5 次采样 → shutdown → 关闭后取数返回 `CPU collector is not initialized`，退出码 0 |
| Java 测试 | 未初始化调用、非法 CPU 编号、关闭后重新 init 均按预期抛 `IllegalStateException`，退出码 0 |

对照命令：

```powershell
Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 3
```

---

## 8. 限制与注意事项

1. **仅 Windows**：本实现复用 Windows PDH 分支；Linux 需要 `/proc/stat` 分支，不能直接用这个 DLL。
2. **仅总利用率**：Zabbix 在 Windows 上只支持 `type=system`，没有 user/system/idle 分解。要分解需要额外注册 PDH 计数器并扩展算法。
3. **首次采样延迟**：`init()` 最多阻塞 5 秒；`avg1` 在不足 60 个样本时按已有样本平均（`perfstat.c:396-405`），与 agent 行为一致。
4. **一次性初始化**：一个 JVM 进程只支持一次 `init()`/`close()`。
5. **位数匹配**：DLL 与 JVM 必须同为 64 位（或同为 32 位）。
6. **AGPLv3**：链接 Zabbix 源码会使组合作品受 AGPLv3 约束（含网络服务条款）。若用于闭源分发，应改为纯 Java + JNA 直接调用 PDH，按 `perfstat.c:377-405` 的滑动平均逻辑复刻。
7. **极端路径**：Windows 上 `zbx_exit` 没有被 hook，OOM 等极端路径可能 `exit()` 终止 JVM；正常采集路径不会触发。
8. **采样线程**：线程在 JVM 进程内，不会产生额外的系统进程；`close()` 时等待线程退出（最多 5 秒）。

---

## 9. 故障排查

| 现象 | 原因 / 处理 |
|---|---|
| `UnsatisfiedLinkError: Can't load ...zbxcpu.dll` | 路径不对、位数不匹配、或不是 Windows 环境 |
| `UnsatisfiedLinkError: no zbxcpu in java.library.path` | 代码使用了 `System.loadLibrary`；当前实现用 `System.load(绝对路径)`，请设置 `-Dzbxcpu.path` |
| `IllegalStateException: CPU collector is closed and cannot be reinitialized` | 同一个 JVM 里 `close()` 后又 `init()`；重启 JVM |
| `IllegalStateException: CPU performance counters did not become ready` | PDH 计数器 5 秒内未就绪；检查性能计数器服务、权限，或用 `typeperf` 验证 |
| `IllegalStateException: invalid interval` | `intervalSeconds` 超出 1..900 |
| `IllegalStateException: invalid CPU number` | `cpuNum` 不是 `-2` 且不在 `0..cpuNum-1` |
| 数值与任务管理器略有差异 | 正常：Zabbix 是 1 秒样本的窗口均值，任务管理器是瞬时/不同窗口 |
| 构建时报 `messages.h: No such file` | 说明误把 `src/libs/zbxlog/log.c` 加回了对象列表；本方案用 `zbx_shims.c` 替代，不要链接它 |

---

## 10. 参考源码位置

| 内容 | 位置 |
|---|---|
| `-t` 任务分支（不初始化 collector） | `src/zabbix_agent/zabbix_agentd.c:1691-1728` |
| `system_cpu_util()` 的 collector 检查 | `src/libs/zbxsysinfo/win32/cpu.c:241` |
| `cpu_collector_started()` | `src/libs/zbxsysinfo/common/stats.c:44-47` |
| `queue_counter` 创建 | `src/libs/zbxsysinfo/common/cpustat.c:234` |
| `zbx_init_collector_data()` | `src/libs/zbxsysinfo/common/stats.c:159` |
| `zbx_init_perf_collector()` | `src/libs/zbxsysinfo/win32/perfstat/perfstat.c:421` |
| `init_cpu_collector()` | `src/libs/zbxsysinfo/common/cpustat.c:117` |
| 每秒采样 `collect_perfstat()` | `src/libs/zbxsysinfo/win32/perfstat/perfstat.c:495` |
| `get_cpu_perf_counter_value()` | `src/libs/zbxsysinfo/common/cpustat.c:320` |
| 窗口平均 `compute_average_value()` | `src/libs/zbxsysinfo/win32/perfstat/perfstat.c:377-405` |
| 清理顺序说明 | `src/zabbix_agent/zabbix_agentd.c:1730` |
| `ZBX_MAX_COLLECTOR_PERIOD` | `include/zbxsysinfo.h:42-44` |
