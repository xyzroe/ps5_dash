<div align="center">

<img src="assets/banner.svg" alt="PS5 Dash" width="100%">

<a href="https://github.com/xyzroe/ps5_dash/releases"><img src="https://img.shields.io/github/v/release/xyzroe/ps5_dash" alt="GitHub version"></img></a>
<a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-orange" alt="License"></img></a>
<a href="README.md"><img src="https://img.shields.io/badge/platform-PS5-blue" alt="Platform"></img></a>

</div>

## 📖 О проекте

Payload-дашборд для PS5: одна страница с плитками всех веб-сервисов на консоли (Transmission,
LiveShell, Kraken Mount, Web File Manager, Payload Manager и др.), статус «доступен/недоступен» в реальном времени,
запуск и остановка через Payload Manager и страница «Статус PS5» (температуры, вентилятор, мощность, частоты, ЦП,
память, диски). Открывается в браузере PS5 (ярлык на главном экране) или с телефона: `http://<ip-консоли>:10000/`.
Работает на прошивках, которые поддерживает ps5-payload-sdk, которым собран payload (v0.50: от 1.00 до 14.22, таблицы смещений ядра в `crt/kernel.c`); проверено на 12.60 (FAT). Лицензия: GPL-3.0-or-later ([LICENSE](LICENSE)). Полное описание на английском: [README.md](README.md).

- **Поиск сервисов** только на самой консоли (не 127.0.0.1 и не другие устройства в сети): процессы, порты, проба
  порта, база сигнатур из сторов homebrew. Нераспознанные — в свёрнутой группе.
- **Одна модель плиток**: найденные и добавленные вручную выглядят одинаково; правки хранят только изменённое;
  скрытые плитки возвращаются в настройках; дочерние страницы — кнопки-ссылки на плитке.
- **Запуск и остановка** с состояниями «Запускается…», «Не запустился», «Останавливается…».
- **Порт 9049 не трогается никогда** (иначе остановится LiveShell).
- Порт дашборда **10000**; если он занят чужим сервисом — первый свободный из 10001–10009.

Установка — раздел «Installation» в README.md. Проверка на консоли: [docs/CONSOLE-CHECKLIST.md](docs/CONSOLE-CHECKLIST.md).
Проблемы: [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md). Решения владельца: [docs/DECISIONS.md](docs/DECISIONS.md).
Сборка и тесты: раздел «Build» в [README.md](README.md).
