# Совместимость с другими модами

Для GTA VI **01.002.001** (PPSA38500) запускайте другие моды по их инструкциям. Дождитесь загрузки сохранения и отправьте **GTA My Wave 1.0.2** последним.

## VI-Patch 1.9.5

Если слушаете только «Мою волну», установите `Custom radio=0` в `/data/vi-patch/vipatch.txt` и перезапустите игру. Чтобы сохранить свои плейлисты VI-Patch, воспользуйтесь [инструкцией по подключению станции](VI-PATCH.md). Этот режим экспериментальный.

## Известные ограничения

- **[MVFG](https://github.com/Swordpdf/ps5-mvfg) и [ViceFX](https://github.com/windystrife/ps5-vicefx)** используют ту же область памяти, что и радио. Не запускайте их вместе с My Wave.
- **[Vice Mod Menu](https://github.com/Kuroosh/vice-mod-menu-ps5)** может конфликтовать с радио. Совместный запуск не рекомендуется.
- **[FruitBasket](https://github.com/hadobedo/FruitBasket)** может занять порт веб-интерфейса. Откройте адрес из уведомления My Wave, даже если раньше пользовались другим портом.

## Управление и другие моды

Если сочетание **L3 + →** занято, выделите **Thrillbilly Mud Club Radio** в колесе и нажмите **R2**. Для меню LPZ Framegen используйте **L3 + R3 + →**.

Совместная работа с другими модами на PS5 пока не подтверждена. Это касается и следующих проектов, для которых доступны открытые исходники.

- [ViceTuner 2.3.1](https://github.com/HSgod/ViceTuner/releases/tag/v2.3.1)
- [LPZ Framegen 1.3.6](https://github.com/Lilpez/LPZ-Framegen/releases/tag/v1.3.6)
- [RawAim](https://github.com/soldsawn/ps5-gta6-rawaim/tree/6a0c570081c1b0ad43108880b13701b8df584ead)
- [CheatRunner](https://github.com/notmaj0r/CheatRunner)
- [Vice Suite](https://github.com/voidgrain/vice-suite), [AmericasCore](https://github.com/ViralDoom/AmericasCore), [Water & Sun Fix](https://github.com/Diner0l/GTA6-Water-Sun-Fix)

## Если радио перестало работать

Закройте игру и запустите её только с My Wave. Если звук вернулся, подключайте остальные моды по одному, каждый раз перезапуская игру. В [сообщении об ошибке](https://github.com/botukcs/gta-my-wave-ps5/issues/new/choose) укажите версии модов, порядок запуска и включённые опции. Перед отправкой [удалите из журналов личные данные](../SECURITY.md).
