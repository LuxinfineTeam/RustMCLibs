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
| compat | [MojoLauncher APK @ justicia-h1](https://github.com/MojoLauncher/MojoLauncher/releases/tag/justicia-h1) | [Точные ревизии трёх бинарников пока не установлены](modules/compat/README.md) |

Импорт Java-рецептов не включает ссылки на хостовые iOS SDK.
Корень не перелицензирует внешние модули. Локальная упаковка не считается
готовой к открытой публикации: сначала проверяем лицензии и исходники бинарников.
