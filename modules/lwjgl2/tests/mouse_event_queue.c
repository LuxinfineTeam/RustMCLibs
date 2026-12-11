#include <assert.h>
#include <jni.h>
#include <GLFW/glfw3.h>
#include "lwjgl_event.h"
#include "input_event_queue.h"

enum { JAVA_CAPACITY = 50, EVENTS = 350 };

static MouseEvent makeEvent(int id) {
    return (MouseEvent){
        .button = id % 3 == 0 ? 1 : -1,
        .state = id % 3 == 0 && id % 2,
        .x = id, .y = -id, .dwheel = id % 3 == 1 ? -1 : 0,
        .nanos = id * 1000
    };
}

static void addEvents(InputEventQueue *queue, int start, int end) {
    for (int id = start; id < end; ++id) {
        MouseEvent event = makeEvent(id);
        assert(inputQueueReserve(queue, 1, sizeof(event)));
        inputQueuePush(queue, &event, sizeof(event));
    }
}

int main(void) {
    InputEventQueue queue = {0};
    MouseEvent javaBuffer[JAVA_CAPACITY];
    _Static_assert(sizeof(MouseEvent) == 22, "LWJGL 2 Mouse.EVENT_SIZE");

    addEvents(&queue, 0, 64);
    assert(inputQueueRead(&queue, javaBuffer, JAVA_CAPACITY, sizeof(MouseEvent)) == JAVA_CAPACITY);
    assert(inputQueueRead(&queue, javaBuffer + JAVA_CAPACITY, 0, sizeof(MouseEvent)) == 0);
    // Keep 37 unread records in the Java buffer, then enqueue a burst that wraps and grows native storage.
    int first = 13;
    size_t unread = JAVA_CAPACITY - first;
    addEvents(&queue, 64, EVENTS);

    while (first < EVENTS) {
        memmove(javaBuffer, javaBuffer + JAVA_CAPACITY - unread, unread * sizeof(MouseEvent));
        const size_t count = unread + inputQueueRead(
            &queue, javaBuffer + unread, JAVA_CAPACITY - unread, sizeof(MouseEvent));
        assert(count > 0 && count <= JAVA_CAPACITY);
        for (size_t j = 0; j < count; ++j) {
            MouseEvent expected = makeEvent(first++);
            assert(memcmp(&javaBuffer[j], &expected, sizeof(expected)) == 0);
        }
        unread = 0;
    }
    assert(queue.count == 0);
    inputQueueReset(&queue);
    assert(!queue.events && !queue.capacity);
}
