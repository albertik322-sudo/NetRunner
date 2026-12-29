# Компоненты NetRunner

## Поставляемые компоненты

- Интерфейс использует динамические библиотеки Qt 6.8.3, включая Qt Base, Qt Declarative и Qt SVG. Применяется GNU LGPL v3. В каталоге LICENSES находятся тексты лицензий LGPL v3 и GPL v3. Библиотеки загружаются из папки приложения. Их можно заменить совместимой модифицированной сборкой. Отладка таких изменений допускается. Исходные тексты Qt доступны в [архиве Qt 6.8.3](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/).
- Шрифты [Exo 2](https://github.com/googlefonts/Exo-2.0), [Manrope](https://github.com/googlefonts/manrope) и [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono) распространяются по SIL Open Font License 1.1. Уведомления авторов и условия находятся в `LICENSES/Exo2-OFL.txt`, `LICENSES/Manrope-OFL.txt` и `LICENSES/JetBrainsMono-OFL.txt`.
- Контуры пиктограмм взяты из [Phosphor Icons Core](https://github.com/phosphor-icons/core) версии 2.1.1. Они распространяются на условиях MIT. Уведомление находится в `LICENSES/Phosphor-LICENSE.txt`. Значок приложения, иллюстрации NetCat и палитры для светлого и тёмного фона предоставлены проекту в комплектах NetCat-Kit и NetCat-Actions.
- Для Windows поставляются библиотеки среды выполнения GCC и MinGW-w64. Лицензии и исключения для исполняемых файлов приведены в `LICENSES/gcc`, `LICENSES/mingw-w64` и `LICENSES/winpthreads`. Для сборки использовался MinGW 13.1 из комплекта Qt.
- За обмен WireGuard в Windows отвечает модуль `nettracer_wire.dll` на основе [BoringTun 0.7.1](https://crates.io/crates/boringtun/0.7.1) от Cloudflare, BSD-3-Clause. Время таймеров задаёт движок симуляции. Тексты лицензий модуля и его зависимостей приведены в `LICENSES/BoringTun-BSD-3-Clause.txt` и `LICENSES/Rust`. Исходный код обвязки и точные версии зависимостей находятся в `src/wireguard`. Инструмент `tools/rust_notices.py` собирает уведомления из пакетов Cargo и установленного Rust.

В модуле сетевых протоколов также используются [wpa_core](https://crates.io/crates/wpa_core/33.0.0), RustCrypto и [jflib-netpkt](https://crates.io/crates/jflib-netpkt/0.2.2). Уведомления о правах находятся в `LICENSES/Rust/CRATES.txt`. Исходные архивы трёх зависимостей jflib в исходном формате Cargo включены в `LICENSES/Rust/sources`. Внутри jflib-netpkt содержится список публичных суффиксов под MPL 2.0. Его лицензия приложена и к архиву, и к файлу уведомлений.

Набор звуков интерфейса «Бук и войлок» создан для NetRunner синтезом затухающих колебаний без сторонних записей. Встроенный ресурс содержит 13 сигналов по четыре варианта каждого. В Windows они воспроизводятся через XAudio2.

## Технические ориентиры

При разработке использованы примеры поведения из JFNetworker и netsim. Сведения об авторах и тексты лицензий включены в [LICENSES](../LICENSES). Для запуска NetRunner дополнительные симуляторы не требуются.

- [IPv6](https://www.rfc-editor.org/rfc/rfc8200.html), [NDP](https://www.rfc-editor.org/rfc/rfc4861.html), [SLAAC](https://www.rfc-editor.org/rfc/rfc4862.html) и [DHCPv6](https://www.rfc-editor.org/rfc/rfc9915.html).
- [TLS 1.3](https://www.rfc-editor.org/rfc/rfc8446.html), [SSH](https://www.rfc-editor.org/rfc/rfc4253.html), [Telnet](https://www.rfc-editor.org/rfc/rfc854.html) и [FTP](https://www.rfc-editor.org/rfc/rfc959.html) с [EPSV](https://www.rfc-editor.org/rfc/rfc2428.html).
- [Операции SNMP](https://www.rfc-editor.org/rfc/rfc3416.html), [системные данные](https://www.rfc-editor.org/rfc/rfc3418.html) и [IF-MIB](https://www.rfc-editor.org/rfc/rfc2863.html).
- [Печать IPP](https://www.rfc-editor.org/rfc/rfc8010.html), [CoAP](https://www.rfc-editor.org/rfc/rfc7252.html), [SIP](https://www.rfc-editor.org/rfc/rfc3261.html), [RTP](https://www.rfc-editor.org/rfc/rfc3550.html), [видеоданные RGB](https://www.rfc-editor.org/rfc/rfc4175.html) и [RTSP](https://www.rfc-editor.org/rfc/rfc2326.html).
- [EIGRP, RFC 7868](https://www.rfc-editor.org/rfc/rfc7868.html), [OSPFv2](https://www.rfc-editor.org/rfc/rfc2328.html) и [RIPv2](https://www.rfc-editor.org/rfc/rfc2453.html).
- [Профиль VLESS](https://xtls.github.io/en/config/outbounds/vless.html), [правила выбора пути](https://xtls.github.io/en/config/routing.html) и [формат сообщений Xray-core](https://github.com/XTLS/Xray-core/blob/main/proxy/vless/encoding/encoding.go).
- [BGP-4](https://www.rfc-editor.org/rfc/rfc4271.html), [четырёхоктетные номера AS](https://www.rfc-editor.org/rfc/rfc6793.html) и [обработка некорректных UPDATE](https://www.rfc-editor.org/rfc/rfc7606.html).
- [HSRP](https://www.rfc-editor.org/rfc/rfc2281.html), [традиционный NAT](https://www.rfc-editor.org/rfc/rfc3022.html) и [прохождение ICMP через NAT](https://www.rfc-editor.org/rfc/rfc5508.html).
- [GRE](https://www.rfc-editor.org/rfc/rfc2784.html), [ключ GRE](https://www.rfc-editor.org/rfc/rfc2890.html), [протокол WireGuard](https://www.wireguard.com/protocol/) и [описание AmneziaWG](https://docs.amnezia.org/documentation/amnezia-wg/). Встроенный учебный профиль AWG 2 показывает влияние служебных байтов и не предназначен для подключения к настоящим узлам.
- [TCP](https://www.rfc-editor.org/rfc/rfc9293.html), [таймер повторной передачи](https://www.rfc-editor.org/rfc/rfc6298.html), [DHCP](https://www.rfc-editor.org/rfc/rfc2131.html) и [TFTP](https://www.rfc-editor.org/rfc/rfc1350.html).
- [Динамическая проверка ARP и IP Source Guard](https://www.cisco.com/c/en/us/support/docs/switches/lan-switch-software/222274-troubleshoot-dynamic-arp-inspection-dai.html).
- [Радиосвязь внутри помещений, ITU-R P.1238-12](https://www.itu.int/dms_pubrec/itu-r/rec/p/R-REC-P.1238-12-202308-S%21%21PDF-E.pdf) и [планирование радиоканалов](https://documentation.meraki.com/Wireless/Design_and_Configure/Architecture_and_Best_Practices/Channel_Planning_Best_Practices).

Упоминание стандарта указывает на источник сведений о формате или поведении. Объём учебной реализации указан в [таблице возможностей](COVERAGE.md). NetRunner является самостоятельным проектом.
