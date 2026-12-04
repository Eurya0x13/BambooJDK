// SPDX-License-Identifier: GPL-2.0-only WITH Classpath-exception-2.0
#include <android/multinetwork.h>
#include <errno.h>
#include <jni.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static void throw_error(JNIEnv *env, const char *class_name, const char *message) {
    jclass cls = (*env)->FindClass(env, class_name);
    if (cls != NULL) (*env)->ThrowNew(env, cls, message);
}

JNIEXPORT jint JNICALL Java_sun_net_dns_AndroidDns_00024Native_send
  (JNIEnv *env, jclass cls, jbyteArray packet) {
    jsize size = (*env)->GetArrayLength(env, packet);
    jbyte *data = (*env)->GetByteArrayElements(env, packet, NULL);
    if (data == NULL) return -1;
    int fd = android_res_nsend(NETWORK_UNSPECIFIED, (const uint8_t *)data, size, 0);
    (*env)->ReleaseByteArrayElements(env, packet, data, JNI_ABORT);
    if (fd < 0) throw_error(env, "java/io/IOException", strerror(-fd));
    return fd;
}

JNIEXPORT jboolean JNICALL Java_sun_net_dns_AndroidDns_00024Native_ready
  (JNIEnv *env, jclass cls, jint fd, jint milliseconds) {
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    int n = poll(&pfd, 1, milliseconds);
    if (n < 0 && errno != EINTR) throw_error(env, "java/io/IOException", strerror(errno));
    return n > 0;
}

JNIEXPORT jbyteArray JNICALL Java_sun_net_dns_AndroidDns_00024Native_answer
  (JNIEnv *env, jclass cls, jint fd) {
    uint8_t *buf = malloc(UINT16_MAX);
    if (buf == NULL) {
        android_res_cancel(fd);
        throw_error(env, "java/lang/OutOfMemoryError", "Android DNS answer");
        return NULL;
    }
    int rcode;
    int size = android_res_nresult(fd, &rcode, buf, UINT16_MAX);
    jbyteArray result = NULL;
    if (size < 0) {
        throw_error(env, "java/io/IOException", strerror(-size));
    } else {
        // The complete wire response includes the DNS rcode (including NXDOMAIN).
        result = (*env)->NewByteArray(env, size);
        if (result != NULL) (*env)->SetByteArrayRegion(env, result, 0, size, (const jbyte *)buf);
    }
    free(buf);
    return result;
}

JNIEXPORT void JNICALL Java_sun_net_dns_AndroidDns_00024Native_cancel
  (JNIEnv *env, jclass cls, jint fd) {
    android_res_cancel(fd);
}
