<p align="center">
  <a href="https://trackspin.app/ru/?utm_source=github&utm_medium=referral&utm_campaign=readme"><img src=".github/images/banner.jpg" alt="Trackspin" width="100%"></a>
</p>

<h1 align="center">Плагин Trackspin для OBS</h1>

<p align="center">
  <b>Покажите зрителям, какая песня играет:</b> название, исполнитель, обложка и прогресс на стриме в OBS.<br>
  Бесплатно, без аккаунта и ключей. Windows 10 и 11, OBS Studio 31.1 или новее.
</p>

<p align="center">
  <a href="https://apps.microsoft.com/detail/9ND2QC0J6T09?cid=github_readme"><img alt="Скачать из Microsoft Store" src="https://img.shields.io/badge/Microsoft_Store-Скачать_Trackspin-0078D4?style=for-the-badge&logo=microsoft&logoColor=white"></a>
</p>

<p align="center">
  <a href="https://github.com/mikefn/trackspin-obs-plugin/releases/latest"><img alt="Последняя версия" src="https://img.shields.io/github/v/release/mikefn/trackspin-obs-plugin?label=версия&color=f05a28"></a>
  <img alt="Windows 10 и 11" src="https://img.shields.io/badge/Windows-10%20%7C%2011-0078D4?logo=windows&logoColor=white">
  <img alt="OBS Studio 31.1+" src="https://img.shields.io/badge/OBS_Studio-31.1%2B-302E31?logo=obsstudio&logoColor=white">
  <a href="LICENSE"><img alt="Лицензия GPL-2.0-or-later" src="https://img.shields.io/badge/лицензия-GPL--2.0--or--later-blue"></a>
</p>

<p align="center">
  <a href="https://trackspin.app/ru/?utm_source=github&utm_medium=referral&utm_campaign=readme">Сайт</a> ·
  <a href="https://trackspin.app/ru/guide?utm_source=github&utm_medium=referral&utm_campaign=readme">Инструкция</a> ·
  <a href="https://trackspin.app/ru/extension?utm_source=github&utm_medium=referral&utm_campaign=readme">Расширение для браузера</a> ·
  <a href="https://trackspin.app/ru/help?utm_source=github&utm_medium=referral&utm_campaign=readme">Помощь</a> ·
  <a href="https://obsproject.com/forum/resources/trackspin.2934/">Форум OBS</a> ·
  <a href="README.md">English</a>
</p>

![Стрим с карточкой Trackspin в углу](.github/images/stream-ru.jpg)

> [!NOTE]
> Здесь лежит исходный код `trackspin.dll`, плагина Trackspin для OBS, по лицензии GPL. Чтобы пользоваться Trackspin,
> установите его из [Microsoft Store](https://apps.microsoft.com/detail/9ND2QC0J6T09?cid=github_readme): плагину нужен агент Trackspin,
> который входит в приложение. Подробнее — в разделе [Что в этом репозитории](#что-в-этом-репозитории).

## Содержание

- [Возможности](#возможности)
- [Какие плееры поддерживаются](#какие-плееры-поддерживаются)
- [Как начать](#как-начать)
- [Как это работает](#как-это-работает)
- [Что в этом репозитории](#что-в-этом-репозитории)
- [Сборка из исходников](#сборка-из-исходников)
- [Версии](#версии)
- [Поддержка](#поддержка)

## Возможности

### Работает с вашим плеером

Trackspin сам находит плеер на компьютере, будь то приложение или музыкальный сайт в браузере. Не нужно входить в
Spotify или куда-то ещё, не нужны ключи разработчика и аккаунт.

![Яндекс Музыка, VK Музыка, Spotify, Apple Music, YouTube Music, AIMP, foobar2000 и другие](.github/images/players-ru.jpg)

### Три темы под ваш стрим

Компактная карточка, вращающаяся пластинка или строка. Тёмный, светлый фон, цвет обложки или размытая обложка,
прозрачность, обводка для тёмных сцен, цвет полосы, три шрифта, круглые, мягкие или прямые углы, тень. Можно скрыть
обложку, исполнителя и альбом или добавить подпись над треком, например «Сейчас играет».

![Три темы с разным фоном, углами и тенью](.github/images/themes-ru.jpg)

### Шесть новогодних оформлений

Новое в 0.4.1: «Зимний вечер», «Ёлка за стеклом», «Подарок в крафте», «Подарок: коробка открывается», «Большие
лампочки» и «Еловая гирлянда в снегу». Огоньки мигают, идёт снег, коробка открывается, а при смене трека вылетает
конфетти. По умолчанию выключено.

![Шесть новогодних оформлений карточки](.github/images/festive-ru.jpg)

### Карточка следит за музыкой

На новой песне обложка плавно сменяется, а текст выезжает. На паузе карточка тускнеет или прячется. Ещё она может
появляться на несколько секунд только при смене трека или по горячей клавише. Анимация: плавно, выезд сбоку,
всплывание или без анимации.

![Карточка на новой песне, на паузе и только при смене трека](.github/images/alive-ru.jpg)

### А также

- **Скрывать треки:** список исполнителей и песен, которые никогда не попадут на стрим.
- **Состояние в свойствах источника:** какие плееры играют, какой из них на карточке, а если плеер не показан — почему
  (сервис выключен, браузер без расширения, трек скрыт).
- **Недавние треки** со временем и кнопкой, которая копирует список.
- **Текстовые файлы и локальный API** на `127.0.0.1` для своих виджетов и чат-ботов.
- **Приватно:** без аккаунта и облака. Данные о треках не покидают компьютер.

## Какие плееры поддерживаются

| | Плееры |
|---|---|
| **Музыкальные сервисы**<br>приложение или сайт | Яндекс Музыка, VK Музыка, Spotify, Apple Music, YouTube Music, TIDAL, Deezer, SoundCloud, Amazon Music |
| **Плееры для компьютера** | AIMP, foobar2000, MusicBee, проигрыватель Windows Media и другие плееры, которые показывают трек в медиаэлементах управления Windows |
| **Видеоплееры** | VLC, PotPlayer, MPC и другие, а также видео YouTube: по умолчанию выключены, чтобы на карточку не попадали фильмы |

Каждый сервис можно включить или выключить в настройках источника.

Для музыки в браузере есть бесплатное расширение Trackspin. Оно отличает музыкальные сайты от других вкладок, поэтому
на стрим попадает только музыка:
[Chrome, Opera, Яндекс Браузер](https://chromewebstore.google.com/detail/oonhhkobdhdkihohekdlpakhhoplgijj) ·
[Microsoft Edge](https://microsoftedge.microsoft.com/addons/detail/iodhlonldhcbnlkkjbneaiedahibebbl) ·
[Firefox](https://addons.mozilla.org/firefox/addon/trackspin-now-playing/).
Сразу работают Яндекс Музыка, VK Музыка, Spotify, YouTube Music и SoundCloud; Apple Music, Deezer, TIDAL, Amazon
Music, Звук и YouTube можно включить в окне расширения.

## Как начать

1. Установите Trackspin из [Microsoft Store](https://apps.microsoft.com/detail/9ND2QC0J6T09?cid=github_readme) и один раз откройте его.
   Он сам добавится в OBS.
2. В OBS в разделе **Источники** нажмите **+** и выберите **Trackspin**.
3. Включите музыку. Карточка появится на стриме и будет меняться вместе с песней.

![Готово за три шага](.github/images/setup-ru.jpg)

Подробная инструкция: [trackspin.app/ru/guide](https://trackspin.app/ru/guide?utm_source=github&utm_medium=referral&utm_campaign=readme). Microsoft Store обновляет Trackspin
сам; после обновления OBS предложит перезапуститься, когда удобно, но никогда во время стрима или записи.

## Как это работает

```mermaid
flowchart LR
    P["Плеер<br>приложение или сайт"] -- "медиаэлементы Windows<br>или расширение для браузера" --> A["Агент Trackspin<br>(приложение из Microsoft Store)"]
    A -- "карточка на 127.0.0.1<br>локальный HTTP" --> S["Источник Trackspin<br>trackspin.dll (этот репозиторий)"]
    S --> O["Сцена OBS Studio"]
```

Плагин добавляет в OBS источник **Trackspin**, показывает его настройки и запускает агент Trackspin. Агент узнаёт, что
играет, и отдаёт карточку локально, а источник показывает её в сцене.

## Что в этом репозитории

Исходный код `trackspin.dll`, плагина [Trackspin](https://trackspin.app/ru/?utm_source=github&utm_medium=referral&utm_campaign=readme) для OBS Studio. Лицензия — GNU GPL
версии 2 или новее, см. [LICENSE](LICENSE). **Это не вся программа:** плагину нужен агент Trackspin, отдельная
программа с закрытым кодом, которая входит в Trackspin. Чтобы пользоваться Trackspin, установите его из
Microsoft Store.

Состав:

- `src/` — сам плагин: тип источника «Trackspin» в OBS, его настройки и код, который запускает агент Trackspin и
  передаёт ему настройки.
- `data/` — файлы локализации и значки плагина.
- `cmake/`, `CMakeLists.txt`, `CMakePresets.json`, `buildspec.json`, `.github/` — файлы сборки на основе
  [шаблона плагинов OBS](https://github.com/obsproject/obs-plugintemplate).

Агент Trackspin (`trackspin-agent.exe`) — отдельная программа: он узнаёт, что играет, и отдаёт карточку на
`127.0.0.1`. Плагин запускает его отдельным процессом и общается с ним по локальному HTTP, не связываясь с ним как с
библиотекой. Агент не входит в этот репозиторий и распространяется на своих условиях вместе с Trackspin из Microsoft
Store.

## Сборка из исходников

Нужны Visual Studio 2022 с набором для C++, CMake 3.28+ и PowerShell 7.

```powershell
.github/scripts/Build-Windows.ps1 -Target x64 -Configuration RelWithDebInfo
.github/scripts/Package-Windows.ps1 -Target x64 -Configuration RelWithDebInfo
```

Сборка скачивает исходники OBS Studio и готовые зависимости из `buildspec.json`. Результат — в
`release/RelWithDebInfo/trackspin/`.

## Версии

Каждая версия Trackspin отмечена здесь тегом с номером плагина, который в неё входит (`buildspec.json`). Что
изменилось: [Releases](https://github.com/mikefn/trackspin-obs-plugin/releases).

Тег v0.2.0 обновлён в декабре 2026 года: добавлены три недостающих скрипта сборки. Код плагина тот же.

## Поддержка

Вопросы и ошибки — в [обсуждении на форуме OBS](https://obsproject.com/forum/resources/trackspin.2934/) или на
support@trackspin.app.

<sub>Названия сервисов принадлежат их владельцам. Trackspin с ними не связан. Треки и исполнители на картинках
придуманы для примера.</sub>
