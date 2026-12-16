# Обучение (A_MiniTutorial)

## Назначение

Локальное (без репликации) обучение на карте `/AllienTookMyStaff/Maps/A_MiniTutorial`. Шаги настраиваются в Details на уровне без кода; связь с геймплеем — через Gameplay Messages. Прогресс хранится только в `GameInstanceAllien.TutorialState` (`E_J_TutorialState`: NotSeen / Completed / Skipped).

Не путать со старыми ассетами с «tutorial» в имени (`W_J_Tutorial`, `WBP_FirstTutorial`, `WBP_TutorialItem`, `W_J_TutorButton`, `PC.StartFirstTutorial`) — у них другое назначение, их не трогаем.

## Ключевые ассеты (`/Jelly/Tutorial`)

| Ассет | Роль |
|---|---|
| `B_J_TutorialManager` | Порядок шагов `Steps[]`, старт, финиш (`FinishLevelName`). Слушает `Jelly.Message.Action.*` |
| `B_J_TutorialStep` | Шаг: текст задачи, подсказка, `Conditions[]` (все обязательны), `Actions[]`, условие провала `FailEventTag`, точка возврата |
| `B_J_TutorialTrigger` | Зона: шлёт `TriggerEntered` (игрок и/или предметы) или просто показывает подсказку |
| `B_J_TutorialDoor` | Ворота: открываются, когда `bUnlocked`, закрываются после прохода игрока |
| `B_J_TutorialDummy` | Манекен игрока: умирает/встаёт, возрождается по E, оглушается Snap |
| `B_J_TutorialHunter` | Охотник без ИИ (child `BP_J_Hunter`) для тренировки Snap |
| `W_J_TutorialObjective`, `W_J_TutorialPrompt` | UI задачи и подсказки |
| Структуры/enum | `ST_J_TutorialCondition`, `ST_J_TutorialAction`, `ST_J_TutorialUIMessage`, `E_J_TutorialPhase`, `E_J_TutorialActionType` |
| Интерфейсы | `BPI_J_TutorialReactor` (Activate/Deactivate), `BPI_J_Revivable` |

## Сообщения

Payload — C++ `FAttributeChangedMessage {Instigator, Target, Magnitude}`.
Действия: `Jelly.Message.Action.{TriggerEntered, ItemScanned, SnapHit, CameraAlert, ButtonUsed, TKGrab, LatchOpened, LockBroken, PlayerRevived, Jump, Crouch, DNASucked}`.
`DNASucked` имеет дочерние теги по типу DNA: `.Human`, `.Mammal`, `.Bird`, `.Plant`, `.Unknown`. Сообщение шлёт `GA_J_NewDNAVacuum.Tutorial_NotifyDNASucked` один раз в **начале** засасывания: когда пылесос до этого стоял или игрок перевёл его на другой предмет. Target — предмет, Magnitude — первая порция DNA.
Обучение: `Jelly.Message.Tutorial.Step.{Started, Completed, Failed}`, `.Finished`, `.UI.{Objective, Prompt}`.

Эти сообщения шлют боевые ассеты: `GA_J_Jump`, `GA_J_Crouch`, `GA_J_Snap`, `B_J_Scanner`, `B_J_AlertCamera`, `BP_J_Button` (и все наследники), `GA_J_Telekinetic`, `B_Pickupable_Door`, `GA_J_Resapawn`, `GA_J_NewDNAVacuum`. Функции названы `Tutorial_*`.

## Настройка шага

- `Actions`: Activate / Deactivate (через `BPI_J_TutorialReactor`), Show / Hide, Enable/DisableCollision, Highlight, TeleportPlayer; фаза OnStart / OnComplete / OnFail; `Delay`.
- Для событий без цели (Jump, Crouch) с количеством > 1 ставь `bUniqueTargets = false`.
- Для `TriggerEntered` нужен `TargetFilter`.
- Пылесос: `EventTag = Jelly.Message.Action.DNASucked` засчитывает любой тип DNA, `…DNASucked.Bird` — только Bird. Чтобы требовать DNA одного типа и другого, добавь два условия. Чтобы требовать разные предметы, ставь `bUniqueTargets = true`. Считается число начатых засасываний, а не единицы DNA.
- Камера `B_J_AlertCamera` поддерживает реактор: `bTutorialStartDisabled`, Activate/Deactivate включают и выключают её.
- Новые значения в `E_J_TutorialActionType` добавляй **только в конец** (сохранённые шаги хранят индексы).

## Завершение обучения

`B_J_TutorialManager.FinishTutorial`: скрыть задачу → подсказка `FinishedText` → `MarkTutorialCompleted` (`TutorialState = Completed`) → сообщение `Jelly.Message.Tutorial.Finished` → `Delay(FinishDelay)` → **ServerTravel** (нода Advanced Sessions, как в `B_JellyGameMode`) на `FinishLevelName`. Если `FinishLevelName` пустое (`None`), перехода нет.

- `FinishLevelName` — имя или путь карты (например `rancho_with_props_final`). Карта должна быть в списке Maps to Include, иначе в сборке переход не сработает.
- ServerTravel срабатывает только на сервере; в одиночной игре игрок и есть сервер.
- Раньше здесь был `OpenLevel`: на listen-сервере он отключает клиентов, поэтому заменён (2026-12-16).
- Seamless travel в PIE требует `net.AllowPIESeamlessTravel 1`, иначе проверяй в Standalone.

## Подводные камни

- Не называй функции BP так же, как функции интерфейса (`Tutorial_Activate` и интерфейсный `TutorialActivate` дают одинаковый id).
- Манекен вместо настоящего `CH_Allien`: смерть настоящего персонажа запускает менеджер смерти (наблюдатель, проверка конца игры).

Не сделано: предложение пройти обучение / пропуск, сборка всех 11 шагов на карте.
