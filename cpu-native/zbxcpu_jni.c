/*
** zbxcpu_jni.c - JNI binding for zbxcpu.dll.
**
** Class name: com.zabbix.cpu.ZabbixCpu
*/

#include <jni.h>

#include "zbxcpu.h"

#define ZBX_JNI_UNUSED(x)	((void)(x))

static void	zbxcpu_throw(JNIEnv *env, const char *message)
{
	jclass	cls;

	if (NULL == (cls = (*env)->FindClass(env, "java/lang/IllegalStateException")))
		return;

	(*env)->ThrowNew(env, cls, (NULL != message ? message : "zbxcpu error"));
}

JNIEXPORT void JNICALL Java_com_zabbix_cpu_ZabbixCpu_nativeInit(JNIEnv *env, jclass cls)
{
	char	*error = NULL;

	ZBX_JNI_UNUSED(cls);

	if (0 != zbxcpu_init(&error))
	{
		zbxcpu_throw(env, error);
		zbxcpu_free_error(error);
	}
}

JNIEXPORT jint JNICALL Java_com_zabbix_cpu_ZabbixCpu_nativeCpuNum(JNIEnv *env, jclass cls)
{
	ZBX_JNI_UNUSED(env);
	ZBX_JNI_UNUSED(cls);

	return (jint)zbxcpu_cpu_num();
}

JNIEXPORT jdouble JNICALL Java_com_zabbix_cpu_ZabbixCpu_nativeCpuUtil(JNIEnv *env, jclass cls,
		jint cpu_num, jint interval_sec)
{
	double	value = 0;
	char	*error = NULL;

	ZBX_JNI_UNUSED(cls);

	if (0 != zbxcpu_util((int)cpu_num, (int)interval_sec, &value, &error))
	{
		zbxcpu_throw(env, error);
		zbxcpu_free_error(error);
		return 0;
	}

	return (jdouble)value;
}

JNIEXPORT void JNICALL Java_com_zabbix_cpu_ZabbixCpu_nativeShutdown(JNIEnv *env, jclass cls)
{
	ZBX_JNI_UNUSED(env);
	ZBX_JNI_UNUSED(cls);

	zbxcpu_shutdown();
}
