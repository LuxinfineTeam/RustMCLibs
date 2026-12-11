#ifndef LWJGL2_INPUT_EVENT_QUEUE_H
#define LWJGL2_INPUT_EVENT_QUEUE_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Owner: the thread polling GLFW and reading input, under Display's lock. */
typedef struct {
    unsigned char *events;
    size_t capacity;
    size_t head;
    size_t count;
} InputEventQueue;

static inline bool inputQueueReserve(InputEventQueue *queue, size_t additional, size_t eventSize) {
    const size_t max = SIZE_MAX / eventSize;
    if (additional > max - queue->count) return false;
    const size_t needed = queue->count + additional;
    if (needed <= queue->capacity) return true;
    size_t capacity = queue->capacity ? queue->capacity : 64;
    while (capacity < needed) capacity = capacity > max / 2 ? max : capacity * 2;

    unsigned char *events = malloc(capacity * eventSize);
    if (!events) return false;
    if (queue->count) {
        size_t first = queue->capacity - queue->head;
        if (first > queue->count) first = queue->count;
        memcpy(events, queue->events + queue->head * eventSize, first * eventSize);
        memcpy(events + first * eventSize, queue->events, (queue->count - first) * eventSize);
    }
    free(queue->events);
    queue->events = events;
    queue->head = 0;
    queue->capacity = capacity;
    return true;
}

/* Caller reserves the whole batch before enqueuing any of it. */
static inline void inputQueuePush(InputEventQueue *queue, const void *event, size_t eventSize) {
    size_t tail = queue->head + queue->count;
    if (tail >= queue->capacity) tail -= queue->capacity;
    memcpy(queue->events + tail * eventSize, event, eventSize);
    ++queue->count;
}

static inline size_t inputQueueRead(InputEventQueue *queue, void *target, size_t capacity, size_t eventSize) {
    const size_t count = queue->count < capacity ? queue->count : capacity;
    if (!count) return 0;
    size_t first = queue->capacity - queue->head;
    if (first > count) first = count;
    memcpy(target, queue->events + queue->head * eventSize, first * eventSize);
    memcpy((unsigned char *)target + first * eventSize, queue->events, (count - first) * eventSize);
    queue->head = (queue->head + count) % queue->capacity;
    queue->count -= count;
    if (!queue->count) queue->head = 0;
    return count;
}

static inline void inputQueueReset(InputEventQueue *queue) {
    free(queue->events);
    *queue = (InputEventQueue){0};
}

#endif /* LWJGL2_INPUT_EVENT_QUEUE_H */
