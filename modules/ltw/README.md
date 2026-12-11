# LTW для Android

Полный снимок [MojoLauncher/LTW](https://github.com/MojoLauncher/LTW) находится в
`source/`. Коммит отмечен в `REVISION`, включая исходники GLSL-оптимизатора.
Gradle wrapper JAR не нужен и не включён. Наши изменения уже внесены в
`source/ltw/src/main/tinywrapper/`: выравнивание unpack и pack, instanced base vertex
и освобождение ресурсов контекста. Отдельных файлов патчей нет.
В релиз записываются исходная ревизия и SHA-256 фактического дерева исходников.

```bash
ANDROID_NDK_HOME=/path/to/android-ndk tools/build-ltw.sh [output-dir]
```

По умолчанию результат лежит в `build/ltw-release`. Сборка не скачивает
исходники и не зависит от Gradle, APK или готовых нативов.
