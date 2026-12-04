# legacy-awt

AWT/Java2D для Java 8 на Android. Старый Forge (проверенные профили
Minecraft 1.2.5 и 1.5.2) создаёт AWT-окно при запуске, даже если сама
игра рисует через LWJGL 2.

- `java/`: исходники Caciocavallo, только `cacio-shared` и `cacio-androidnw`.
  Ревизия и лицензии указаны в [UPSTREAM.md](../../UPSTREAM.md) и
  [java/LICENSE](java/LICENSE).
- `native/`: JNI-мост Mojo и замена `libawt_xawt.so`. Исходные лицензии:
  [LGPL-3.0](native/LICENSE) и [GPL-3.0](native/GPL-3).
- `bridge/`: точка подключения Android-хоста, независимая от Activity Mojo.
  Имя пакета сохранено для совместимости с JNI. Хост сам решает, как
  обрабатывать событие окна, буфер обмена и ссылки. Для буфера обмена
  ответ передаётся через `nativeClipboardReceived`.

## Сборка из корня RustMCLibs

Нужны JDK 8, Android SDK/NDK, CMake и Ninja. Сборка не скачивает JAR и SO:

```bash
export JAVA_HOME="/путь/к/jdk8"
export ANDROID_NDK_HOME="$HOME/Android/Sdk/ndk/30.0.16248370"
export ANDROID_JAR="$HOME/Android/Sdk/platforms/android-35/android.jar"
tools/build-legacy-awt.sh
```

В `build/legacy-awt-release/java/` появятся три JAR; в
`build/legacy-awt-release/native/{x86_64,arm64-v8a}/` появятся
`libmojoawt.so` и `libawt_xawt.so`. Из корневого CMake нативные цели
доступны с `-DRUSTMC_BUILD_LEGACY_AWT=ON`; обычная сборка их не включает.

## Интеграция с RustMCLauncher

`downloadJava 8` подменяет `libawt_xawt.so` и добавляет JAR и `libmojoawt.so`
в `lib/legacy-awt/` Android-рантайма. Пустая линковочная
`libawt_headless.so` не упаковывается: AWT нужен настоящий файл Android
OpenJDK 8. Десктопные рантаймы не затрагиваются.

В игровом процессе без Android-хоста буфер обмена AWT локален. Помощник
`LegacyGame` после возврата из `main()` дожидается старого игрового потока
и согласует размер виртуального Canvas с начальным размером поверхности.
