# Происхождение компонентов

| Модуль | Снимок | Примечание |
| --- | --- | --- |
| glfw | [MojoLauncher/glfw @ 7900e19f](https://github.com/MojoLauncher/glfw/tree/7900e19fd2dbcad5abb4affc3b9d56c27e164c59) | [zlib](modules/glfw/LICENSE.md) |
| mojoexec | [MojoLauncher/mojoexec @ 8e363dde](https://github.com/MojoLauncher/mojoexec/tree/8e363ddeea5b8b190a46f63e71ec97bf41ca36c4) | [MIT](modules/mojoexec/LICENSE) |
| lwjgl2 | [MojoLauncher/lwjgl2-glfw @ vv8m](https://github.com/MojoLauncher/lwjgl2-glfw/releases/tag/vv8m) | [BSD](modules/lwjgl2/doc/LICENSE); интеграция CMake использует локальный GLFW вместо prebuilt GLFW |
| lwjgl3 | [MojoLauncher/unilwjgl3-builder @ 5fb01747](https://github.com/MojoLauncher/unilwjgl3-builder/tree/5fb0174798ddcae55c09ae12d35b1ce5fa077e4f) | Сборщик клонирует [LWJGL/lwjgl3](https://github.com/LWJGL/lwjgl3) и накладывает патчи |
| legacy-awt | [MojoLauncher/caciocavallo @ d0efb5aa](https://github.com/MojoLauncher/caciocavallo/tree/d0efb5aaba3616ee27d1174de0bef647e859bc99), [MojoLauncher @ justicia-h1](https://github.com/MojoLauncher/MojoLauncher/tree/f6c5ae4f846ab62a1131ad49c3192222ea8e1f25) | Java и JNI с исходными лицензиями, см. [модуль](modules/legacy-awt/README.md) |
| java8 | [MojoLauncher/android-openjdk-build-multiarch @ rolling](https://github.com/MojoLauncher/android-openjdk-build-multiarch/releases/tag/rolling), `c213846` | Рецепт для нужных ABI берёт [OpenJDK 8u](https://github.com/openjdk/jdk8u) |
| java17-25 | [MojoLauncher/android-openjdk-build-17-25 @ 1e90171c](https://github.com/MojoLauncher/android-openjdk-build-17-25/tree/1e90171cce3eca93c14c6ec59811bd88a9792f34) | Исходники [17u](https://github.com/openjdk/jdk17u), [21u](https://github.com/openjdk/jdk21u) и [25u](https://github.com/openjdk/jdk25u) |
| compat | [MojoLauncher APK @ justicia-h1](https://github.com/MojoLauncher/MojoLauncher/releases/tag/justicia-h1) | [Точные ревизии бинарников пока не установлены](modules/compat/README.md) |

Импорт Java-рецептов не включает ссылки на хостовые iOS SDK.
Корень не перелицензирует внешние модули. Локальная упаковка не считается
готовой к открытой публикации: сначала проверяем лицензии и исходники бинарников.

Локальные GLFW/LWJGL-релизы: стартовые Android JAR и SO LWJGL 3 импортированы из проверенных наборов r6; сборщик и патчи уже лежат в `modules/lwjgl3`. Старые наборы брали LTW из того же закреплённого APK; новые релизы собирают [LTW из исходников](modules/ltw/README.md). Прежний ANGLE — из [AnglePlugin](https://github.com/MojoLauncher/AnglePlugin/releases/tag/rel). Ссылки здесь описывают происхождение артефактов, а не источник загрузки RustMCLauncher.

SDL3: [MojoLauncher/MojoSDL @ b81efe99](https://github.com/MojoLauncher/MojoSDL/tree/b81efe99684acc5ec7e0ed94d941ac8e1c89bd42)
(тот же снимок, что в теге `justicia-h1`), [zlib](modules/sdl3/LICENSE.txt).
Скопированы нативные исходники, заголовки, Java JNI и файлы сборки.
Тесты, демонстрации и проекты IDE upstream не включены; используются локальные
MojoExec и Android NDK. Сборка не обращается к репозиторию MojoSDL.

Для тестового локального комплекта 26.3 Shaderc и SPIRV-Cross импортированы
из уже проверенного APK `justicia-h1` (см. compat выше); они пока не
пересобирались из исходников. Они хранятся отдельно в `shader-tools/` релиза
и не загружаются лаунчером из MojoLauncher.

Новый ANGLE: [Google ANGLE @ d6a4b6da83](https://github.com/google/angle/tree/d6a4b6da8302982973ca2bd68357f505b28819e5),
BSD-3-Clause. Рецепт и точная ревизия: [modules/angle](modules/angle/README.md).
Лицензия копируется с собранными бинарниками.
