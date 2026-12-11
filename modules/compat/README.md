# Android compatibility libraries

APK использует GL4ES, LTW, OpenAL и FreeType. ANGLE необязателен:
на проверенном эмуляторе без него не работает шейдер облаков Minecraft 1.21.11.
Комплект для каждой ABI находится в `apk/lib/<ABI>/` релиза RustMCLibs.

Нынешний локальный комплект импортирован из уже скачанных и проверенных
бинарников; эти библиотеки не пересобирались из исходников. При упаковке
`--apk-libs` принимает свои SO и папку `notices/`. Флаги `--mojo-apk` и
`--angle-apk` дают разовый офлайн-импорт закреплённых архивов. Лаунчер
сам к этим архивам не обращается.

Сведения о поставщиках и лицензиях: [UPSTREAM.md](../../UPSTREAM.md).

## Сборка GL4ES и OpenAL для старых профилей

```bash
tools/build-gl4es-openal-ndk.sh /path/to/gl4es-1.1.4 /path/to/openal-soft-1.24.3 build/compat-legacy /path/to/freetype-VER-2-13-3
```

Используйте [GL4ES 1.1.4](https://github.com/ptitSeb/gl4es/tree/v1.1.4) и
[OpenAL Soft 1.24.3](https://github.com/kcat/openal-soft/tree/1.24.3), установите
`ANDROID_NDK_HOME`. Рецепт собирает обе ABI с Android API 26, без X11 и с
OpenSL ES для звука. Ничего не скачивает и не заменяет файлы прежних релизов.

Четвёртый аргумент включает сборку [FreeType 2.13.3](https://github.com/freetype/freetype/tree/VER-2-13-3),
который нужен текущей проверке нативов LWJGL 3 в лаунчере.
