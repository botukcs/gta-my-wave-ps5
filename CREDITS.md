# Credits

## Основа и игровая интеграция

- **mastersword64 / GTA6-FM** — исходный проигрыватель, станция Custom, обработка звука, интерфейс и интеграция с ShellUI. Проект основан на коммите `a236d2cdf124d39331dab0b82c4984862437e719`. [Проект](https://github.com/mastersword64/GTA6-FM)
- **ZiZc3 / VI-Patch и его участники** — исследование радиосистемы GTA VI, интеграция в колесо радио, определение машины и игровые обработчики. В заголовке `game.c` GTA6-FM указан перенос кода из `radiocustom.c`, `vi_radio.c`, `vipatch.c`. [Проект и полный список его участников](https://github.com/ZiZc3/VI-Patch)
- **MVFG и его авторы** — код GPU-оверлея и протокол обмена с GTA6-FM. Благодарности авторов оригинала сохранены в [исходном README](docs/UPSTREAM-README.md).
- **John Tornblom и участники PS5 Payload SDK** — инструменты сборки и запуска homebrew. [SDK](https://github.com/john-tornblom/ps5-payload-sdk)

## Библиотеки и ресурсы

| Компонент | Авторы | Условия |
| --- | --- | --- |
| cJSON | Dave Gamble и участники | MIT, [текст](docs/CJSON-LICENSE) |
| curl / libcurl | Daniel Stenberg и участники | curl license, [текст](docs/CURL-LICENSE) |
| OpenSSL | OpenSSL Project и участники | Apache-2.0, [текст](docs/OPENSSL-LICENSE) |
| dr_mp3, dr_flac, dr_wav | David Reid / mackron | Public domain / MIT-0, лицензии в заголовках |
| stb_vorbis, stb_image, stb_truetype | Sean Barrett и участники | MIT / public domain, тексты в исходниках |
| Roboto Medium | Google | Apache-2.0, указана в метаданных встроенного шрифта, [текст](docs/APACHE-2.0) |
| Корневые сертификаты CA | Mozilla и curl CA Extract | Происхождение указано в assets/cacert.pem |
| [yandex-music-api](https://github.com/MarshalX/yandex-music-api) | MarshalX и участники | Описание неофициального API. Лицензия проекта — LGPL-3.0 |

## Нейрорелиз

Изменения форка и документация подготовлены с помощью ИИ.
