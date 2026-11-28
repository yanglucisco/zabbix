package com.zabbix.cpu;

/**
 * Smoke test: error paths, total and per-CPU utilization.
 * Run via cpu-native/build-java.sh.
 */
public final class CpuSmokeTest {

    public static void main(String[] args) throws Exception {
        ZabbixCpu cpu = new ZabbixCpu();

        try {
            cpu.cpuUtil(ZabbixCpu.AVG1);
            System.out.println("ERROR: query before init was accepted");
        } catch (IllegalStateException e) {
            System.out.println("expected error: " + e.getMessage());
        }

        try (ZabbixCpu running = cpu.init()) {
            System.out.println("logical CPUs: " + running.cpuNum());

            for (int i = 0; i < 5; i++) {
                System.out.printf("all CPUs avg1: %.2f%%%n", running.cpuUtil(ZabbixCpu.AVG1));
                System.out.printf("cpu0 2s:       %.2f%%%n", running.cpuUtil(0, 2));
                Thread.sleep(2000);
            }

            try {
                running.cpuUtil(-5, ZabbixCpu.AVG1);
                System.out.println("ERROR: invalid CPU number was accepted");
            } catch (IllegalStateException e) {
                System.out.println("expected error: " + e.getMessage());
            }
        }

        try {
            cpu.init();
            System.out.println("ERROR: re-init after close was accepted");
        } catch (IllegalStateException e) {
            System.out.println("expected error: " + e.getMessage());
        }
    }
}
