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
| `modules/angle` | [ANGLE, GLES поверх Vulkan](modules/angle/README.md) | Отдельная GN-сборка для обеих ABI |
| `modules/compat` | [GL4ES, OpenAL, FreeType](modules/compat/README.md) | Пока бинарники из известного APK для локального теста |

Ориентиры и лицензии см. в [UPSTREAM.md](UPSTREAM.md).

## Открыть в CLion

Открой папку с этим README. Нативное ядро собирается пресетами
`android-x86_64` (эмулятор) и `android-arm64` (телефон).
В пресетах нужен путь `ANDROID_NDK_HOME` к NDK; его можно задать
в окружении или в локальном `CMakeUserPresets.json`. Для этого ПК
созданы пресеты `local-x86_64` и `local-arm64` с уже установленным NDK.
Корневой CMake без Java собирает GLFW и MojoExec; Java/JNI LWJGL 2 собираются
следующей командой.

## Сборка и GitHub Release одной командой

В терминале CLion из корня проекта:

```bash
./tools/github-release.sh v0.1.0 --dry-run  # собрать и проверить локально
./tools/github-release.sh v0.1.0            # собрать и опубликовать на GitHub
```

Для первого запуска нужно указать пути в локальном `release.local.env`. Можно также задать их через окружение:
```bash
JAVA_HOME="/path/to/jdk8"
ANDROID_NDK_HOME="$HOME/Android/Sdk/ndk/30.0.16248370"
ANDROID_JAR="$HOME/Android/Sdk/platforms/android-35/android.jar"
RUSTMCLIBS_ANGLE_SOURCE="$HOME/.local/share/RustMCLibs/angle-work/angle"
RUSTMCLIBS_INPUTS="/path/to/prepared-runtime"
RUSTMC_BUILD_JOBS=2
```

Нужны CMake, Ninja, Ant (либо путь к нему в `ANT`), Python 3.11+ и `zip`.
[ANGLE синхронизируется один раз](modules/angle/README.md). Подробный вывод сборки хранится в `build/release-logs/`.
В `RUSTMCLIBS_INPUTS` ожидаются готовые `apk/lib/<ABI>/`, `java/`, `lwjgl3/`,
`shader-tools/<ABI>/` и, при наличии, `notices/`.
GL4ES и LTW релизный скрипт собирает из исходников для обеих Android ABI. Наши правки уже в исходниках модулей; патчи при сборке не накатываются.
Готовые `libgl4es_114.so` и `libltw.so` во входном наборе не нужны.
[Рецепт и закреплённая ревизия LTW](modules/ltw/README.md).

## Локальная сборка

Linux, CMake, Ninja, Android NDK, JDK 8, Ant и zip:

```bash
export ANDROID_NDK_HOME="$HOME/Android/Sdk/ndk/30.0.16248370"

sdk use java 8.0.502.fx-zulu 
tools/build-legacy.sh
```

JAR и библиотеки для обеих ABI появятся в `build/legacy-release/`.
Для обычной установки достаточно `ant` в PATH.

Собрать локальный релиз с нативами APK, Java и LWJGL обоих поколений:

```bash
python3 tools/package-release.py local-modern \
    --apk-libs /path/to/compat-libs \
    --java /path/to/server/java \
    --lwjgl3 /path/to/android-lwjgl3
```

- `--apk-libs`: подкаталоги `x86_64/` и `arm64-v8a/` с GL4ES, LTW, OpenAL и
  FreeType; можно добавить пару `libEGL_angle.so` и `libGLESv2_angle.so` для
  обеих ABI. Лучше передать отдельный результат [сборки ANGLE](modules/angle/README.md)
  через `--angle build/angle-release`. GLFW и JNI-мост берутся из
  `build/legacy-release/`.
- `--java`: готовые `java-N/android-{arm64,x86_64}.zip`; для Java 8 нужен
  комплект с AWT. Десктопные JRE сюда не входят.
- `--lwjgl3`: `<версия>/` (например, `3.3.3/`) с Java JAR, Android native JAR
  обеих ABI и `hashes.sha1`. При сборке из исходников этот набор готовит
  `modules/lwjgl3/ci_prepare_jars.bash`. Рецепту нативной сборки нужен
  `RUSTMCLIBS_GCC_ARCHIVES` с локальными GCC-архивами
  `gcc-13-<abi>-21.tar.xz` (`arm64`, `arm`, `x86`, `x86_64`);
  он больше не скачивает тулчейн. Не смешивай Java JAR и SO разных сборок.

Результат: `dist/<имя>/` с общим SHA-256-манифестом. Скрипт ничего не
скачивает и не публикует. Для APK RustMCLauncher задай
`RUSTMC_ANDROID_RUNTIME="$PWD/dist/local-modern"`; для серверных плагинов
задай `android_runtime` на ту же папку или на HTTPS-копию релиза.

### SDL3 для Minecraft 26.3+

```bash
export ANDROID_NDK_HOME="$HOME/Android/Sdk/ndk/30.0.16248370"
tools/build-sdl.sh
python3 tools/package-release.py local-sdl26 \
  --apk-libs /path/to/compat-libs --java /path/to/server/java \
  --lwjgl3 /path/to/android-lwjgl3 --sdl build/sdl-release \
  --shader-tools /path/to/shader-tools
```

Команда собирает `libSDL3.so` для x86_64 и ARM64 и добавляет соответствующие
JNI-классы из того же снимка. Сборка APK и подготовка Android-профилей должны
использовать один релиз. SDL3 включается в APK, но игровые JAR LWJGL 3
по-прежнему поставляет сервер. GLFW остаётся для игр без `lwjgl-sdl`.

Для 26.3 укажи `--shader-tools` с `libshaderc.so` и
`libspirv-cross-c-shared.so` в папках `x86_64/` и `arm64-v8a/`. Это
нативы игрового профиля, а не содержимое APK.

### JNI LWJGL для кастомных профилей на GLFW/OpenGL

Если в исходном теге LWJGL уже есть сгенерированный C, можно собрать
`liblwjgl.so`, OpenGL, STB и TinyFD без GCC-тулчейна:

```bash
tools/build-lwjgl3-ndk.sh /path/to/lwjgl3-3.4.0 /path/to/libffi-3.5.2 build/lwjgl-3.4.0-android
```

Нужны `ANDROID_NDK_HOME`, `JAVA_HOME` и хостовый `make`. Рецепт не скачивает
исходники и готовые нативы. Используйте JAR от того же тега; io_uring в этой
Android-сборке не включён. GLFW/MojoExec собираются корневым CMake, а
GL4ES/OpenAL/FreeType — через [отдельный рецепт](modules/compat/README.md).
