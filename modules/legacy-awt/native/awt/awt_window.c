//
// Created by whbex on 20.08.2026.
//

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <android/window.h>
#include <android/log.h>
#include <time.h>
#include <pthread.h>
#include "awt.h"
#include "../anw.h"

static jclass class_Frame;
static jclass class_Rectangle;
static jmethodID constructor_Rectangle;
static jmethodID method_GetFrames;
static jmethodID method_GetBounds;
static jmethodID method_SetBounds;

jfieldID field_x;
jfieldID field_y;

static _Atomic bool is_rendering = false;
static pthread_mutex_t render_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_t render_thread;
static bool render_thread_created = false;

enum { CANVAS_PIXELS = CANVAS_WIDTH * CANVAS_HEIGHT };

static jclass find_screen_class(JNIEnv *env) {
    jclass screen = (*env)->FindClass(env, "net/java/openjdk/cacio/ctc/CTCScreen");
    if (screen != NULL) return screen;
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    return (*env)->FindClass(env, "com/github/caciocavallosilano/cacio/ctc/CTCScreen");
}

static bool read_cacio_size(JNIEnv *env, size_t *width, size_t *height) {
    // Match FullScreenWindowFactory: JNI does not get dimensions with getCurrentScreenRGB.
    *width = CANVAS_WIDTH;
    *height = CANVAS_HEIGHT;
    jclass system = (*env)->FindClass(env, "java/lang/System");
    if (system == NULL) return false;
    jmethodID get_property = (*env)->GetStaticMethodID(env, system, "getProperty", "(Ljava/lang/String;)Ljava/lang/String;");
    jstring key = get_property != NULL ? (*env)->NewStringUTF(env, "cacio.managed.screensize") : NULL;
    jstring value = key != NULL ? (jstring) (*env)->CallStaticObjectMethod(env, system, get_property, key) : NULL;
    bool valid = key != NULL && !(*env)->ExceptionCheck(env);
    if (valid && value != NULL) {
        const char *size = (*env)->GetStringUTFChars(env, value, NULL);
        valid = size != NULL;
        if (valid) {
            char *separator;
            long parsed_width = strtol(size, &separator, 10);
            char *end;
            long parsed_height = *separator == 'x' ? strtol(separator + 1, &end, 10) : 0;
            valid = parsed_width > 0 && parsed_height > 0 && *end == '\0'
                    && parsed_width <= INT32_MAX / parsed_height;
            if (valid) {
                *width = (size_t) parsed_width;
                *height = (size_t) parsed_height;
            }
            (*env)->ReleaseStringUTFChars(env, value, size);
        }
    }
    if (value != NULL) (*env)->DeleteLocalRef(env, value);
    if (key != NULL) (*env)->DeleteLocalRef(env, key);
    (*env)->DeleteLocalRef(env, system);
    return valid;
}

static bool copy_cacio_screen(JNIEnv *env, jclass screen, jmethodID get_rgb,
                              size_t width, size_t height, jint *pixels) {
    jintArray array = (jintArray) (*env)->CallStaticObjectMethod(env, screen, get_rgb);
    bool ready = !(*env)->ExceptionCheck(env) && array != NULL;
    if (ready) {
        ready = (size_t) (*env)->GetArrayLength(env, array) >= width * height;
        jint *rgb = ready ? (*env)->GetPrimitiveArrayCritical(env, array, NULL) : NULL;
        ready = rgb != NULL;
        if (ready) {
            size_t copy_width = width < CANVAS_WIDTH ? width : CANVAS_WIDTH;
            size_t copy_height = height < CANVAS_HEIGHT ? height : CANVAS_HEIGHT;
            for (size_t y = 0; y < copy_height; y++) {
                memcpy(pixels + y * CANVAS_WIDTH, rgb + y * width, copy_width * sizeof(jint));
            }
            // No JNI calls or potentially blocking window operations while pinned.
            (*env)->ReleasePrimitiveArrayCritical(env, array, rgb, JNI_ABORT);
        }
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (array != NULL) (*env)->DeleteLocalRef(env, array);
    return ready;
}

static void copy_to_window(const ANativeWindow_Buffer *buffer, const jint *pixels,
                           size_t source_width, size_t source_height) {
    if (buffer->bits == NULL || buffer->width <= 0 || buffer->height <= 0
            || buffer->stride < buffer->width || buffer->format != AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM) return;
    size_t stride = (size_t) buffer->stride;
    size_t width = (size_t) buffer->width;
    size_t height = (size_t) buffer->height;
    if (height > SIZE_MAX / sizeof(jint) / stride) return;
    size_t copy_width = width < source_width ? width : source_width;
    size_t copy_height = height < source_height ? height : source_height;
    jint *dst = (jint *) buffer->bits;
    for (size_t y = 0; y < copy_height; y++) {
        jint *row = dst + y * stride;
        memcpy(row, pixels + y * CANVAS_WIDTH, copy_width * sizeof(jint));
        if (width > copy_width) memset(row + copy_width, 0, (width - copy_width) * sizeof(jint));
    }
    for (size_t y = copy_height; y < height; y++) {
        memset(dst + y * stride, 0, width * sizeof(jint));
    }
}

static inline void add_nsec(long nsec, struct timespec *spec) {
    spec->tv_nsec += nsec;
    if(spec->tv_nsec >= 1000000000) {
        spec->tv_nsec -= 1000000000;
        spec->tv_sec += 1;
    }
}

static void* render_loop_thread(void* param) {
    ANativeWindow *window = param;
    JNIEnv *env = NULL;

    pthread_mutex_lock(&vm_wait_mutex);
    while (!isVmConnected && is_rendering) {
        // JNI_OnLoad publishes readiness without taking vm_wait_mutex, so its
        // signal can be missed between the check and wait. Recheck periodically.
        struct timespec deadline;
        if (clock_gettime(CLOCK_REALTIME, &deadline) != 0) break;
        add_nsec(50000000, &deadline);
        pthread_cond_timedwait(&vm_wait_cond, &vm_wait_mutex, &deadline);
    }
    pthread_mutex_unlock(&vm_wait_mutex);
    if (!is_rendering || !isVmConnected) goto exit;

    JavaVM *vm = runtimeVM;
    if (vm == NULL || (*vm)->AttachCurrentThreadAsDaemon(vm, &env, NULL) != JNI_OK) {
        __android_log_print(ANDROID_LOG_ERROR, "AWTRender", "Failed to attach to AWT JVM");
        goto exit;
    }

    jclass screen = find_screen_class(env);
    jmethodID get_rgb = screen != NULL
            ? (*env)->GetStaticMethodID(env, screen, "getCurrentScreenRGB", "()[I")
            : NULL;
    size_t source_width, source_height;
    if (get_rgb == NULL || (*env)->ExceptionCheck(env) || !read_cacio_size(env, &source_width, &source_height)) {
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        __android_log_print(ANDROID_LOG_ERROR, "AWTRender", "Missing or invalid Cacio screen buffer configuration");
        goto detach;
    }

    jint *pixels = malloc(CANVAS_PIXELS * sizeof(*pixels));
    if (pixels == NULL) {
        __android_log_print(ANDROID_LOG_ERROR, "AWTRender", "Failed to allocate AWT screen buffer");
        goto detach;
    }

    size_t copy_width = source_width < CANVAS_WIDTH ? source_width : CANVAS_WIDTH;
    size_t copy_height = source_height < CANVAS_HEIGHT ? source_height : CANVAS_HEIGHT;
    bool lock_failed = false;
    bool connected = false;
    while (is_rendering) {
        struct timespec frame_next;
        if (clock_gettime(CLOCK_MONOTONIC, &frame_next) != 0) break;
        add_nsec(4000000, &frame_next);
        if (copy_cacio_screen(env, screen, get_rgb, source_width, source_height, pixels) && is_rendering) {
            ANativeWindow_Buffer buffer;
            int32_t res = ANativeWindow_lock(window, &buffer, NULL);
            if (res == 0) {
                connected = true;
                lock_failed = false;
                copy_to_window(&buffer, pixels, copy_width, copy_height);
                ANativeWindow_unlockAndPost(window);
            } else if (!lock_failed) {
                lock_failed = true;
                __android_log_print(ANDROID_LOG_ERROR, "AWTRender", "Failed to lock buffer: %"PRIi32, res);
            }
        }
        // Also pace missing frame and failed lock retries.
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &frame_next, NULL);
    }

    free(pixels);
    if (connected) native_window_api_disconnect(window, NATIVE_WINDOW_API_CPU);
    detach:
    if (screen != NULL) (*env)->DeleteLocalRef(env, screen);
    (*vm)->DetachCurrentThread(vm);
    exit:
    ANativeWindow_release(window);
    return NULL;
}

// Called with render_mutex held.
static void render_loop_shutdown() {
    if (!render_thread_created) return;
    pthread_mutex_lock(&vm_wait_mutex);
    is_rendering = false;
    pthread_cond_broadcast(&vm_wait_cond);
    pthread_mutex_unlock(&vm_wait_mutex);
    pthread_join(render_thread, NULL);
    render_thread_created = false;
}

static void update_dims(jint width, jint height) {
    if (width <= 0 || height <= 0) return;
    inputXRatio = CANVAS_WIDTH / (float)width;
    inputYRatio = CANVAS_HEIGHT / (float)height;
}

JNIEXPORT void JNICALL
Java_git_artdeell_mojo_awt_AWTBridge_nativeBeginRendering(JNIEnv *env, jclass clazz, jobject surface,
                                                        jint bridge_width, jint bridge_height) {
    if (surface == NULL) return;
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    if (window == NULL) return;

    pthread_mutex_lock(&render_mutex);
    render_loop_shutdown();
    int32_t res = ANativeWindow_setBuffersGeometry(window, CANVAS_WIDTH, CANVAS_HEIGHT,
                                                 AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM);
    if (res != 0) {
        __android_log_print(ANDROID_LOG_ERROR, "AWTRender", "Failed to set buffer geometry: %"PRIi32, res);
        ANativeWindow_release(window);
    } else {
        update_dims(bridge_width, bridge_height);
        is_rendering = true;
        int thread_error = pthread_create(&render_thread, NULL, render_loop_thread, window);
        if (thread_error == 0) {
            render_thread_created = true;
        } else {
            is_rendering = false;
            __android_log_print(ANDROID_LOG_ERROR, "AWTRender", "Failed to create render thread: %d", thread_error);
            ANativeWindow_release(window);
        }
    }
    pthread_mutex_unlock(&render_mutex);
}

JNIEXPORT void JNICALL
Java_git_artdeell_mojo_awt_AWTBridge_nativeMoveWindow(JNIEnv *env,
                                                                           jclass clazz, jint xoff,
                                                                           jint yoff) {
    if (JNIEnv_InputRuntime == NULL) {
        if (runtimeVM == NULL) {
            return;
        } else {
            (*runtimeVM)->AttachCurrentThreadAsDaemon(runtimeVM, &JNIEnv_InputRuntime, NULL);
        }
    }
    if(field_y == NULL) {
        class_Frame = (*JNIEnv_InputRuntime)->FindClass(JNIEnv_InputRuntime, "java/awt/Frame");
        method_GetFrames = (*JNIEnv_InputRuntime)->GetStaticMethodID(JNIEnv_InputRuntime, class_Frame, "getFrames", "()[Ljava/awt/Frame;");
        method_GetBounds = (*JNIEnv_InputRuntime)->GetMethodID(JNIEnv_InputRuntime, class_Frame, "getBounds", "(Ljava/awt/Rectangle;)Ljava/awt/Rectangle;");
        method_SetBounds = (*JNIEnv_InputRuntime)->GetMethodID(JNIEnv_InputRuntime, class_Frame, "setBounds", "(Ljava/awt/Rectangle;)V");
        class_Rectangle = (*JNIEnv_InputRuntime)->FindClass(JNIEnv_InputRuntime, "java/awt/Rectangle");
        constructor_Rectangle = (*JNIEnv_InputRuntime)->GetMethodID(JNIEnv_InputRuntime, class_Rectangle, "<init>", "()V");
        field_x = (*JNIEnv_InputRuntime)->GetFieldID(JNIEnv_InputRuntime, class_Rectangle, "x", "I");
        field_y = (*JNIEnv_InputRuntime)->GetFieldID(JNIEnv_InputRuntime, class_Rectangle, "y", "I");
    }
    jobject rectangle = (*JNIEnv_InputRuntime)->NewObject(JNIEnv_InputRuntime, class_Rectangle, constructor_Rectangle);
    jobjectArray frames = (*JNIEnv_InputRuntime)->CallStaticObjectMethod(JNIEnv_InputRuntime, class_Frame, method_GetFrames);
    for(jsize i = 0; i < (*JNIEnv_InputRuntime)->GetArrayLength(JNIEnv_InputRuntime, frames); i++) {
        jobject frame = (*JNIEnv_InputRuntime)->GetObjectArrayElement(JNIEnv_InputRuntime, frames, i);
        (*JNIEnv_InputRuntime)->CallObjectMethod(JNIEnv_InputRuntime, frame, method_GetBounds, rectangle);
        (*JNIEnv_InputRuntime)->SetIntField(JNIEnv_InputRuntime, rectangle, field_x, (*JNIEnv_InputRuntime)->GetIntField(JNIEnv_InputRuntime, rectangle, field_x) + xoff);
        (*JNIEnv_InputRuntime)->SetIntField(JNIEnv_InputRuntime, rectangle, field_y, (*JNIEnv_InputRuntime)->GetIntField(JNIEnv_InputRuntime, rectangle, field_y) + yoff);
        (*JNIEnv_InputRuntime)->CallVoidMethod(JNIEnv_InputRuntime, frame, method_SetBounds, rectangle);
        (*JNIEnv_InputRuntime)->DeleteLocalRef(JNIEnv_InputRuntime, frame);
    }
    (*JNIEnv_InputRuntime)->DeleteLocalRef(JNIEnv_InputRuntime, rectangle);
    (*JNIEnv_InputRuntime)->DeleteLocalRef(JNIEnv_InputRuntime, frames);
}

JNIEXPORT void JNICALL
Java_git_artdeell_mojo_awt_AWTBridge_nativeEndRendering(JNIEnv *env, jclass clazz) {
    pthread_mutex_lock(&render_mutex);
    render_loop_shutdown();
    pthread_mutex_unlock(&render_mutex);
}

JNIEXPORT void JNICALL
Java_git_artdeell_mojo_awt_AWTBridge_nativeResize(JNIEnv *env, jclass clazz,
                                                                       jint bridge_width,
                                                                       jint bridge_height) {
    update_dims(bridge_width, bridge_height);
}
