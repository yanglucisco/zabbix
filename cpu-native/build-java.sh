#!/usr/bin/env bash
#
# Compiles the Java wrapper and runs CpuSmokeTest against the built DLL.
#
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
JAVA_HOME="${JAVA_HOME:-E:/java/jdk-17.0.0.1}"
DLL="${1:-$ROOT/cpu-native/build/zbxcpu.dll}"
CLASSES="$ROOT/cpu-native/build/classes"

mkdir -p "$CLASSES"
"$JAVA_HOME/bin/javac" -d "$CLASSES" "$ROOT"/cpu-native/java/com/zabbix/cpu/*.java
"$JAVA_HOME/bin/java" -Dzbxcpu.path="$DLL" -cp "$CLASSES" com.zabbix.cpu.CpuSmokeTest
