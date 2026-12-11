#ifndef LWJGL2_KEY_EVENT_QUEUE_H
#define LWJGL2_KEY_EVENT_QUEUE_H

#include "input_event_queue.h"

typedef InputEventQueue KeyEventQueue;

static inline bool keyQueueReserve(KeyEventQueue *queue, size_t additional) {
    return inputQueueReserve(queue, additional, sizeof(KeyEvent));
}

static inline void keyQueuePush(KeyEventQueue *queue, KeyEvent event) {
    inputQueuePush(queue, &event, sizeof(KeyEvent));
}

static inline size_t keyQueueRead(KeyEventQueue *queue, void *target, size_t capacity) {
    return inputQueueRead(queue, target, capacity, sizeof(KeyEvent));
}

static inline void keyQueueReset(KeyEventQueue *queue) {
    inputQueueReset(queue);
}

#endif /* LWJGL2_KEY_EVENT_QUEUE_H */
