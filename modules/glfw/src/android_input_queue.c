//
// Created by maks on 11.04.2026.
//
#include <errno.h>
#include <stdlib.h>

#include "android_input_queue.h"

bool _input_queue_init(queue_top_t* top) {
    *top = (queue_top_t){0};
    if (pthread_mutex_init(&top->wait_mutex, NULL) != 0) return false;

    pthread_condattr_t attr;
    if (pthread_condattr_init(&attr) != 0) goto fail_mutex;
    int result = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    if (result == 0) result = pthread_cond_init(&top->wait_cond, &attr);
    pthread_condattr_destroy(&attr);
    if (result == 0) return true;

fail_mutex:
    pthread_mutex_destroy(&top->wait_mutex);
    return false;
}

void _input_queue_destroy(queue_top_t* top) {
    for (size_t i = 0; i < 2; ++i) {
        queue_t *queue = &top->queues[i];
        for (size_t j = 0; j < queue->count; ++j) {
            input_event_t *event = &queue->events[j];
            if (event->type == GLFW_ANDROID_EVENT_TYPE_UNICODE_CHARS) free(event->u.codepoints);
        }
        free(queue->events);
    }
    pthread_cond_destroy(&top->wait_cond);
    pthread_mutex_destroy(&top->wait_mutex);
}

void _input_queue_wait_unlock(queue_top_t* top) {
    pthread_mutex_lock(&top->wait_mutex);
    top->wake_pending = true;
    pthread_cond_signal(&top->wait_cond);
    pthread_mutex_unlock(&top->wait_mutex);
}

bool _input_queue_push(queue_top_t* top, const input_event_t* event) {
    pthread_mutex_lock(&top->wait_mutex);
    queue_t *queue = &top->queues[top->index];
    if (queue->count == queue->capacity) {
        const size_t max = SIZE_MAX / sizeof(*queue->events);
        const size_t cap = !queue->capacity ? 128 :
            queue->capacity <= max / 2 ? queue->capacity * 2 : max;
        input_event_t *events = cap == queue->capacity ? NULL :
            realloc(queue->events, cap * sizeof(*events));
        if (!events) {
            pthread_mutex_unlock(&top->wait_mutex);
            return false;
        }
        queue->events = events;
        queue->capacity = cap;
    }
    // Publish a fully initialized event before the consumer can swap queues.
    queue->events[queue->count++] = *event;
    pthread_cond_signal(&top->wait_cond);
    pthread_mutex_unlock(&top->wait_mutex);
    return true;
}

static bool drain(queue_top_t *top, dequeue_callback_t cb, bool wait, const struct timespec *timeout) {
    pthread_mutex_lock(&top->wait_mutex);
    if (top->dispatching) {
        pthread_mutex_unlock(&top->wait_mutex);
        return false;
    }
    while (wait && !top->wake_pending && !top->queues[top->index].count) {
        int result = timeout ? pthread_cond_timedwait(&top->wait_cond, &top->wait_mutex, timeout)
                             : pthread_cond_wait(&top->wait_cond, &top->wait_mutex);
        if (result != 0) break;
    }
    queue_t *snapshot = &top->queues[top->index];
    const bool ready = top->wake_pending || snapshot->count != 0;
    top->wake_pending = false;
    top->index ^= 1;
    top->dispatching = true;
    pthread_mutex_unlock(&top->wait_mutex);

    // Never call game callbacks with the producer lock held.
    for (size_t i = 0; i < snapshot->count; ++i) cb(&snapshot->events[i]);

    pthread_mutex_lock(&top->wait_mutex);
    snapshot->count = 0;
    top->dispatching = false;
    pthread_mutex_unlock(&top->wait_mutex);
    return ready;
}

void _input_queue_dequeue(queue_top_t* top, dequeue_callback_t cb) {
    drain(top, cb, false, NULL);
}

bool _input_queue_timedwait(queue_top_t* top, dequeue_callback_t cb, struct timespec* timeout) {
    return drain(top, cb, true, timeout);
}

void _input_queue_wait(queue_top_t* top, dequeue_callback_t cb) {
    drain(top, cb, true, NULL);
}
