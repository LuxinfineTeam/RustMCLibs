#ifndef LWJGL2_KEY_EVENT_QUEUE_H
#define LWJGL2_KEY_EVENT_QUEUE_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Owner: the thread polling GLFW and reading Keyboard, under Display's lock. */
typedef struct {
    KeyEvent *events;
    size_t capacity;
    size_t head;
    size_t count;
} KeyEventQueue;

static inline bool keyQueueReserve(KeyEventQueue *queue, size_t additional) {
    const size_t max = SIZE_MAX / sizeof(KeyEvent);
    if (additional > max - queue->count) return false;
    const size_t needed = queue->count + additional;
    if (needed <= queue->capacity) return true;
    size_t capacity = queue->capacity ? queue->capacity : 64;
    while (capacity < needed) capacity = capacity > max / 2 ? max : capacity * 2;

    KeyEvent *events = malloc(capacity * sizeof(KeyEvent));
    if (!events) return false;
    if (queue->count) {
        size_t first = queue->capacity - queue->head;
        if (first > queue->count) first = queue->count;
        memcpy(events, queue->events + queue->head, first * sizeof(KeyEvent));
        memcpy(events + first, queue->events, (queue->count - first) * sizeof(KeyEvent));
    }
    free(queue->events);
    queue->events = events;
    queue->head = 0;
    queue->capacity = capacity;
    return true;
}

/* Caller reserves the whole batch before enqueuing any of it. */
static inline void keyQueuePush(KeyEventQueue *queue, KeyEvent event) {
    size_t tail = queue->head + queue->count;
    if (tail >= queue->capacity) tail -= queue->capacity;
    queue->events[tail] = event;
    ++queue->count;
}

static inline size_t keyQueueRead(KeyEventQueue *queue, void *target, size_t capacity) {
    const size_t count = queue->count < capacity ? queue->count : capacity;
    if (!count) return 0;
    size_t first = queue->capacity - queue->head;
    if (first > count) first = count;
    memcpy(target, queue->events + queue->head, first * sizeof(KeyEvent));
    memcpy((unsigned char *)target + first * sizeof(KeyEvent), queue->events, (count - first) * sizeof(KeyEvent));
    queue->head = (queue->head + count) % queue->capacity;
    queue->count -= count;
    if (!queue->count) queue->head = 0;
    return count;
}

static inline void keyQueueReset(KeyEventQueue *queue) {
    free(queue->events);
    *queue = (KeyEventQueue){0};
}

#endif /* LWJGL2_KEY_EVENT_QUEUE_H */
