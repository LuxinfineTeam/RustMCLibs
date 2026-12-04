# RustMCLibs

Локальный монорепозиторий Android-библиотек для RustMCLauncher. Исходники
импортированы снимками с сохранением авторства и лицензий, а не переписаны
с нуля. Сборка лаунчера, модлоудеры, Authlib и `unpack200` сюда не входят.

| Модуль | Что внутри | Состояние |
| --- | --- | --- |
| `modules/glfw` | Android GLFW, C | NDK/CMake, обе ABI |
| `modules/mojoexec` | Android/JNI/EGL-мост, C | NDK/CMake, обе ABI |
| `modules/lwjgl2` | LWJGL 2, Java и C | Ant + JDK 8 для Java/JNI, затем NDK |
| `modules/lwjgl3` | Рецепт и Android-патчи к LWJGL 3 | Отдельный upstream-сборщик, не корневой CMake |
| `modules/java8`, `modules/java17-25` | Рецепты и патчи для сборки OpenJDK | Исходники JVM отдельно, новые JRE здесь не собирались |
| `modules/compat` | [GL4ES, OpenAL, FreeType](modules/compat/README.md) | Пока бинарники из известного APK для локального теста |

Ориентиры и лицензии см. в [UPSTREAM.md](UPSTREAM.md). Фикса клавиатуры нет.
Существующий RustMCLauncher с этим репозиторием пока не связан.

## Открыть в CLion

Открой папку с этим README. Нативное ядро собирается пресетами
`android-x86_64` (эмулятор) и `android-arm64` (телефон).
В пресетах нужен путь `ANDROID_NDK_HOME` к NDK; его можно задать
в окружении или в локальном `CMakeUserPresets.json`. Для этого ПК
созданы пресеты `local-x86_64` и `local-arm64` с уже установленным NDK.
Корневой CMake без Java собирает GLFW и MojoExec; Java/JNI LWJGL 2 собираются
следующей командой.

## Локальная сборка

Linux, CMake, Ninja, Android NDK, JDK 8, Ant и zip:

```bash
export ANDROID_NDK_HOME="$HOME/Android/Sdk/ndk/30.0.16248370"
export JAVA_HOME="/путь/к/jdk8"
tools/build-legacy.sh
```

JAR и библиотеки для обеих ABI появятся в `build/legacy-release/`.
В тесте на этом ПК использован Ant 1.10.13 из локального кеша через
`ANT=build/ant-wrapper` (для обычной установки достаточно `ant` в PATH).
Этот комплект собран из исходников, но ещё не прогнан в игре.

Собрать локальный релиз с остальными библиотеками и манифестом:

```bash
python3 tools/package-release.py local-1 \
    --mojo-apk ../путь/к/MojoLauncher-justicia-h1.apk \
    --java /путь/к/серверной/java
```

`--java` необязателен. Он добавляет подготовленные `java-N/android-{arm64,x86_64}.zip`,
а `--lwjgl3` может добавить собранные отдельно каталоги `v<версия>-r<ревизия>`
с native JAR и `hashes.sha1`. Ни один из этих флагов не скачивает и не публикует файлы.
Результат находится в `dist/<версия>/`.

Когда подключим лаунчер, он сможет брать **latest**. Идея не в том, чтобы
закрепить релиз навсегда: один раз выбираем актуальный релиз и читаем его
`manifest.json`, затем скачиваем файлы именно из него. Так JAR и нативы
не разъедутся, даже если во время загрузки выйдет обновление.
