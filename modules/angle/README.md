# ANGLE для Android

Закреплённый [ANGLE от Google](https://github.com/google/angle) в `REVISION`
содержит [исправление чтения в persistently mapped PBO](https://github.com/google/angle/commit/d6a4b6da83).
Именно эта операция ломала автоматическую иконку мира и снимки Minecraft 26.3
с прежним ANGLE.

ANGLE не входит в корневой CMake. На Linux с Ninja и `depot_tools` в PATH
подготовь отдельную рабочую папку, например `build/angle-work`:

```bash
gclient config --name angle --unmanaged https://chromium.googlesource.com/angle/angle.git
printf '\ntarget_os = ["android"]\n' >> .gclient
gclient sync --no-history --revision angle@d6a4b6da8302982973ca2bd68357f505b28819e5
```

Затем из корня RustMCLibs:

```bash
RUSTMC_BUILD_JOBS=2 tools/build-angle.sh build/angle-work/angle
```

Комплект `build/angle-release` содержит пару EGL/GLES для x86_64 и ARM64
и лицензию. Передай его в `tools/package-release.py --angle build/angle-release`
вместе с остальными входами. Прежняя пара из `--apk-libs` будет заменена
целиком для обеих ABI. Упаковка проверяет ABI, копирует лицензию и
добавляет SHA-256 в манифест. APK при запуске ничего не скачивает.

Регрессия: `tests/angle_pixel_pack.c` компилируется Android NDK и запускается
на устройстве с путём к `libEGL_angle.so`. Она проверяет содержимое пикселя,
а не только отсутствие ошибки GL.
