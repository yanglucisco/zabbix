# Zabbix C Agent 网卡采集接入 Java：实现说明与调用文档

> 环境：Windows 11 / MinGW-w64 gcc 16.1 / JDK 17 / Zabbix 8.2.0alpha1 源码（`E:\study\zabbix`）
>
> 生成日期：2026-12-01
>
> 当前状态：`net-native/` 目前只有本文档。第 7 节的核心结论已经用临时探针程序（链接同一批 Zabbix 对象，探针未入库）在本机验证；`zbxnet.dll`、JNI 绑定和 Java 封装尚未入库。

---

## 1. 背景与目标

网卡指标（`net.if.*`）的采集逻辑同样在 Agent 侧，Windows 的 C 语言实现在：

- `src/libs/zbxsysinfo/win32/net.c` — `net.if.in` / `net.if.out` / `net.if.total` / `net.if.discovery` / `net.if.list`
- `src/libs/zbxsysinfo/win32/win32.c:33-37` — 上述 item key 的注册表

目标：在 **Windows** 上的 Java 服务里复用这套 C 采集逻辑，且目标机 **不常驻 `zabbix_agentd` 进程**。

和 CPU 不同，网卡计数是 **累计值**，直接来自 Win32 的 MIB 接口表，没有 PDH 速率计数器，也不需要后台采样线程。因此方案更简单：

1. 把 `win32/net.c` 与它依赖的基础设施编译成 `zbxnet.dll`（不改任何 Zabbix 源码）；
2. JVM 通过 **JNI** 加载该 DLL；
3. Java 随时调用 `ifIn/ifOut/ifTotal/discovery/ifList`，DLL 内部直接调用 Zabbix 的 `net_if_*()`；
4. 速率（bytes/s）由调用方对两次累计值做差分，等价于 Zabbix server 的 **Change per second** 预处理。

---

## 2. 为什么不用现成的进程/协议方式

| 方式 | 结论 | 原因 |
|---|---|---|
| `zabbix_agentd -t "net.if.in[...]"` | 单次可用，不适合周期采样 | 与 `system.cpu.util` 不同，`net.if.*` 不依赖 collector：`-t` 分支最终会执行 `zbx_test_parameter()`（`src/zabbix_agent/zabbix_agentd.c:1691-1728`），`net_if_in()` 直接读 Win32 接口表，因此能返回一次累计值。但每个采样点都要启动一个进程；Windows 上的 `-t` 分支还会初始化 PDH collector（`zabbix_agentd.c:1693-1701`），开销远大于一次 JNI 调用。 |
| 被动检查（TCP 10050）/ `zabbix_get` | 不可用 | 必须有一个正在运行的 agent 进程 |
| `src/zabbix_java`（Java Gateway） | 不相关 | 它只是 JMX 代理，不调用 C agent 代码 |
| Java 直接 JNA/JNI 调 `GetIfEntry2` | 可行 | 但接口名匹配、GUID/IP 识别、字段模式映射、LLD JSON 都要自己重写；本方案直接复用 Zabbix 的实现，行为与 agent 完全一致 |

Windows 的 `net.if.*` 数据来源是 `iphlpapi.dll` 的 MIB API：

- `GetIfTable()` 枚举接口并取得 interface index；
- `GetIfEntry2()`（Vista / Server 2008 起）读取 64 位计数器；老系统回退到 `GetIfEntry()` 的 32 位计数器；
- `GetIpAddrTable()` 用于支持“按 IP 地址指定接口”。

---

## 3. 架构与调用链

```
Java: ZabbixNet.ifIn(ifName, mode) / ifOut / ifTotal / discovery() / ifList()
          │ JNI
          ▼
      zbxnet.dll
        ├─ zbxnet_if_in/out/total()
        │    构造 AGENT_REQUEST + AGENT_RESULT
        │    调用 Zabbix 的 net_if_in() / net_if_out() / net_if_total()
        ├─ zbxnet_if_discovery() → net_if_discovery() → Zabbix JSON writer
        └─ zbxnet_if_list()      → net_if_list()
               │
               ▼
       Win32 MIB API（iphlpapi）
         GetIfTable → GetIfEntry2（Vista+）/ GetIfEntry（回退）→ GetIpAddrTable
```

一次查询的完整路径（以 `net.if.in` 为例）：

1. `zbxnet_if_in()` 在栈上构造 `AGENT_REQUEST`（`nparam = 2`，`params = {if_name, mode}`，`timeout = 0`）和清零的 `AGENT_RESULT`；
2. 直接调用 `net_if_in(&request, &result)`，不经过 key 解析、不加载 metrics 注册表；
3. `net_if_in()` → `get_if_stats()`（`win32/net.c:333`）枚举全部接口，按描述、GUID 或 IPv4 地址找到目标接口；
4. 读取 `result.ui64`，或把 `result.msg` 复制成错误串；
5. `zbx_free_agent_result()` 释放结果。

**没有初始化、没有采样线程、没有全局状态**。DLL 加载后即可调用，Java 侧不存在 `init()/close()` 生命周期。

### 复用的 Zabbix 源码

| 文件 | 作用 |
|---|---|
| `src/libs/zbxsysinfo/win32/net.c` | 全部 `net.if.*` 逻辑、`zbx_ifrow_*` 兼容层、LLD JSON |
| `src/libs/zbxsysinfo/win32/win32.c` | item key 注册（仅作为行为参考，DLL 直接调用函数） |
| `src/libs/zbxjson/json.c`、`json_parser.c`、`jsonobj.c` | `net.if.discovery` 使用的 JSON writer |
| `src/libs/zbxalgo/hashset.c`、`vector.c`、`algodefs.c` | JSON 解析器/对象的依赖 |
| `src/libs/zbxcommon/common_str.c` | `zbx_oemcp_to_unicode()`、`zbx_acp_to_unicode()` |
| `src/libs/zbxcommon/misc.c`、`common_log.c`、`components_strings_representations.c`、`setproctitle.c` | 内存、日志等基础设施 |
| `src/libs/zbxstr/str.c`、`zbxnum/num.c` | 字符串、UTF-8 转换、数字校验 |
| `src/libs/zbxmutexs/mutexs.c`、`zbxtime/time.c`、`zbxthreads/threads.c` | 基础设施依赖 |

**不链接** `common/stats.c`、`cpustat.c`、`perfstat/perfstat.c`、`zbxwin32/perfmon.c`，也不需要 `-lpdh`。

关键点：`net_if_in/out/total/discovery/list` 都是非 static 的公开函数（声明在 `src/libs/zbxsysinfo/sysinfo.h`），且所需的 `get_rparam()`、`SET_*_RESULT`、`zbx_init_agent_result()` 都是 `include/module.h` 里的宏，所以适配层可以原样调用它们，无需复制或修改 Zabbix 源码。

---

## 4. 拟新增的文件与接口设计

### 4.1 文件清单

```
net-native/
├── IMPLEMENTATION.md        # 本文档（当前唯一文件）
├── zbxnet.h                 # 对外 C API
├── zbxnet.c                 # AGENT_REQUEST/AGENT_RESULT 适配层
├── zbx_shims.c              # zbx_strerror_from_system / zbx_win_getversion 等
├── zbx_jsonpath_stubs.c     # jsonpath 的 2 个空实现（见 5.2）
├── zbxnet_jni.c             # JNI 绑定
├── test_zbxnet.c            # C 层冒烟测试
├── build-mingw.sh           # 编译 DLL + 测试程序
├── build-java.sh            # 编译 Java 封装并运行冒烟测试
└── java/com/zabbix/net/
    ├── ZabbixNet.java       # Java 封装（静态工具类，线程安全）
    └── NetSmokeTest.java    # Java 冒烟测试
```

`zbxnet.dll` 的 JNI 符号绑定到 `com.zabbix.net.ZabbixNet`，与 CPU 方案的 `com.zabbix.cpu.ZabbixCpu` 互不冲突，两个 DLL 可以在同一个 JVM 里共存。

### 4.2 C API（`zbxnet.h`）

```c
/* mode 取值，NULL/空串等价于 "bytes" */
#define ZBXNET_MODE_BYTES    "bytes"
#define ZBXNET_MODE_PACKETS  "packets"
#define ZBXNET_MODE_ERRORS   "errors"
#define ZBXNET_MODE_DROPPED  "dropped"

/* 返回 0 成功，-1 失败（*error 为堆分配字符串） */
int  zbxnet_if_in(const char *if_name, const char *mode, zbx_uint64_t *value, char **error);
int  zbxnet_if_out(const char *if_name, const char *mode, zbx_uint64_t *value, char **error);
int  zbxnet_if_total(const char *if_name, const char *mode, zbx_uint64_t *value, char **error);

/* *json 为 LLD JSON 文本；*text 为 net.if.list 的表格文本 */
int  zbxnet_if_discovery(char **json, char **error);
int  zbxnet_if_list(char **text, char **error);

/* 释放上面返回的 *error / *json / *text */
void zbxnet_free_string(char *string);
```

- `if_name`：接口描述（UTF-8）、GUID 字符串（`{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}`，38 字符）或 IPv4 地址；匹配规则与 agent 完全一致（见 4.3）。
- `mode`：`bytes` / `packets` / `errors` / `dropped`，映射见 6.2；非法值返回 agent 的原始错误 `Invalid second parameter.`。
- 计数是 **自接口/驱动加载以来的累计值**，不是速率。

适配层核心（示意）：

```c
static int	call_metric(int (*fn)(AGENT_REQUEST *, AGENT_RESULT *),
		const char *if_name, const char *mode, zbx_uint64_t *value, char **error)
{
	AGENT_REQUEST	request;
	AGENT_RESULT	result;
	char		*params[2];
	int		ret;

	memset(&request, 0, sizeof(request));
	memset(&result, 0, sizeof(result));
	params[0] = (char *)if_name;
	params[1] = (char *)mode;
	request.nparam = 2;
	request.params = params;

	ret = fn(&request, &result);

	if (SYSINFO_RET_OK == ret && ZBX_ISSET_UI64(&result))
	{
		*value = result.ui64;
	}
	else
	{
		*error = zbx_strdup(NULL, ZBX_ISSET_MSG(&result) ? result.msg :
				"Cannot obtain network interface information.");
		ret = -1;
	}

	zbx_free_agent_result(&result);

	return ret;
}
```

`net_if_discovery()` 的 `result.str` 是 `strdup()` 出来的整个 JSON，`net_if_list()` 的 `result.text` 是拼接好的文本，二者复制给调用方后都要 `zbx_free_agent_result()`。

### 4.3 接口匹配规则（与 agent 一致）

`get_if_stats()`（`win32/net.c:333-425`）对每个接口依次尝试：

1. 如果 `if_name` 长度正好 38 且首尾是 `{`、`}`，比较接口 **GUID**（`net.c:389-394`）；
2. 否则比较接口 **描述**（UTF-8，来自 `MIB_IF_ROW2::Description`）；
3. 再比较该接口的 **IPv4 地址**（`GetIpAddrTable`，`inet_ntoa` 格式）。

比较使用 `strcmp()`，**区分大小写**；命中第一个匹配即返回。描述重复时只有第一个接口能被按名字访问，此时应使用 GUID。

### 4.4 JNI 绑定（`zbxnet_jni.c`）

导出 5 个函数，类名固定为 `com.zabbix.net.ZabbixNet`：

```c
Java_com_zabbix_net_ZabbixNet_nativeIfIn
Java_com_zabbix_net_ZabbixNet_nativeIfOut
Java_com_zabbix_net_ZabbixNet_nativeIfTotal
Java_com_zabbix_net_ZabbixNet_nativeDiscovery
Java_com_zabbix_net_ZabbixNet_nativeIfList
```

失败时 `ThrowNew(java/lang/IllegalStateException, message)`，并释放错误串。无 `nativeInit` / `nativeShutdown`。

### 4.5 Java 封装（`ZabbixNet.java`）

- 设计成 **静态工具类**（私有构造器）：没有原生资源需要关闭，避免调用方误以为要 `init()`/`close()`；
- 类加载时按 `-Dzbxnet.path` → 工作目录 `zbxnet.dll` → `net-native/build/zbxnet.dll` 的顺序 `System.load(绝对路径)`；
- 所有 native 调用在静态锁 `LOCK` 上串行化，原因见 8.8；
- 计数器用 Java `long` 接收（`jlong`）；64 位无符号计数只有在超过 `2^63` 时才会溢出成负数，实际不可能达到。

### 4.6 与 CPU 方案的关键差异

| 差异 | 原因 |
|---|---|
| 无 `init()` / `close()` / 采样线程 / 900 槽环形缓冲 | `net.if.*` 直接读累计计数器，没有 PDH 速率计数器那样的“至少两个采样点”约束 |
| 不链接 PDH，也不加 `-lpdh` | 数据来自 iphlpapi 的 MIB API |
| 新增 `zbxjson`（`json.c`/`json_parser.c`/`jsonobj.c`）和 `hashset.c` | `net_if_discovery()` 使用 Zabbix 的 JSON writer；其对象模型依赖哈希表 |
| 新增 2 个 `zbx_jsonpath_*` 空实现 | `json.c` 的读取路径引用了 jsonpath，但 `net.if.*` 从不解析 JSON；用空 stub 避免引入 PCRE |
| 速率在 Java 侧计算 | Zabbix agent 返回累计值，server 通过 “Change per second” 预处理得到速率；DLL 保持无状态 |
| `zbx_shims.c` 可精简 | net 链路只需要 `zbx_strerror_from_system()` 和 `zbx_win_getversion()`；`ZBX_IS_RUNNING` 等只被 CPU 的 `stats.c` 使用 |

---

## 5. 构建与运行

### 5.1 环境要求

- Windows 10/11 x64（需要 `GetIfEntry2`，因此实际上要求 Vista+；Win10/11 必然满足）
- MinGW-w64 gcc（64 位），本机路径 `C:\Users\hp\mingw64\bin\gcc`
- JDK 17（本机 `E:\java\jdk-17.0.0.1`）
- DLL 与 JVM 位数一致

### 5.2 编译

编译宏与 cpu-native 相同（含 `-include zbxnet_prelude.h`，内容照搬 `cpu-native/zbxcpu_prelude.h`：先让 `zbxtypes.h` 走通用分支，再定义 `_WINDOWS`，并把 `ZBX_THREAD_LOCAL` 改为 `_Thread_local`）。

对象列表（已用探针验证可编译、可链接）：

```
net-native/zbxnet.c
net-native/zbx_shims.c
net-native/zbxnet_jni.c
net-native/zbx_jsonpath_stubs.c
src/libs/zbxsysinfo/win32/net.c          → win32_net.o
src/libs/zbxjson/json.c                  → json.o
src/libs/zbxjson/json_parser.c           → json_parser.o
src/libs/zbxjson/jsonobj.c               → jsonobj.o
src/libs/zbxalgo/hashset.c               → hashset.o
src/libs/zbxalgo/vector.c
src/libs/zbxalgo/algodefs.c
src/libs/zbxcommon/misc.c
src/libs/zbxcommon/common_str.c
src/libs/zbxcommon/common_log.c
src/libs/zbxcommon/components_strings_representations.c
src/libs/zbxcommon/setproctitle.c
src/libs/zbxstr/str.c
src/libs/zbxnum/num.c
src/libs/zbxmutexs/mutexs.c
src/libs/zbxtime/time.c
src/libs/zbxthreads/threads.c
```

链接参数：

```bash
-liphlpapi -lws2_32 -ladvapi32 -lpsapi -luuid -lole32 -loleaut32 -lshlwapi \
-static -static-libgcc -Wl,--export-all-symbols
```

`zbx_jsonpath_stubs.c` 只需两个符号：

```c
void	zbx_jsonpath_clear(void *jsonpath) { (void)jsonpath; }
int	zbx_jsonpath_compile(const char *path, void *jsonpath) { (void)path; (void)jsonpath; return 0; }
```

它们只在 `json.c` 的 JSON 读取函数中被调用，`net.if.*` 不会走到；不提供就会在链接阶段报 `undefined reference`。若今后需要完整的 JSON path 功能，改为链接 `src/libs/zbxjson/jsonpath.c` + `zbxregexp` + PCRE2，并去掉 stub。

产物：

- `net-native/build/zbxnet.dll` — JNI 原生库
- `net-native/build/zbxnet_test.exe` — C 层测试程序

### 5.3 运行测试

```bash
# C 层：discovery + list + 对指定接口的 in/out/total
./net-native/build/zbxnet_test.exe "Realtek USB GbE Family Controller"

# Java 层（先 javac 再运行）
bash net-native/build-java.sh
```

---

## 6. Java 如何调用

### 6.1 最小示例

```java
import com.zabbix.net.ZabbixNet;

public class Demo {
    public static void main(String[] args) {
        String json = ZabbixNet.discovery();          // LLD JSON
        System.out.println(json);

        long in  = ZabbixNet.ifIn("Realtek USB GbE Family Controller", ZabbixNet.BYTES);
        long out = ZabbixNet.ifOut("Realtek USB GbE Family Controller", ZabbixNet.BYTES);
        long err = ZabbixNet.ifTotal("Realtek USB GbE Family Controller", ZabbixNet.ERRORS);

        System.out.printf("in=%d bytes, out=%d bytes, total errors=%d%n", in, out, err);
    }
}
```

### 6.2 API 说明

| 方法 | 说明 |
|---|---|
| `ZabbixNet.ifIn(String ifName, String mode)` | `net.if.in`，返回累计值 |
| `ZabbixNet.ifOut(String ifName, String mode)` | `net.if.out` |
| `ZabbixNet.ifTotal(String ifName, String mode)` | `net.if.total`，in + out |
| `ZabbixNet.discovery()` | `net.if.discovery`，返回 `[{"{#IFNAME}":...,"{#IFGUID}":...}]` |
| `ZabbixNet.ifList()` | `net.if.list`，返回“类型 / 管理状态 / IP / 描述”表格文本 |
| `ZabbixNet.BYTES/PACKETS/ERRORS/DROPPED` | mode 常量，与 agent 的参数一致 |

`mode` 与字段的对应关系（`win32/net.c:456-470`、`506-520`、`556-570`）：

| mode | `net.if.in` | `net.if.out` | `net.if.total` |
|---|---|---|---|
| `bytes`（默认） | `InOctets` | `OutOctets` | `InOctets + OutOctets` |
| `packets` | `InUcastPkts + InNUcastPkts` | `OutUcastPkts + OutNUcastPkts` | 四者之和 |
| `errors` | `InErrors` | `OutErrors` | 两者之和 |
| `dropped` | `InDiscards + InUnknownProtos` | `OutDiscards` | 三者之和 |

错误都会以 `IllegalStateException` 抛出，消息来自原生层：

- `Invalid first parameter.`
- `Invalid second parameter.`
- `Cannot obtain network interface information.`

### 6.3 速率：对累计值做差分

Zabbix agent 的 `net.if.in[...]` 返回累计字节数，官方模板用 server 端预处理 **Change per second** 得到速率。Java 侧等价写法：

```java
String name = "Realtek USB GbE Family Controller";

long t0 = System.nanoTime();
long b0 = ZabbixNet.ifIn(name, ZabbixNet.BYTES);
Thread.sleep(60_000);                       // 与 Zabbix 采集间隔一致时为 1 分钟平均速率
long t1 = System.nanoTime();
long b1 = ZabbixNet.ifIn(name, ZabbixNet.BYTES);

double bytesPerSecond = (b1 - b0) * 1_000_000_000.0 / (t1 - t0);
```

约定：

- `b1 < b0` 表示计数器回绕/接口重置（32 位计数器回退路径或驱动重载），这一周期应丢弃，不能算出负数；
- 采样间隔越长，速率越平滑；间隔过短时抖动大；
- 需要 `avg1/avg5/avg15` 那种多窗口时，在 Java 里保存多个历史点即可，不需要原生线程。

### 6.4 线程安全与生命周期

```java
// 直接调用即可，无 init/close；内部静态锁串行化
long v = ZabbixNet.ifIn("USB2.0 Ethernet Adapter", ZabbixNet.BYTES);
```

- **没有生命周期限制**：DLL 加载后可在整个 JVM 生命周期内反复调用；不存在 CPU 方案“一个进程只能 init 一次”的问题。
- 原生静态状态只有 `win32/net.c:31` 的 `pGetIfEntry2` 和 `zbx_ifrow_init()` 里的 `check_done` 懒初始化，二者未加锁；Java 封装用静态锁串行化，避免多线程首次调用竞争。
- 一次查询会枚举全部接口（`GetIfTable` 两次：先取大小、再取数据），接口多时是 O(n)，但单次耗时通常在亚毫秒级；没有常驻线程，也没有额外进程。

### 6.5 接入现有 Java 工程

1. 把 `net-native/java/com/zabbix/net/ZabbixNet.java` 复制到新工程的 `src/com/zabbix/net/`，**保持包名、类名和 5 个 native 方法签名不变**；
2. 把 64 位 `zbxnet.dll` 放到工程根目录（IDEA 默认工作目录），或用 `-Dzbxnet.path=<绝对路径>` 指定；
3. 加载顺序：`-Dzbxnet.path` → 工作目录 `zbxnet.dll` → `net-native/build/zbxnet.dll`；`System.load` 只接受绝对路径，不走 `java.library.path`；
4. 与 cpu-native 的 `PORTING.md` 规则相同：DLL 不要放 `src/` 或 `out/`，工程保持非模块化。

### 6.6 改包名 / 类名怎么办

JNI 符号由“包名 + 类名 + 方法名”决定。当前设计写死为：

```c
Java_com_zabbix_net_ZabbixNet_nativeIfIn
```

改包名或类名时必须同步修改 `zbxnet_jni.c`，或先用 `javac -h` 生成头文件再按生成的名字实现。

---

## 7. 验证结果（临时探针实测）

验证方式：用与 5.2 相同的编译宏/对象列表，额外写一个临时 `main()`（不入库），构造 `AGENT_REQUEST` 后直接调用 `net_if_*`，在 Zabbix 8.2.0alpha1 源码 + MinGW-w64 gcc 16.1 上编译运行。

| 项目 | 结果 |
|---|---|
| `win32/net.c` 编译 | 通过；仅 1 个 `-Wpointer-sign` 警告（`net.c:288`，`BYTE *` 传给 `const char *`），可加 `-Wno-pointer-sign` 消除 |
| 链接 | `net.o + json*.o + hashset.o + jsonpath stub + 基础设施对象` 链接成功 |
| `net.if.discovery` | 返回 `[{"{#IFNAME}":"...","{#IFGUID}":"{...}"},...]`；本机枚举到 73 个接口（含 WFP/NPCAP/Hyper-V 虚拟接口） |
| `net.if.list` | 四列文本：`类型 / admin 状态 / IPv4 或 - / 描述`；部分虚拟适配器显示 `unknown` 管理状态 |
| 接口匹配 | 描述、GUID、IPv4 三种方式均能命中同一接口，计数一致（如 `USB2.0 Ethernet Adapter`、`{4A466291-...}`、`192.168.40.24`） |
| 计数读取 | `net.if.in bytes = 6932042509`、`packets = 8102117`、`net.if.out bytes = 2618656518`、`net.if.total bytes = 9550699387`（本机 2026-12-01 瞬时值，仅说明取值正确） |
| 非法 mode | `net.if.in "..." bogus` → `Invalid second parameter.` |
| 未知接口 | `net.if.in "no-such-if" bytes` → `Cannot obtain network interface information.` |
| 探测程序导入的 DLL | `IPHLPAPI.DLL`、`KERNEL32.dll`、`WS2_32.dll`、UCRT `api-ms-win-crt-*`；**无 `pdh.dll`** |
| JNI / Java 封装 | 尚未实现，本文档为设计；第 4 节的接口与第 5 节的对象列表已按探针验证结果编写 |

---

## 8. 限制与注意事项

1. **仅 Windows**：复用 `win32/net.c`；Linux 的 `net.if.*` 走 `/proc/net/dev`，不在本 DLL 覆盖范围内。
2. **累计值语义**：返回的是接口启动以来的累计量，不是速率；速率需调用方差分（6.3），并处理回绕/重置。
3. **64 位与 32 位**：Vista+ 通过 `GetIfEntry2` 得到 64 位计数；老系统回退到 `GetIfEntry` 的 32 位计数字段（`win32/net.c:55-91`），4 GiB 附近可能回绕。目标 Win10/11 不会走回退路径。
4. **Windows 没有 `net.if.collisions`，也没有 `net.if.get`**：这两个 key 只在 Linux 注册（`linux/linux.c:41-46`）；Windows 注册表只有 `net.if.in/out/total/discovery/list`（`win32/win32.c:33-37`）。
5. **LLD 结果包含虚拟/过滤接口**：本机 73 个接口里大量是 WFP、NPCAP、Hyper-V 过滤栈和 WAN Miniport。做监控时应在 LLD 过滤规则或 Java 侧按 `{#IFNAME}` 后缀/前缀筛选，例如排除 `-WFP ...`、`-Npcap Packet Driver (NPCAP)-...`、`Hyper-V`、`Software Loopback`。
6. **按名字匹配是精确、区分大小写的 `strcmp`**：描述要写全（包括 `#2`、`-0000` 后缀）；描述重复时只有第一个接口可被按名命中，此时用 `{#IFGUID}`。
7. **按 IP 匹配只支持 IPv4**：`GetIpAddrTable` + `inet_ntoa`；IPv6 地址不能作为 `if_name`。
8. **并发**：`pGetIfEntry2` / `check_done` 是未加锁的静态懒初始化（`win32/net.c:55-91`）。Java 封装用静态锁串行化；若绕过封装直接调用 C API，需自行加锁或只在单线程使用。
9. **每次调用都全量枚举接口**：没有缓存 index；接口很多时延时会略高，但无阻塞、无后台线程。
10. **AGPLv3**：链接 Zabbix 源码会使组合作品受 AGPLv3 约束（含网络服务条款）。若用于闭源分发，应改为纯 Java + JNA 直接调用 `GetIfTable/GetIfEntry2` 并自行实现匹配与 JSON。
11. **描述编码**：`MIB_IF_ROW2::Description` 经 `zbx_unicode_to_utf8()` 转成 UTF-8；老系统的 `MIB_IFROW::bDescr` 按 OEM/ANSI 代码页转换。Java 侧收到的是 UTF-8。
12. **`unknown` 管理状态**：`net.if.list` 对部分虚拟适配器显示 `unknown`，这是 `AdminStatus` 取值不在 0/1 内的正常表现（`net.c:669-677`）。

---

## 9. 故障排查

| 现象 | 原因 / 处理 |
|---|---|
| `UnsatisfiedLinkError: Can't load ...zbxnet.dll` | 路径不对、位数不匹配，或不是 Windows 环境 |
| `UnsatisfiedLinkError: no zbxnet in java.library.path` | 代码用了 `System.loadLibrary`；当前设计用 `System.load(绝对路径)`，请设置 `-Dzbxnet.path` |
| `IllegalStateException: Cannot obtain network interface information.` | `if_name` 没命中：先用 `discovery()`/`ifList()` 确认完整描述，注意大小写与后缀；或改用 `{#IFGUID}` |
| `IllegalStateException: Invalid second parameter.` | `mode` 不是 `bytes/packets/errors/dropped`（空串等价于 `bytes`） |
| `IllegalStateException: Invalid first parameter.` | `if_name` 为空 |
| 数值一直是 0 | 接口未启用/无流量；环回接口的计数可能就是 0 |
| 数值看起来“只增不减” | 正常：这是累计值；速率要差分（6.3） |
| 两个同名接口只有一个能查到 | `get_if_stats()` 返回第一个 `strcmp` 命中项；改用 GUID |
| 链接时报 `undefined reference to zbx_jsonpath_compile/clear` | 没有把 `zbx_jsonpath_stubs.c` 加入对象列表（见 5.2） |
| 链接时报 `GetIfEntry2` 相关错误 | 没有加 `-liphlpapi`，或 MinGW 头文件过旧 |

---

## 10. 参考源码位置

| 内容 | 位置 |
|---|---|
| Windows `net.if.*` 注册表 | `src/libs/zbxsysinfo/win32/win32.c:33-37` |
| Linux 独有 key（collisions/get） | `src/libs/zbxsysinfo/linux/linux.c:41-46` |
| `GetIfEntry2` 动态解析与回退 | `src/libs/zbxsysinfo/win32/net.c:26-31`、`55-91` |
| `zbx_ifrow_init()` 懒初始化 | `src/libs/zbxsysinfo/win32/net.c:55-91` |
| `get_if_stats()` 接口查找 | `src/libs/zbxsysinfo/win32/net.c:333-425` |
| GUID 识别（38 字符） | `src/libs/zbxsysinfo/win32/net.c:389-394` |
| `net_if_in()` | `src/libs/zbxsysinfo/win32/net.c:427-475` |
| `net_if_in()` 的 mode 映射 | `src/libs/zbxsysinfo/win32/net.c:456-470` |
| `net_if_out()` | `src/libs/zbxsysinfo/win32/net.c:477-525` |
| `net_if_total()` | `src/libs/zbxsysinfo/win32/net.c:527-577` |
| `net_if_discovery()` | `src/libs/zbxsysinfo/win32/net.c:579-650` |
| LLD 字段 `{#IFNAME}` / `{#IFGUID}` | `src/libs/zbxsysinfo/win32/net.c:627`、`631` |
| 类型/管理状态字符串 | `src/libs/zbxsysinfo/win32/net.c:652-677` |
| `net_if_list()` | `src/libs/zbxsysinfo/win32/net.c:679-785` |
| `AGENT_REQUEST` / `AGENT_RESULT` 与 SET 宏 | `include/module.h:36`、`120-165` |
| JSON writer API | `include/zbxjson.h:345-360` |
| `-t` 任务分支（会执行 item，Windows 上初始化 PDH） | `src/zabbix_agent/zabbix_agentd.c:1691-1728` |
