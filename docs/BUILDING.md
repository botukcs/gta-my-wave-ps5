# Сборка

Для сборки нужны Linux или WSL, make, Python 3, curl, PS5 Payload SDK и статические библиотеки OpenSSL для PS5.

## Сборка ELF

Укажите пути к SDK и OpenSSL, затем соберите зависимости и проигрыватель.

```sh
export SDK=/opt/ps5-payload-sdk
export OPENSSL=/path/to/ps5-openssl
SDK="$SDK" OPENSSL="$OPENSSL" sh scripts/build-deps.sh
make SDK="$SDK" OPENSSL="$OPENSSL"
```

Скрипт `build-deps.sh` собирает статический curl 8.24.0 с указанным OpenSSL. SDK и OpenSSL нужно установить заранее.

Готовый файл — `release/gta-my-wave-1.0.0.elf`. Аудиосервис, оверлей, веб-страница и корневые сертификаты включаются в него автоматически. Версия и каталог данных заданы в `src/player/wave_config.h`.

## Локальные тесты

Установите компилятор C, библиотеки libcurl и OpenSSL для Linux вместе с заголовками, затем выполните `make check`. Тесты используют `libcurl.so.4` и `libcrypto.so.3`.

Если заголовки установлены в нестандартных каталогах, задайте пути через `HOST_CURL_INCLUDE` и `HOST_OPENSSL_INCLUDE`.

## Контрольная сумма

```sh
sha256sum release/gta-my-wave-1.0.0.elf
```
