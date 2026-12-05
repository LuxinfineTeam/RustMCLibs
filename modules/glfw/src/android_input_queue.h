//
// Created by maks on 11.04.2026.
//

#ifndef POJAVLAUNCHER_ANDROID_INPUT_QUEUE_H
#define POJAVLAUNCHER_ANDROID_INPUT_QUEUE_H

#include <stdint.h>
#include <stddef.h>
#include <jni.h>
#include <pthread.h>
#include <stdbool.h>

typedef struct {
    int32_t type;
    union {
        struct { int32_t glfw_code, code, state, mods; jchar codepoint; } k;
        struct { int32_t button, state, mods; } m;
        struct { int32_t length, mods; jchar *codepoints; } u;
        struct { double xscroll, yscroll; } s;
    };
} input_event_t;

enum {
    GLFW_ANDROID_EVENT_TYPE_EMPTY = 0,
    GLFW_ANDROID_EVENT_TYPE_MOUSE_BUTTONS = 2,
    GLFW_ANDROID_EVENT_TYPE_KEYBOARD_KEY = 3,
    GLFW_ANDROID_EVENT_TYPE_UNICODE_CHARS = 4,
    GLFW_ANDROID_EVENT_TYPE_MOUSE_SCROLL = 5,
    GLFW_ANDROID_EVENT_TYPE_JOYSTICK_STATE = 6
};

typedef struct {
    size_t count, capacity;
    input_event_t *events;
} queue_t;

typedef struct {
    pthread_mutex_t wait_mutex;
    pthread_cond_t wait_cond;
    queue_t queues[2];
    unsigned char index;
    bool wake_pending;
    bool dispatching;
} queue_top_t;

typedef void (*dequeue_callback_t)(input_event_t*);

bool _input_queue_init(queue_top_t* top);
void _input_queue_destroy(queue_top_t* top);
bool _input_queue_push(queue_top_t* top, const input_event_t* event);
void _input_queue_dequeue(queue_top_t* top, dequeue_callback_t cb);
// Returns true for a queued event or explicit wake, false on timeout.
bool _input_queue_timedwait(queue_top_t* top, dequeue_callback_t cb, struct timespec* timeout);
void _input_queue_wait(queue_top_t* top, dequeue_callback_t cb);
void _input_queue_wait_unlock(queue_top_t* top);


#endif //POJAVLAUNCHER_ANDROID_INPUT_QUEUE_H
