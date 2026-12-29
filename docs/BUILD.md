# Сборка NetRunner

Готовые сборки для Windows находятся в [разделе выпусков](https://github.com/albertik322-sudo/NetRunner/releases). Для запуска ZIP или установщика инструменты разработчика не требуются.

## Подготовка Windows x64

Для сборки версии 1.8.0 использовались PowerShell 7, Python 3.12 и следующие компоненты.

- Qt 6.8.3 для MinGW 64-bit с Qt Quick, Quick Controls, SVG, Network и Concurrent. Для сборки 3D-сцены нужны заголовки QRhi и цель `Qt6::GuiPrivate` той же версии. Они не требуются при сборке только ядра.
- MinGW 13.1 (64-bit), CMake 3.21 или новее и Ninja. Сценарий использует каталоги стандартной установки Qt.
- Стабильный Rust и Cargo через rustup, целевая платформа `x86_64-pc-windows-msvc`. Нужны компоновщик MSVC x64 и Windows SDK из Visual Studio Build Tools. C++-приложение собирает MinGW, а сетевой модуль на Rust подключается как DLL через C ABI.
- Для установщика нужен Inno Setup 6. При отсутствии параметра `-InnoCompiler` сценарий получает Tools.InnoSetup 6.4.3 из NuGet и проверяет SHA-256 перед распаковкой.

Ниже приведены команды из корня репозитория. Подставьте вместо `D:\Qt` свой каталог Qt. В нём должны быть `6.8.3\mingw_64`, `Tools\mingw1310_64`, `Tools\CMake_64` и `Tools\Ninja`. Первая сборка скачивает зависимости Cargo из `src\wireguard\Cargo.lock`. В последующих сборках используется кэш Cargo.

```powershell
rustup target add x86_64-pc-windows-msvc
.\build.ps1 -QtHome D:\Qt -Jobs 3
```

Сценарий настраивает CMake, собирает проект в `out\Release-tests` и запускает CTest. Для повторного прогона достаточно выполнить ту же команду. Параметр `-CoreOnly` собирает только ядро и его тесты. В этой конфигурации отсутствует часть функций полной версии.

### Проверка интерфейса на втором мониторе

Вариант для стенда с дополнительным Samsung S24E391 запускает несколько экземпляров приложения. У каждого своя рабочая папка, временные файлы и журнал. Сценарии отправляют события только в своё окно. Если подходящего второго монитора нет, проверка останавливается до создания окон. Для обычной сборки монитор не нужен.

```powershell
.\build.ps1 -QtHome D:\Qt -SamsungUi -UiJobs 2
.\build.ps1 -QtHome D:\Qt -FullUi -UiJobs 3
```

Первая команда проверяет два размера окна. Вторая выполняет полную серию, включая уроки, протоколы, 3D-сцену и масштабирование. Значение `-UiJobs` задаёт от одного до трёх одновременных процессов. На стенде с небольшой видеопамятью начните с одного. CTest отдельно запускает до трёх процессов в зависимости от `-Jobs`.

Можно запустить только выбранные сценарии на готовой тестовой сборке.

```powershell
.\tests\parallel_ui.ps1 -BuildDirectory .\out\Release-tests -Jobs 3 -Groups room,air,palette-hover -Sizes 1050x660,1550x886
```

В каталоге сборки откройте `ui-runs`. Для каждого запуска есть отдельный подкаталог с `summary.json` и журналами. Исполняемый файл из пользовательского архива для этих проверок не подходит.

## Шейдеры помещения

Готовые шейдеры находятся в `src/ui/assets`. При изменении исходников используйте `qsb` из Qt Shader Tools версии 6.8.3. Из корня репозитория выполните команды ниже, подставив путь к инструменту своего комплекта Qt.

```powershell
foreach ($file in 'room.vert','room.frag','roomfield.vert','roomfield.frag') {
    & 'D:\Qt\6.8.3\mingw_64\bin\qsb.exe' --qt6 -o "src/ui/assets/$file.qsb" "src/ui/$file"
    if ($LASTEXITCODE) { throw "Не удалось собрать $file" }
}
```

`RoomScene` читает координаты из открытой схемы. `RoomView` запускает расчёт полей `RoomVolume` в двух рабочих потоках и передаёт в `RoomRenderer` только готовые снимки. Поворот и масштабирование камеры обходятся без повторной трассировки. Тесты `roomphysics`, `roomvolume`, `roomscene`, `roomdevices` и `roomview` проверяют математику, сетку, геометрию, смену этажа и отмену заданий. Для проверки вывода на видеокарте запустите сценарий `room`.

## Поиск по исходникам C++

Для [clangd](https://github.com/clangd/clangd) создайте отдельный каталог сборки в чистой копии репозитория. Пример для PowerShell после установки инструментов из предыдущего раздела.

```powershell
$qt = 'D:\Qt'
$env:PATH = "$qt\6.8.3\mingw_64\bin;$qt\Tools\mingw1310_64\bin;$qt\Tools\Ninja;$env:PATH"
& "$qt\Tools\CMake_64\bin\cmake.exe" -S . -B out/index -G Ninja `
    "-DCMAKE_CXX_COMPILER=$qt\Tools\mingw1310_64\bin\g++.exe" `
    "-DCMAKE_PREFIX_PATH=$qt\6.8.3\mingw_64" -DCMAKE_BUILD_TYPE=Release `
    -DBUILD_TESTING=ON -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
```

Укажите в настройках clangd абсолютный путь к `out/index` через `--compile-commands-dir`. Параметр [`--query-driver`](https://clangd.llvm.org/guides/system-headers#query-driver) разрешает запуск компилятора для определения системных заголовков. Укажите только полный путь к своему `g++.exe`. При изменении списка файлов повторите конфигурацию CMake.

При экспорте [команд компиляции](https://cmake.org/cmake/help/latest/variable/CMAKE_EXPORT_COMPILE_COMMANDS.html) редактор по умолчанию собирается отдельными файлами. Фрагменты `.inc` могут входить внутрь метода или класса. Открывайте и включающий файл. Например, реализация EIGRP входит в `Router.h` через `ControlPlane.inc`. Связь между именем `sim` в QML и классом `Bridge` задаёт `setContextProperty` в `src/ui/main.cpp`.

## Подготовка поставки

```powershell
.\package.ps1 -QtHome D:\Qt -Jobs 3
```

Сценарий повторяет тесты, отдельно собирает приложение с `BUILD_TESTING=OFF` в `out\Release-app` и проверяет, что в поставку не попали тестовые сценарии и отладочные параметры. Затем `windeployqt` добавляет библиотеки, плагины и QML. Для сборки только ZIP добавьте `-PortableOnly`. Для локального Inno Setup укажите `-InnoCompiler 'C:\Program Files (x86)\Inno Setup 6\ISCC.exe'`.

| Результат в `dist` | Назначение |
| --- | --- |
| `NetRunner\NetRunner.exe` | Запуск с библиотеками из той же папки |
| `NetRunner-1.8.0-Setup-x64.exe` | Установка для текущей учётной записи Windows |
| `NetRunner-1.8.0-Portable-x64.zip` | Архив всей папки приложения |
| `SHA256SUMS.txt` | Контрольные суммы обоих файлов |

Проверить содержимое ZIP и установщика по каждому файлу можно без установки. В отдельном окружении Python выполните следующие команды.

```powershell
python -m pip install binary-refinery==0.11.3
python -X utf8 tools\verify_distribution.py 1.8.0
```

Для независимого разбора кадров см. [проверку протоколов](VALIDATION.md).

## Структура проекта

- В `src/core` находятся виртуальные часы, устройства, линии, сетевые протоколы и радиомодель.
- В `src/ui` находятся редактор, уроки, диагностика и интеграция с Windows. Интерфейс и сценарии подсказок лежат в `src/ui/qml`.
- В `src/wireguard` находится Rust-модуль. Его модульные тесты можно запустить командой `cargo test --locked --manifest-path src/wireguard/Cargo.toml --target-dir out/cargo-tests`.
- В `tests` находятся проверки ядра, редактора, занятий и интерфейса. В `examples` хранятся учебные сети. Значки и кадры NetCat уже подготовлены, их исходный генератор находится в `tools/art/draw.cpp` и `tools/art/netcat.h`. Тест `netcat` сверяет готовые кадры с генератором и проверяет обход препятствий.
- Внутренние имена целей CMake, модулей QML, приложения в настройках и канала обновлений сохраняют имя NetTracer для совместимости с версией 1.x. Файл `tools/updates/release-key.hex` содержит открытый ключ проверки официальных обновлений. Для сборки клиента не нужны серверные инструменты или закрытый ключ.

## Ядро под Linux

Для отдельного прогона ядра нужны компилятор C++17, CMake и Ninja. Из чистой копии выполните `NETTRACER_GUI=OFF bash build.sh`. Сборка с интерфейсом для Linux экспериментальная. Для этого выпуска готовые настольные пакеты проверяются под Windows x64.
