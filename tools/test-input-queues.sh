#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
: "${JAVA_HOME:?Set JAVA_HOME to a Linux JDK (JNI headers)}"
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cd "$root"
"${CC:-cc}" -std=c11 -D_POSIX_C_SOURCE=200809L -DGLFW_INCLUDE_NONE -Wall -Wextra -Werror \
    -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" \
    -Imodules/glfw/include -Imodules/glfw/src -Imodules/lwjgl2/src/native/common/glfw \
    tests/input-queues.c modules/glfw/src/android_input_queue.c -pthread -o "$scratch/input-queues"
timeout 20 "$scratch/input-queues"

"${CC:-cc}" -std=c11 -DGLFW_INCLUDE_NONE -Wall -Wextra -Werror \
    -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" \
    -Imodules/glfw/include -Imodules/lwjgl2/src/native/common/glfw \
    modules/lwjgl2/tests/mouse_event_queue.c -o "$scratch/lwjgl2-mouse-event-queue"
timeout 20 "$scratch/lwjgl2-mouse-event-queue"
