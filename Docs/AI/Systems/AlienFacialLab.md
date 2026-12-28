# Мимика пришельца в FacialLab

**Статус на 28.12.2026 · Unreal Engine 5.9.0.** Готовы отдельная модель, скелет, материалы, Control Rig и пять клипов. Подключение к игровому персонажу, микрофону и сети предстоит сделать. Проверки проводились в редакторе без PIE.

## Быстрый просмотр

1. В Content Browser открой `/Game/Jelly/Alien2/FacialLab/AS_Alien_Blink`. В качестве Preview Mesh используй `SKM_Alien_Face`. Приблизь лицо, проиграй клип и остановись на 0,20 с. Глаза должны быть закрыты.
2. Открой `AS_Alien_Talk` на той же модели. Двигается рот, тело сохраняет позу. Это образец движения для речи.
3. Для ручной проверки открой `SKM_Alien_Face` и панель Morph Target Preview. По одному меняй веса от 0 до 1 и возвращай их в 0. Для проверки сочетаний используй `CR_Alien_Face`.

## Все 10 ассетов Unreal

Пути в таблицах подходят для поиска и загрузки из UE. Для пути на диске замени `/Game/` на `Content/` и добавь `.uasset`. [Папка в репозитории](../../../Content/Jelly/Alien2/FacialLab/).

| Путь в Unreal | Назначение |
|---|---|
| `/Game/Jelly/Alien2/FacialLab/SKM_Alien_Face` | Полная модель пришельца с шестью Morph Targets. Слот 0 — `M_004_Alien` |
| `/Game/Jelly/Alien2/FacialLab/SKEL_Alien_Face` | Отдельный скелет с метаданными шести кривых мимики |
| `/Game/Jelly/Alien2/FacialLab/CR_Alien_Face` | Control Rig. В событии `Forwards Solve` переводит шесть контролов в веса форм |
| `/Game/Jelly/Alien2/FacialLab/M_Alien_Face` | Базовый материал с поддержкой Skeletal Mesh и Morph Targets |
| `/Game/Jelly/Alien2/FacialLab/MI_Alien_Face_Red` | Красный экземпляр материала для слота 0 модели FacialLab |

Клипы аддитивные, в локальном пространстве относительно исходной позы скелета (`AAT_LOCAL_SPACE_BASE`, `ABPT_REF_POSE`). Частота данных 60 Гц. Треков костей нет. В начале и конце каждого клипа веса его кривых равны нулю.

| Путь в Unreal | Движение | Длительность | Кривые |
|---|---|---:|---|
| `/Game/Jelly/Alien2/FacialLab/AS_Alien_Blink` | Моргание | 0,50 с | `Blink` |
| `/Game/Jelly/Alien2/FacialLab/AS_Alien_DoubleBlink` | Двойное моргание | 0,87 с | `Blink` |
| `/Game/Jelly/Alien2/FacialLab/AS_Alien_Squint` | Прищур | 1,40 с | `Squint` |
| `/Game/Jelly/Alien2/FacialLab/AS_Alien_Talk` | Пример речи | 1,90 с | `MouthOpen`, `MouthRound`, `MouthClose` |
| `/Game/Jelly/Alien2/FacialLab/AS_Alien_Pain` | Реакция на боль | 1,30 с | `Blink`, `Grimace`, `MouthOpen` |

## Управление лицом

Входы Control Rig принимают числа от 0 до 1. Ноль на всех входах даёт нейтральное лицо. Имена в среднем столбце совпадают с Morph Targets и кривыми клипов.

| Вход Control Rig | Кривая / Morph Target | Результат при весе 1 |
|---|---|---|
| `CTRL_Blink` | `Blink` | Закрыты оба глаза |
| `CTRL_Squint` | `Squint` | Веки прищурены |
| `CTRL_MouthOpen` | `MouthOpen` | Рот открыт |
| `CTRL_MouthRound` | `MouthRound` | Губы округлены |
| `CTRL_MouthClose` | `MouthClose` | Губы сомкнуты |
| `CTRL_Grimace` | `Grimace` | Гримаса боли |

Control Rig умножает прищур на `1 − CTRL_Blink`, а открытие и округление рта на `1 − CTRL_MouthClose`. При прямом управлении формами эти ограничения нужно учесть самостоятельно. Клипы уже содержат кривые. Если одновременно писать в одну кривую из клипа, Control Rig и кода, результат будет зависеть от порядка вычисления.

## Как подключать в игре

1. **Начать на тестовой копии.** У `SKM_Alien_Face` свой скелет и нет назначенного Physics Asset. У модели и скелета FacialLab по 90 костей. Верх иерархии — `SKM_Alien_A → root → pelvis`. У игрового меша 89 костей, первая — `root`. Для переноса мимики на другой меш сверить имена форм и топологию. Кости сопоставлять по именам, индексы различаются. Прямая замена игрового меша не проверена.
2. **Сохранить движение тела.** На совместимой тестовой модели сначала проверить один клип через `Apply Additive` поверх базовой позы. При управлении весами из кода использовать имя формы, например `Set Morph Target` с `Blink` и весом `1.0`, затем вернуть `0.0`. Убедиться, что целевой меш содержит эту форму. Не запускать одиночную анимацию через `Play Animation` на основном Mesh игрока.
3. **Развести источники.** Для первого теста моргание и двойное моргание запускать по очереди. Для голоса подавать сглаженную громкость в `MouthOpen` и сбрасывать её в паузах. `AS_Alien_Talk` можно использовать для проверки без микрофона. На время `Pain` отдавать ему приоритет по `Blink` и `MouthOpen`, затем возвращать управление обычным источникам. Это рекомендации по подключению.
4. **Проверить скины и сеть.** `AllienPlayerState.SkinMaterial` через `CH_Allien.ApplySkin` меняет материал слота 0. Проверить поддержку Morph Targets после назначения каждого цвета. В PIE с двумя клиентами проверить лицо другого игрока, окончание речи, реакцию на урон, движение тела и тени. Перед изменениями согласовать точные пути по [AGENTS.md](../../../AGENTS.md).

### Связанные игровые ассеты

Эти пути нужны для анализа интеграции. Игровые ассеты при подготовке FacialLab не менялись.

| Назначение | Путь |
|---|---|
| Игровой персонаж и применение скина | `/Game/Jelly/Character/CH_Allien` |
| Основная модель | `/Game/Jelly/Alien2/Meshes/SKM_Alien_A` |
| Основной скелет | `/Game/Jelly/Alien2/Meshes/SKEL_Alien_Skeleton` |
| Физика персонажа | `/Game/Jelly/Alien2/Meshes/PHYS_Alien_PhysicsAsset` |
| Анимация тела | `/Game/Jelly/Alien2/Animation/ABP_UnarmedAlien` |
| Анимация теневого меша | `/Game/Jelly/Alien2/Animation/ABP_UnarmedAlienShadowMesh` |
| Выдача и передача скина | `/Game/Jelly/Game/B_JellyGameMode`, `/Game/Jelly/Game/AllienPlayerState` |
| Исходные материалы | `/Game/Jelly/Alien2/Textures/M_Alien`, `/Game/Jelly/Alien2/Textures/M_Allien_Red` |

У копий материалов остаются общие текстуры из `/Game/Jelly/Alien2/Textures/` — `Alien_skin_Mask`, `T_Alien_lp_AO`, `T_Alien_lp_BC`, `T_Alien_lp_M`, `T_Alien_lp_NormalDX`, `T_Alien_lp_R`, `T_Alien_lp_Scatt`, `T_Alien_lp_ScattColor`. Изменения в этих картах затронут и исходные материалы.

См. [анимации и слои](Animation.md), [цвет игрока](Player.md) и [работу с редактором через MCP](../MCP.md).

## Исходники и превью

Пути указаны от корня проекта. **Каталог `Saved/` исключён из Git.** Для работы с исходниками на другой машине передать файлы отдельно. Для просмотра в Unreal достаточно ассетов проекта. Иерархия исправлена в UE после экспорта, поэтому при повторном импорте FBX сначала сравнить корневые кости на тестовой копии.

| Файл | Содержимое |
|---|---|
| `Saved/FacialAnimation/SKM_Alien_Face.blend` | Рабочая сцена. Общий показ — действие `00_Face_Preview`, отдельные движения — в списке Actions |
| `Saved/FacialAnimation/SKM_Alien_Face.fbx` | Меш с шестью формами лица для переноса |
| `Saved/FacialAnimation/FacialSet.gif` | Превью пяти движений из Blender анфас и в три четверти |
| `Saved/FacialAnimation/SKM_Alien_A.fbx` | Исходный экспорт из Unreal |
| `Saved/FacialAnimation/SKM_Alien_A_Blink.blend` | Первая проба моргания в Blender |
| `Saved/FacialAnimation/SKM_Alien_A_Blink.fbx` | Первая версия с закрытием глаз |
| `Saved/FacialAnimation/Blink.gif` | Превью первой пробы |

## Что проверено

- Все 10 ассетов FacialLab прошли проверку Unreal. В модели и скелете совпадают имена, родители и исходные трансформации костей.
- При исправлении иерархии сохранились позиции и веса 13 034 вершин и все шесть форм на LOD 0. В исходной игровой паре `SKM_Alien_A` и `SKEL_Alien_Skeleton` проверка UE отдельно сообщает `incompatible Skeleton`. Исправление ограничено FacialLab.
- Для пяти клипов проверены 363 отсчёта с учётом конечных точек, до и после сжатия. Все 90 костей сохраняют позу. Проверены контролы рига и выходные кривые.
- После подключения в игру отдельно проверить PIE, репликацию, связь с голосом и смену материалов. Эти тесты пока не проводились.
