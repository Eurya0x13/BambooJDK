#include <jni.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

JNIEXPORT jboolean JNICALL Java_AndroidCheck_hasHeapTag(JNIEnv *env, jclass cls) {
    void *p = malloc(64);
    jboolean tagged = ((uintptr_t)p >> 56) != 0;
    free(p);
    return tagged;
}

/* On the supported Linux HotSpot ports System.nanoTime uses CLOCK_MONOTONIC. */
JNIEXPORT jlong JNICALL Java_AndroidCheck_monotonicNanos(JNIEnv *env, jclass cls) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return -1;
    return (jlong)value.tv_sec * 1000000000 + value.tv_nsec;
}
