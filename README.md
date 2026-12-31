![>_NetRunner · Симулятор компьютерных сетей и Wi-Fi](https://raw.githubusercontent.com/albertik322-sudo/NetRunner/main/docs/images/netrunner.svg)

**[Скачать 2.0.0 для Windows x64](https://github.com/albertik322-sudo/NetRunner/releases/download/v2.0.0/NetRunner-2.0.0-Setup-x64.exe)** · [Без установки (ZIP)](https://github.com/albertik322-sudo/NetRunner/releases/download/v2.0.0/NetRunner-2.0.0-Portable-x64.zip) · [Последний релиз и SHA-256](https://github.com/albertik322-sudo/NetRunner/releases/latest)

Соберите сеть, проследите путь пакета и посмотрите в 3D, как сигнал Wi-Fi проходит сквозь стены. Внутри **50 уроков и 3 экзамена** на русском языке. Бесплатно, для занятий интернет не нужен.

<a href="docs/WAVES.md">
  <picture>
    <source media="(prefers-reduced-motion: reduce)" srcset="docs/images/wifi.png">
    <img src="https://raw.githubusercontent.com/albertik322-sudo/NetRunner/main/docs/images/wifi-waves.webp" alt="Волны Wi-Fi от двух точек доступа на 2,4 и 5 ГГц в одной квартире. Вид в 3D и сверху." width="100%">
  </picture>
</a>

## Как ping добирается до сервера

ПК1 в аудитории отправляет запрос на сервер в медиатеке. Жёлтым показан поиск MAC-адресов через ARP, голубым — запрос и ответ ICMP. Нажимайте <kbd>F8</kbd> в пошаговом режиме и следите, что меняется на маршрутизаторе R4.

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="https://raw.githubusercontent.com/albertik322-sudo/NetRunner/main/docs/images/network.png">
  <img src="https://raw.githubusercontent.com/albertik322-sudo/NetRunner/main/docs/images/packets.gif" alt="Пакет проходит от ПК1 через SW3, R4 и SW5 до сервера и возвращается." width="100%">
</picture>

## Что будет, если выдернуть кабель?

Сначала пакеты идут через верхний коммутатор SW5. Когда слева появляется красный крестик, RSTP открывает запасной путь по нижнему кабелю. На своей схеме выберите кабель и нажмите «Проверить резерв».

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="https://raw.githubusercontent.com/albertik322-sudo/NetRunner/main/docs/images/failover-still.webp">
  <img src="https://raw.githubusercontent.com/albertik322-sudo/NetRunner/main/docs/images/failover.gif" alt="После обрыва линии между SW3 и SW5 трафик переходит на прямое соединение SW3 и SW4." width="100%">
</picture>

## Один сигнал приходит несколько раз

В точку у дальней стены сигнал попадает и напрямую, и после отражений. На графике справа видно, на сколько наносекунд запаздывает каждая копия в модели.

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="https://raw.githubusercontent.com/albertik322-sudo/NetRunner/main/docs/images/paths-still.webp">
  <img src="https://raw.githubusercontent.com/albertik322-sudo/NetRunner/main/docs/images/signal-paths.webp" alt="Облёт квартиры в 3D. Линии показывают пути сигнала от AP1 до приёмника, справа видны задержки." width="100%">
</picture>

В схеме «Дом и кабинет» включите «Покрытие» → «Волны» → «Рельеф». Выберите AP1, щёлкните на полу в кабинете и откройте «Пути». [Как читать график](docs/WAVES.md)

## Зачем компьютеру знать MAC-адрес?

В какой ящик положить записку для Лены? Спросите весь класс, и Лена назовёт номер своего ящика. По тому же принципу компьютер ищет соседа в локальной сети. В конце урока сравните два запуска ping и посмотрите, куда исчезли два кадра.

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="https://raw.githubusercontent.com/albertik322-sudo/NetRunner/main/docs/images/arp-still.webp">
  <img src="https://raw.githubusercontent.com/albertik322-sudo/NetRunner/main/docs/images/arp.gif" alt="Урок про ARP. При первом ping видны четыре кадра, при повторном — два." width="100%">
</picture>

## Практикум

Начните с двух компьютеров и одного кабеля. Если встретите незнакомый термин, наведите на него курсор и нажмите <kbd>F1</kbd>. На экзамене симулятор проверит работу сети на копии вашей схемы. Можно решить задачу своим способом.

Попробуйте [звонок во время загрузки файла](docs/GUIDE.md#как-испытать-сеть-под-нагрузкой). Включите «Пропустить голос вперёд» и сравните, сколько голосовых пакетов опоздало.

[Программа курса](docs/COURSE.md) · [Протоколы и ограничения](docs/COVERAGE.md) · [Радиомодель](docs/RADIO.md) · [Сверка с измерениями](docs/RADIO-MEASUREMENTS.md)

<details>
<summary><b>Установка и обновление</b></summary>

Windows 10 x64 (1809 или новее) или Windows 11. Установщик добавит NetRunner в меню «Пуск». Для портативной версии распакуйте ZIP целиком в доступную для записи папку и запустите `NetRunner.exe` из каталога `NetRunner`.

В NetRunner или NetTracer 1.x сохраните проект и нажмите «Обновить». При обновлении через установщик оставьте прежнюю папку. Схемы `.ntt`, черновики и прогресс сохраняются в той же учётной записи.

[Первый запуск](docs/START.md) · [Что изменилось в 2.0.0](CHANGELOG.md#200)

</details>

<details>
<summary><b>Как сообщить об ошибке</b></summary>

Нажмите <kbd>Ctrl</kbd> + <kbd>F12</kbd>, опишите шаги и ожидаемый результат. Проверьте содержимое отчёта перед отправкой. В учебной сети используйте вымышленные данные. В файле `.ntt` могут сохраняться пароли виртуальных устройств и содержимое виртуальных файлов.

Интернет нужен для обновлений и отправки отчётов. Автопроверку обновлений можно отключить в настройках.

</details>

<details>
<summary><b>Исходный код и проверка модели</b></summary>

C++17 · Qt Quick · Rust

[Сборка](docs/BUILD.md) · [Движок](docs/ENGINE.md) · [Проверка протоколов](docs/VALIDATION.md) · [Wi-Fi под нагрузкой](docs/MEASUREMENTS.md#как-увидеть-разницу-на-схеме) · [Задержка в кабеле](docs/CABLES.md) · [Сторонние компоненты](docs/THIRD_PARTY.md) · [Лицензии](LICENSES)

</details>

<details>
<summary>А кот на схеме что делает?</summary>

Запустите ping и посадите NetCat рядом с кабелем. А если нажать на кота, он поймает конверт.

![NetCat между компьютером и сервером](docs/images/netcat.gif)

</details>

---

**raskek** · [История версий](CHANGELOG.md) · [Все выпуски](https://github.com/albertik322-sudo/NetRunner/releases)
