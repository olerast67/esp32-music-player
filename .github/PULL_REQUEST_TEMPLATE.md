## Что меняется / What changes

<!-- Коротко: что и зачем. Ссылка на задачу: Fixes #123 / Short summary and the issue: Fixes #123 -->

## Как проверено / How it was tested

<!-- Тесты на ПК, сборка прошивки, проверка на плате (какая плата, какие наушники, какие файлы).
     Host tests, firmware build, check on hardware (board, headphones, files). -->

- [ ] `ctest --test-dir host/build` проходит / passes
- [ ] прошивка собирается для Lite и Pro / firmware builds for Lite and Pro
- [ ] проверено на плате / tested on hardware: <!-- какая / which -->

## Чек-лист / Checklist

- [ ] Коммиты подписаны `git commit -s` (DCO) / Commits are signed off (DCO)
- [ ] Новые файлы начинаются с `// SPDX-License-Identifier: Apache-2.0` / New files start with the SPDX line
- [ ] Нет кода под GPL, LGPL, RPSL, FDK и некоммерческими лицензиями ([список](https://github.com/olerast67/esp32-music-player/blob/main/CONTRIBUTING.md#forbidden-code)) / No forbidden code ([list](https://github.com/olerast67/esp32-music-player/blob/main/CONTRIBUTING.md#forbidden-code))
- [ ] Новая функция ядра пришла с тестом в `host/tests/` / New core code comes with a test in `host/tests/`
- [ ] Строки интерфейса есть на русском и английском / UI strings exist in Russian and English
- [ ] Документация и `CHANGELOG.md` обновлены, если поведение изменилось / Docs and `CHANGELOG.md` are updated when behaviour changes
