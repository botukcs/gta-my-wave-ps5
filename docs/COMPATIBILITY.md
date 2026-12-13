# Совместимость GTA My Wave 1.0.1

Игра — GTA VI для PS5, PPSA38500, версия 01.002.001. Сведения актуальны на 14 декабря 2026 года.

**Совместный запуск на PS5 ещё не проверен.** Для оценки использованы открытые исходники, описания проектов и [карта памяти VI-Patch](https://github.com/ZiZc3/VI-Patch/blob/v1.9.5/src/caves.map). В таблице каждый мод рассматривается отдельно. Другие моды могут конфликтовать между собой.

Запускайте My Wave последним. Для смены песни удерживайте L3 и нажмите → на крестовине. Отпустите L1, R1, R3 и остальные кнопки. Газ и тормоз можно удерживать.

## Прямых пересечений в проверенных участках не найдено

| Проект | Что проверили |
| --- | --- |
| [ViceTuner 2.3.1](https://github.com/HSgod/ViceTuner/releases/tag/v2.3.1) | Область графических обработчиков заканчивается до начала обработчиков радио. Комбинации L1 + R1 не переключают песню. |
| [LPZ Framegen 1.3.6](https://github.com/Lilpez/LPZ-Framegen/releases/tag/v1.3.6) | В проверенном коде данные LPZ расположены за пределами области Custom. L3 + R3 + → зарезервировано для меню LPZ. |
| [RawAim](https://github.com/soldsawn/ps5-gta6-rawaim/tree/6a0c570081c1b0ad43108880b13701b8df584ead) | Обработчики камеры и гироскопа расположены до обработчиков радио. Если назначили кнопки заново, проверьте L3 и →. |
| [CheatRunner](https://github.com/notmaj0r/CheatRunner) | В коде загрузчика прямых совпадений с адресами радио не найдено. Каждый подключённый патч требует отдельной проверки. |
| [Vice Suite](https://github.com/voidgrain/vice-suite), [AmericasCore](https://github.com/ViralDoom/AmericasCore), [Water & Sun Fix](https://github.com/Diner0l/GTA6-Water-Sun-Fix) | Проверены явные адреса в открытом коде. |

## Условия и конфликты

| Проект | Рекомендация |
| --- | --- |
| [VI-Patch 1.9.5](https://github.com/ZiZc3/VI-Patch/releases/tag/v1.9.5) | В файле `/data/vi-patch/vipatch.txt` установите `Custom radio=0` и перезапустите игру. Две реализации Custom занимают одну область. Если My Wave обнаружит работающий VI-Patch и не сможет подтвердить эту настройку, запуск остановится. |
| [FruitBasket](https://github.com/hadobedo/FruitBasket) | Возможны совпадения веб-портов. Используйте порт из уведомления My Wave в диапазоне 9120–9129. |
| [MVFG](https://github.com/Swordpdf/ps5-mvfg) и [ViceFX](https://github.com/windystrife/ps5-vicefx) | Не совмещайте. Область данных пересекается со станцией Custom. |
| [Vice Mod Menu](https://github.com/Kuroosh/vice-mod-menu-ps5) | Заявленная область меню включает участок радио. Совместный запуск не рекомендуется. |
| Старые версии графических модов | Расположение обработчиков менялось. Результаты для актуальных версий к старым сборкам не относятся. |

## Нужна проверка конкретной сборки

Для этих проектов доступных сведений недостаточно, чтобы исключить конфликт. На результат влияют версия, набор опций и порядок загрузки.

- **Меню и тренеры** — [GrandTheftMenu](https://github.com/APOTHEKKER/GrandTheftMenu), [OpenLeonidaLoader](https://github.com/bizkut/OpenLeonidaLoader), [GTA6 Menu Base](https://github.com/OnlyMoisties/gta6-menu-base), [Web Trainer](https://github.com/deFIATer/GTA6-PS5-Web-Trainer).
- **Графика и сборки модов** — [Prospero SK LSFG](https://github.com/sherkovpt/Prospero-SK-LSFG), [Leonida](https://github.com/tojala1998/VI-Patch-Leonida).
- **Патчи и меню** — [набор XML-патчей](https://github.com/Eizovoid/gta-vi-ps5-patches), [Miami Complete Edition](https://github.com/deFIATer/ps-patch-miami-complete-edition), [61 Cheat Codes Unlocker](https://github.com/Eizovoid/GTA-VI-61-CheatCodes-Unlocker), [Basic Menu](https://github.com/OnlyMoisties/basic-menu-src).
- **Озвучка и локализации** — [SubVoice](https://github.com/dev-drozd/GTA6SubVoice), [арабская локализация](https://github.com/0x-402/GTA-VI-PS5-Arabic-Patch), [турецкая локализация](https://github.com/D3ATHLY/GTA-VI-PS5-Turkce-Yama-FPS-Unlock).

## Рекомендуемый порядок проверки на PS5

1. Запустите проверяемый мод по его инструкции. В GTA VI дождитесь загрузки сохранения. Оставив игру открытой, отправьте ELF My Wave в загрузчик на PS5. Дождитесь уведомления «My Wave: Custom | L3 + Right = next».
2. Выберите Custom. Удерживайте L3 и →. Трек должен переключиться один раз. Откройте меню другого мода и проверьте его сочетания.
3. Перейдите на обычное радио, выключите его, выйдите из машины и вернитесь. Звук «Моей волны» должен появляться только на Custom.
4. Если возникла ошибка, сохраните версии модов, порядок запуска, активные опции и журналы `wave.log` и `radio.log` без личных данных.
