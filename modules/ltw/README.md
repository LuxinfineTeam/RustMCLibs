# LTW для Android

Закреплённая ревизия [MojoLauncher/LTW](https://github.com/MojoLauncher/LTW) в `REVISION`
содержит исправления очистки текстуры, загрузки 3D-текстур и конвертации форматов
при нечётных размерах (Angelica / GT:NH). Исходники со встроенным GLSL-оптимизатором
не копируются в RustMCLibs. Локальный `unpack-alignment.patch` разделяет
выравнивание при загрузке текстур и чтении пикселей. `instanced-basevertex.patch`
выбирает для instanced base vertex фактически доступную точку входа GLES. Сборка не использует
Gradle, APK или готовые нативы.

Из корня RustMCLibs на Linux:

```bash
ANDROID_NDK_HOME=/path/to/android-ndk tools/build-ltw.sh
```

При первом запуске рецепт скачивает только закреплённый исходный коммит в
`build/ltw-work/source`. Готовый чистый checkout можно передать первым аргументом.

Сборка проверена с NDK 30.0.16248370. По умолчанию результат лежит в
`build/ltw-release`: `x86_64/libltw.so`, `arm64-v8a/libltw.so` и `notices/`
с лицензией LGPL-3.0, точным коммитом и локальным патчем.
Передай эту папку в `tools/package-release.py --ltw build/ltw-release`.
Для переопределения расположения CMake-кэша задай `RUSTMC_LTW_BUILD_DIR`.
Параллельность задаётся через `RUSTMC_BUILD_JOBS` (по умолчанию 2).
