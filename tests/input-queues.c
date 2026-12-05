#include <assert.h>
#include <jni.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <GLFW/glfw3.h>
#include "lwjgl_event.h"
#include "key_event_queue.h"
#include "android_input_queue.h"

enum { BURST = 8192, CONCURRENT = 100000 };

static KeyEvent make_key(int i) {
    return (KeyEvent){.key = i, .state = i % 2, .character = 0x410 + i % 32, .nanos = i + 123};
}

static void expect_key(KeyEvent e, int i) {
    KeyEvent expected = make_key(i);
    assert(e.key == expected.key && e.state == expected.state &&
           e.character == expected.character && e.nanos == expected.nanos && e.repeat == 0);
}

static void test_lwjgl(void) {
    KeyEventQueue q = {0};
    KeyEvent buffer[50];
    assert(sizeof(KeyEvent) == 18);
    assert(keyQueueReserve(&q, 64));
    for (int i = 0; i < 64; ++i) keyQueuePush(&q, make_key(i));
    assert(keyQueueRead(&q, buffer, 37) == 37);
    for (int i = 0; i < 37; ++i) expect_key(buffer[i], i);
    // First force a wrap, then grow while the live events straddle the ring end.
    for (int i = 64; i < BURST; ++i) {
        assert(keyQueueReserve(&q, 1));
        keyQueuePush(&q, make_key(i));
    }
    assert(keyQueueRead(&q, buffer, 0) == 0 && q.count == BURST - 37);
    for (int i = 37; i < BURST;) {
        size_t count = keyQueueRead(&q, buffer, 50);
        assert(count > 0 && count <= 50);
        for (size_t j = 0; j < count; ++j) expect_key(buffer[j], i++);
    }
    assert(keyQueueRead(&q, buffer, 50) == 0);
    keyQueueReset(&q);
    assert(q.events == NULL && q.capacity == 0);
}

static queue_top_t queue;
static int next;
static atomic_bool done;

static void receive(input_event_t *event) {
    assert(event->type == GLFW_ANDROID_EVENT_TYPE_KEYBOARD_KEY);
    assert(event->k.code == next);
    assert(event->k.state == next % 2);
    ++next;
    // A reentrant poll must not corrupt the detached batch.
    if (next == 1) _input_queue_dequeue(&queue, receive);
}

static void send(int i) {
    input_event_t e = {.type = GLFW_ANDROID_EVENT_TYPE_KEYBOARD_KEY, .k.code = i, .k.state = i % 2};
    assert(_input_queue_push(&queue, &e));
}

static void *producer(void *arg) {
    (void)arg;
    for (int i = BURST; i < BURST + CONCURRENT; ++i) send(i);
    atomic_store(&done, true);
    return NULL;
}

static void test_glfw(void) {
    assert(_input_queue_init(&queue));
    for (int i = 0; i < BURST; ++i) send(i);
    _input_queue_dequeue(&queue, receive);
    assert(next == BURST);

    pthread_t thread;
    assert(pthread_create(&thread, NULL, producer, NULL) == 0);
    while (!atomic_load(&done)) _input_queue_dequeue(&queue, receive);
    assert(pthread_join(thread, NULL) == 0);
    _input_queue_dequeue(&queue, receive);
    assert(next == BURST + CONCURRENT);

    // A heartbeat expiry isn't a real event, but a queued event and
    // an explicit wake must still end the next public GLFW wait.
    struct timespec deadline;
    assert(clock_gettime(CLOCK_MONOTONIC, &deadline) == 0);
    assert(!_input_queue_timedwait(&queue, receive, &deadline));
    _input_queue_wait_unlock(&queue);
    assert(_input_queue_timedwait(&queue, receive, &deadline));
    assert(!_input_queue_timedwait(&queue, receive, &deadline));
    send(BURST + CONCURRENT);
    assert(_input_queue_timedwait(&queue, receive, &deadline));
    assert(next == BURST + CONCURRENT + 1);

    // Destroy releases queued Unicode payloads, including unconsumed ones.
    input_event_t unicode = {.type = GLFW_ANDROID_EVENT_TYPE_UNICODE_CHARS,
                             .u.length = 1, .u.codepoints = malloc(sizeof(jchar))};
    assert(unicode.u.codepoints && _input_queue_push(&queue, &unicode));
    _input_queue_destroy(&queue);
}

int main(void) {
    test_lwjgl();
    test_glfw();
    puts("PASS: LWJGL 2 wrap/grow/short reads; GLFW bursts/concurrent FIFO/wake versus timeout");
    return 0;
}
