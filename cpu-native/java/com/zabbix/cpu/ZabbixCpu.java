package com.zabbix.cpu;

import java.nio.file.Paths;

/**
 * Access to Zabbix agent's Windows CPU collector (PDH path).
 *
 * <p>The native library is loaded once per JVM. {@link #init()} starts a
 * one-second sampling thread inside the JVM process; there is no separate
 * agent process.</p>
 *
 * <p>The native collector is process-global: use one instance per JVM. All
 * native calls are serialized on a static lock so that JVM shutdown cannot
 * race with an in-flight query.</p>
 */
public final class ZabbixCpu implements AutoCloseable {

    /** Same as ZBX_CPUNUM_ALL. */
    public static final int ALL_CPUS = -2;

    /** Interval values accepted by system.cpu.util[...,avg1|avg5|avg15]. */
    public static final int AVG1 = 60;
    public static final int AVG5 = 300;
    public static final int AVG15 = 900;

    private static final String DEFAULT_LIBRARY = "cpu-native/build/zbxcpu.dll";
    private static final Object LOCK = new Object();

    static {
        String library = System.getProperty("zbxcpu.path", DEFAULT_LIBRARY);
        System.load(Paths.get(library).toAbsolutePath().toString());
    }

    private static native void nativeInit();

    private static native int nativeCpuNum();

    private static native double nativeCpuUtil(int cpuNum, int intervalSeconds);

    private static native void nativeShutdown();

    private boolean initialized;
    private boolean closed;
    private Thread shutdownHook;

    /**
     * Initializes the native collector. Idempotent. The first call blocks up to
     * five seconds until PDH counters produce their first values.
     */
    public ZabbixCpu init() {
        synchronized (LOCK) {
            if (closed) {
                throw new IllegalStateException("ZabbixCpu is closed");
            }

            if (!initialized) {
                nativeInit();
                initialized = true;

                shutdownHook = new Thread(() -> {
                    synchronized (LOCK) {
                        nativeShutdown();
                    }
                }, "zbxcpu-shutdown");
                Runtime.getRuntime().addShutdownHook(shutdownHook);
            }

            return this;
        }
    }

    /** Number of logical CPUs. */
    public int cpuNum() {
        synchronized (LOCK) {
            ensureInitialized();
            return nativeCpuNum();
        }
    }

    /** Total CPU utilization in percent, averaged over the last intervalSeconds. */
    public double cpuUtil(int intervalSeconds) {
        synchronized (LOCK) {
            ensureInitialized();
            return nativeCpuUtil(ALL_CPUS, intervalSeconds);
        }
    }

    /** Utilization of a single CPU (0-based) in percent. */
    public double cpuUtil(int cpuNum, int intervalSeconds) {
        synchronized (LOCK) {
            ensureInitialized();
            return nativeCpuUtil(cpuNum, intervalSeconds);
        }
    }

    private void ensureInitialized() {
        if (!initialized) {
            throw new IllegalStateException("call init() first");
        }
    }

    @Override
    public void close() {
        synchronized (LOCK) {
            if (closed) {
                return;
            }

            if (initialized) {
                nativeShutdown();
                initialized = false;
            }

            closed = true;

            if (shutdownHook != null) {
                try {
                    Runtime.getRuntime().removeShutdownHook(shutdownHook);
                } catch (IllegalStateException ignored) {
                    // JVM is already shutting down
                }
                shutdownHook = null;
            }
        }
    }
}
