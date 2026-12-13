# Сборка

Для сборки нужны Linux или WSL, GNU Make, awk, Python 3, curl, tar с поддержкой xz, [PS5 Payload SDK](https://github.com/john-tornblom/ps5-payload-sdk) и статические библиотеки OpenSSL для PS5.

## Сборка ELF

Укажите пути к SDK и OpenSSL, затем соберите зависимости и проигрыватель.

```sh
export SDK=/opt/ps5-payload-sdk
export OPENSSL=/path/to/ps5-openssl
SDK="$SDK" OPENSSL="$OPENSSL" sh scripts/build-deps.sh
make SDK="$SDK" OPENSSL="$OPENSSL"
```

Скрипт `build-deps.sh` собирает статический curl 8.24.0 с указанным OpenSSL. SDK и OpenSSL нужно установить заранее.

Готовый файл — `release/gta-my-wave-1.0.1.elf`. Аудиосервис, оверлей, веб-страница и корневые сертификаты включаются в него автоматически. Makefile берёт номер версии из `src/player/wave_config.h`. Для полной пересборки используйте `make -B` с теми же переменными окружения.

### Пути OpenSSL

При сборке OpenSSL используйте нейтральный префикс, например `--prefix=/opt/ps5-openssl`. Для установки в рабочий каталог используйте `make install_sw DESTDIR="$PWD/stage"`. В этом случае передайте сборке проигрывателя путь `OPENSSL="$PWD/stage/opt/ps5-openssl"` из каталога сборки OpenSSL. Если задать домашнюю папку прямо в `--prefix`, OpenSSL сохранит её путь в ELF.

## Локальные тесты

Установите компилятор C с поддержкой AddressSanitizer и UndefinedBehaviorSanitizer, а также библиотеки libcurl и OpenSSL для Linux вместе с заголовками. Тесты используют `libcurl.so.4` и `libcrypto.so.3`.

Запустите `make check` из корня репозитория. Тестам нужны свободные порты TCP 9120 и 9121 и UDP 9132. Консоль и аккаунт Яндекса для этих проверок не нужны. [Что проверяют тесты](REFACTORING.md)

Если заголовки установлены в нестандартных каталогах, задайте пути через `HOST_CURL_INCLUDE` и `HOST_OPENSSL_INCLUDE`.

## Проверка готовых файлов

Чтобы сверить ELF из репозитория с контрольными суммами, выполните команду до пересборки.

```sh
(cd release && sha256sum -c SHA256SUMS)
```

## Перед выпуском

После полной сборки обновите строку текущей версии в `release/SHA256SUMS`. Из корня проекта выполните `python3 scripts/check-release.py`. Скрипт проверяет версию, наличие встроенного сервиса, оверлея и веб-страницы, типовые пути к домашним каталогам и контрольную сумму нового ELF. Он не меняет файлы предыдущих версий.
