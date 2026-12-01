# 把 zbxcpu.dll 移植到独立 Java 控制台工程

> 环境：Windows 10/11 x64、JDK 17 64 位、IntelliJ IDEA 普通 Java 工程（无 Maven/Gradle/Spring）。
> 源工程：`E:\study\zabbix\cpu-native`。

## 1. 结论：只复制 DLL 不够

`zbxcpu.dll` 的 JNI 符号在编译时绑定到了这个类：

```java
package com.zabbix.cpu;

public final class ZabbixCpu
```

导出的 4 个符号（可用 `objdump -p zbxcpu.dll | Select-String Java_com_zabbix_cpu` 验证）：

```text
Java_com_zabbix_cpu_ZabbixCpu_nativeInit
Java_com_zabbix_cpu_ZabbixCpu_nativeCpuNum
Java_com_zabbix_cpu_ZabbixCpu_nativeCpuUtil
Java_com_zabbix_cpu_ZabbixCpu_nativeShutdown
```

JVM 按“包名 + 类名 + 方法名”查找 native 实现。因此新工程必须同时满足：

1. 复制 `ZabbixCpu.java`，保留 `package com.zabbix.cpu;`、类名 `ZabbixCpu`、4 个
   `private static native` 方法名与参数列表；
2. 复制 64 位 `zbxcpu.dll`；
3. 让 `ZabbixCpu` 的静态初始化块能找到 DLL；
4. 运行用的 JVM 是 64 位。

只复制 DLL、自己写一个 `com.example.Cpu.nativeInit()`，DLL 能加载，但第一次调用会抛
`UnsatisfiedLinkError`（找不到对应 JNI 符号）。

## 2. 推荐目录结构

```text
MyProject/                          <- IDEA 内容根目录，也是默认工作目录
├── .idea/                          <- IDEA 自动生成，不用手动创建
├── src/                            <- Sources Root
│   ├── Main.java
│   └── com/zabbix/cpu/
│       └── ZabbixCpu.java          <- 包名、类名、native 声明都不能改
└── zbxcpu.dll                      <- 64 位 DLL，放根目录
```

- DLL 放项目根目录，是因为 IDEA 运行配置的默认工作目录就是项目内容根目录；这样不需要任何 VM option。
- 不要放进 `src/`：`System.load` 不扫描 classpath，二进制文件放源码目录不会生效。
- 不要放进 `out/`：Build/Rebuild 会清理输出目录。
- 如果坚持放 `native/zbxcpu.dll`，运行时加 VM option：`-Dzbxcpu.path=native/zbxcpu.dll`
  （相对路径按工作目录解析）。

## 3. 复制哪些文件

| 源 | 目标 | 必需 |
|---|---|---|
| `build\zbxcpu.dll`（335,339 字节） | `MyProject\zbxcpu.dll` | 是 |
| `java\com\zabbix\cpu\ZabbixCpu.java` | `MyProject\src\com\zabbix\cpu\ZabbixCpu.java` | 是 |
| `java\com\zabbix\cpu\CpuSmokeTest.java` | `MyProject\src\com\zabbix\cpu\CpuSmokeTest.java` | 否（自测用） |

不要复制 `build\zbxcpu_test.exe`、`.c/.h`、`build-mingw.sh`，新工程不需要它们；也不要复制旧的
`build\classes`，让 IDEA 从源码重新编译。

DLL 只依赖 Windows 系统库（`KERNEL32.dll`、`ADVAPI32.dll`、`pdh.dll`、UCRT `api-ms-win-crt-*`），
没有需要一起复制的第三方运行库（无 `libgcc_s_*.dll`、`libwinpthread-1.dll`）。

复制后在 IDEA 里确认：

- `src` 已标记为 Sources Root（右键 → Mark Directory as → Sources Root）；
- `ZabbixCpu.java` 第一行是 `package com.zabbix.cpu;`，文件位于 `src\com\zabbix\cpu\`；
- 工程没有 `module-info.java`（有就删掉，保持非模块化）。

## 4. DLL 加载顺序

`ZabbixCpu` 的静态初始化块按下面的顺序解析 DLL（`resolveLibrary()`）：

1. 系统属性 `-Dzbxcpu.path=<路径>`（设置了就只认它，不再回退）；
2. 工作目录下的 `zbxcpu.dll`（IDEA 默认 = 项目根目录）；
3. 旧路径 `cpu-native/build/zbxcpu.dll`（兼容本仓库的 `build-java.sh`）。

相对路径会先按工作目录转成绝对路径，因为 `System.load` 只接受绝对路径。它**不使用**
`java.library.path`，也不扫描 classpath。

所以最简单的用法是：DLL 放项目根，直接 Run，不需要任何 VM option。
如果 DLL 在别处，加 VM option（路径含空格时加引号；不展开 `%USERPROFILE%` 等环境变量）：

```text
-Dzbxcpu.path=C:\path\to\zbxcpu.dll
```

## 5. 最小 Main.java

放到 `MyProject\src\Main.java`（默认包）：

```java
import com.zabbix.cpu.ZabbixCpu;

/**
 * Minimal console demo for a plain IDEA project.
 */
public final class Main {

    private Main() {
    }

    public static void main(String[] args) {
        // The native collector supports exactly one init()/close() cycle per JVM.
        try (ZabbixCpu cpu = new ZabbixCpu().init()) {
            System.out.println("logical CPUs: " + cpu.cpuNum());
            // avg1 = mean of up to 60 one-second samples; early samples are used as-is.
            System.out.printf("CPU total (avg1): %.2f%%%n", cpu.cpuUtil(ZabbixCpu.AVG1));
        } catch (IllegalStateException e) {
            System.err.println("CPU collector error: " + e.getMessage());
        }
    }
}
```

示例注释用英文，是为了避免 Windows 上 javac 默认按 GBK 读源码时的编码问题；如果你想写中文注释，
统一用 UTF-8 保存源码，并在命令行编译时加 `-encoding UTF-8`（IDEA 默认按工程编码处理）。

`init()` 首次调用可能阻塞 1–5 秒，等待 PDH 速率计数器拿到至少两个采样点。
如果 DLL 加载失败，`new ZabbixCpu()` 的类初始化会直接抛 `UnsatisfiedLinkError`，按第 10 节排查。

## 6. IDEA 配置

1. File → Project Structure → Project：SDK 选择 **64 位 JDK 17**，Language level 17。
2. Run → Edit Configurations → Application：
   - Main class：`Main`
   - Working directory：保持默认（`$MODULE_WORKING_DIR$`，单模块即项目根）；如果改过，
     改回项目根或改用 `-Dzbxcpu.path`。
   - VM options：DLL 在项目根时留空。
3. Run。

## 7. 预期输出

本机（20 逻辑 CPU）示例：

```text
logical CPUs: 20
CPU total (avg1): 10.25%
```

- 逻辑 CPU 数应与任务管理器 / `[Environment]::ProcessorCount` 一致。
- 百分比随负载变化；刚启动时 `avg1` 只基于少量样本，可能与稳定值不同。
- 同一个 JVM 内不要 `close()` 后再 `init()`；IDEA 每次 Run 都是新 JVM，重复运行没问题。

## 8. 移植前检查

### 8.1 JVM 位数

```powershell
java -version
```

输出必须包含 `64-Bit Server VM`。IDEA 里实际运行的是 Project SDK，不是 IDEA 自带 JBR：

```powershell
& "E:\java\jdk-17.0.0.1\bin\java.exe" -version
```

也可以看 `java -XshowSettings:properties -version` 中的 `os.arch = amd64`。

### 8.2 DLL 是这个 64 位构建

```powershell
$dll = 'E:\study\zabbix\cpu-native\build\zbxcpu.dll'
Get-Item $dll | Format-List Length, LastWriteTime
(Get-FileHash $dll -Algorithm SHA256).Hash
```

期望 `Length = 335339`，SHA-256 为
`0D10CCDA93F1ED7CE53EDAF47D34A14A0A68AE9AF450E93F70E22C6DF0C32370`
（重新编译会变化；复制到新工程后应与源文件一致）。

可选：直接读 PE 头确认架构：

```powershell
$b = [System.IO.File]::ReadAllBytes($dll)
$pe = [System.BitConverter]::ToInt32($b, 0x3C)
'PE machine: 0x{0:X4}' -f [System.BitConverter]::ToUInt16($b, $pe + 4)
```

`0x8664` = x86-64。

## 9. 验证

1. 在 IDEA 运行 `Main`：看到 `logical CPUs: 20` 和一行百分比。
2. 对照系统计数器：

```powershell
Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 5
```

两边数值应处于同一量级，不会完全相同：Zabbix 是 1 秒样本的窗口均值，`Get-Counter` 是它自己的采样。
如果提示找不到计数器，先列出本地化路径：

```powershell
Get-Counter -ListSet Processor | Select-Object -ExpandProperty PathsWithInstances |
    Select-String '_Total'
```

3. 不用 IDEA 的等价命令（在项目根目录执行）：

```powershell
New-Item -ItemType Directory -Force out | Out-Null
javac -encoding UTF-8 -d out src\Main.java src\com\zabbix\cpu\ZabbixCpu.java
java -cp out Main
java -Dzbxcpu.path="$PWD\zbxcpu.dll" -cp out Main
```

两条 `java` 命令都应输出同样内容。

4. 逻辑 CPU 数核对：

```powershell
[Environment]::ProcessorCount
```

## 10. 故障排查

| 现象 | 原因 | 处理 |
|---|---|---|
| `UnsatisfiedLinkError: zbxcpu.dll not found. Tried ...` | DLL 不在工作目录，旧路径也不存在 | DLL 放项目根，或把 Run 配置的 Working directory 设为项目根，或加 `-Dzbxcpu.path` |
| `UnsatisfiedLinkError: zbxcpu: -Dzbxcpu.path=... resolves to ...` | 属性路径写错或文件没复制 | 用绝对路径；含空格时加引号；相对路径按工作目录解析 |
| `UnsatisfiedLinkError: ... Can't find dependent libraries` | 文件不完整、系统依赖缺失或架构不符 | 重新复制 335,339 字节的 DLL；Win10/11 自带 UCRT；用 `dumpbin /dependents` 查看依赖 |
| `Can't load AMD 64-bit .dll on a IA 32-bit platform` | 运行 JVM 是 32 位 | 换 64 位 JDK 17，检查 IDEA Project SDK |
| `Can't load IA 32-bit .dll on a AMD 64-bit platform` / `不是有效的 Win32 应用程序` | DLL 不是这个 64 位构建 | 从 `cpu-native\build\zbxcpu.dll` 重新复制 |
| `UnsatisfiedLinkError: no zbxcpu in java.library.path` | 代码用了 `System.loadLibrary("zbxcpu")`，不是本方案的 `System.load` | 恢复仓库版 `ZabbixCpu.java`；`java.library.path` 对当前实现无效 |
| `UnsatisfiedLinkError: Expecting an absolute path of the library` | 有人把相对路径直接传给了 `System.load` | 恢复本方案的 `resolveLibrary()`（它会 `toAbsolutePath()`） |
| `UnsatisfiedLinkError: ... ZabbixCpu.nativeInit()` 等 | 包名/类名/方法名/签名被改，JNI 符号对不上 | 恢复 `com.zabbix.cpu.ZabbixCpu`；不要用 IDE 重命名这个类，也不要给 native 方法加重载 |
| `NoClassDefFoundError: Could not initialize class com.zabbix.cpu.ZabbixCpu` | 静态初始化此前已失败（真正原因看第一次的 `UnsatisfiedLinkError`） | 修复根因后重启 JVM；IDEA 重新 Run |
| `Access is denied` / 覆盖 DLL 提示“另一个程序正在使用此文件” | DLL 被运行中的 `java` 进程占用、权限不足，或从网络复制被标记 | 停止运行中的 Java 进程；`Unblock-File .\zbxcpu.dll`；复制到本地磁盘 |
| `IllegalStateException: CPU collector is closed and cannot be reinitialized` | 同一 JVM 中 `close()` 后又 `init()` | 原生层只允许一个 init/close 周期；重启 JVM，全局只建一个实例 |
| `IllegalStateException: CPU performance counters did not become ready` / `cannot initialize CPU performance counters` | PDH 计数器不可用：权限、计数器损坏或非 Windows | 用 `Get-Counter`/`typeperf` 验证；管理员执行 `lodctr /R` 重建计数器；确认在 Windows 上运行 |
| `IllegalStateException: invalid interval` / `invalid CPU number` | 参数越界 | 区间 1..900；cpuNum 为 -2 或 0..cpuNum-1 |
| 编译时报找不到 `ZabbixCpu` | 文件不在 `src\com\zabbix\cpu\`、`src` 未标记 Sources Root，或包声明不符 | 修正目录与 `package`，重新标记 Sources Root |
| `UnsupportedClassVersionError` | 用更高版本 JDK 编译、更低版本运行 | 统一用 JDK 17 |
| 数值与任务管理器不同 | 统计窗口不同 | 正常；用同一时间窗的 `Get-Counter` 对比 |

## 11. 改包名/类名（不建议）

JNI 符号由“包名 + 类名 + 方法名”决定（`.` 变 `_`，标识符中的 `_` 变 `_1`；重载方法还要带签名后缀）。
当前 DLL 的 4 个符号写死在 `cpu-native\zbxcpu_jni.c`。改 Java 包名/类名后，DLL 仍能加载，
但 native 调用会因找不到符号失败。

如果确实要改：

1. 修改 Java 包名/类名，保留 4 个 native 方法名与签名，不要加重载；
2. 修改 `cpu-native\zbxcpu_jni.c` 中 4 个 `Java_...` 函数名（或用 `javac -h` 生成头文件后照抄）；
3. 在本机用 MinGW-w64 64 位重新编译：`bash cpu-native/build-mingw.sh`；
4. 用新 DLL 替换项目中的旧 DLL，并同步文档。

推荐直接保留 `com.zabbix.cpu.ZabbixCpu`。另一种解耦方式是增加 `JNI_OnLoad` + `RegisterNatives`，
改动更大，不属于最小移植。

## 12. 其他

- **仅 Windows**：依赖 PDH，Linux 不能用这个 DLL。
- **一个 JVM 一次生命周期**：`close()` 后不能在同一 JVM 再 `init()`。
- **发布**：以后打成 jar 时，jar 内的 DLL 不能被 `System.load` 直接读取，需要解压到临时目录，
  或用 `-Dzbxcpu.path` 指向 jar 外的 DLL；当前控制台工程不需要这一步。
- **许可**：DLL 链接了 Zabbix 源码，随应用分发时组合作品受 AGPLv3 约束。
