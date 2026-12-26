# Читы для контент-мейкеров (консоль F10)

## Назначение

Консоль читов для записи трейлеров и проверки контента. Открывается в игре по F10 или Insert. Работает у всех игроков, а не только у хоста: команды, которые меняют мир, клиент отправляет на сервер. Когда читы доступны (функция `BPC_Cheats.CheatsAllowed`):
- **В PIE** — всегда, у хоста и у клиента.
- **В сборке и в режиме Standalone Game** — только если включена `CheatsEnabled`. Меняй её на компоненте `Cheats` внутри `Allien_PlayerController`: он может хранить своё значение, отличное от `BPC_Cheats`. Для публичной сборки она должна быть выключена.

## Ключевые ассеты

| Ассет | Роль |
|---|---|
| `/Game/Jelly/Cheats/BPC_Cheats` | Компонент `Cheats` на `Allien_PlayerController` (реплицируется). Разбор и выполнение команд, RPC, списки предметов и hunter |
| `/Game/Jelly/Cheats/W_CheatConsole` | Окно консоли: лог, поле ввода, полупрозрачная подсказка `HintText`, история команд |
| `/Game/Jelly/Cheats/SG_CheatHistory` | SaveGame с историей команд. Слот `CheatHistory`, пользователь 0 → `Saved/SaveGames/CheatHistory.sav` |
| `/Game/Jelly/Cheats/PDA_J_CheatItems` | Класс-шаблон (Primary Data Asset) со списком `CheatItems`: массив **Soft Class** ссылок на `LomInventoryItemDefinition` |
| `/Game/AllienTookMyStaff/Cheats/DA_CheatItems` | Сам список предметов для спавна (на 2026-12-07 это 378 `ID_A_*` из `/Game/AllienTookMyStaff/ItemsS`) |
| `Source/.../HealthAttributeSet.cpp` | Бессмертие: пока у ASC есть тег `Jelly.Cheats.Immortal`, отрицательные изменения Health отбрасываются. Так же с тегом `Jelly.Cheats.InfiniteMana` не уменьшается Mana (ментальная сила) |
| `Source/.../StaminaAttributeSet.cpp` | Бесконечная выносливость: пока у ASC есть тег `Jelly.Cheats.InfiniteStamina`, Stamina не уменьшается |
| `Config/DefaultGame.ini` | `+DirectoriesToAlwaysCook=(Path="/Game/AllienTookMyStaff/Cheats")`, чтобы список попал в сборку |

## Как работает

**Открытие.** F10 и Insert привязаны к `/Game/Jelly/Cheats/IA_CheatConsole` в `IM_Jelly_Test`. Обычные узлы клавиш в UE 5.9 здесь не срабатывали, см. [Input.md](Input.md).

**Ввод.** В `W_CheatConsole.OnPreviewKeyDown`:
- Enter: команда сохраняется в историю и уходит в `BPC_Cheats.Exec`.
- Esc/F10: консоль закрывается.
- ↑/↓: листают подсказку, если она показана, иначе историю.
- Tab: подставляет вариант из подсказки в поле ввода.

**Режим ввода.** Пока консоль открыта, игра не получает клавиши и мышь.
- При открытии `BPC_Cheats.SetConsoleOpen` и `W_CheatConsole.DoFocus` ставят `SetInputModeUIOnly`.
- При закрытии ставится `SetInputMode_GameOnly`.
- В обоих случаях включён `bFlushInput`: он сбрасывает клавиши, которые игра считает зажатыми.
- Не возвращай `SetInputModeGameAndUI`. В этом режиме нажатие уходит в игру, а отпускание может забрать виджет. Клавиша «залипает», и, например, камера `fly` летит бесконечно.

`Exec` делит строку по `;` и для каждой части вызывает `RunCommand`.

**Где выполняется команда.** `RunCommand` смотрит имя команды:
- Серверные команды: `immortal stamina mana dna ammo quest item tpat moveat enemy ai kill npc npcwake npcsolo tkpoint`.
  - `stamina`, `mana` и `kill` обрабатывает `ExtraServerCmd`. Он вызывается первым в `RunWorldServer`, и если команда не его, выполнение идёт дальше по старой цепочке. Новые серверные команды удобно добавлять туда же, не переписывая большой `RunServerCommand`.
  - `npc`, `npcwake`, `npcsolo` и `tkpoint` выполняет C++ `ALomRagdollTestNPC::RunCheat`, его вызывает последняя ветка `ExtraServerCmd`. Для новой команды там достаточно C++, имени в списке внутри `RunCommand` и строки в справке.
  - На хосте они идут сразу в `RunServerCommand`.
  - На клиенте уходят через RPC `ServerRunCheat`. RPC-события созданы вручную, через MCP такие делать нельзя.
- Остальные выполняются локально: `RunLocalCommand` → `RunCamCommand` → `RunWorldLocal`. Если команда не распознана, она уходит в консоль движка.

`Log` пишет строку в окно консоли. Если команда выполнялась на сервере для удалённого игрока, текст возвращается ему через RPC `ClientCheatLog`.

**Команды, которые сначала выполняются на клиенте.** Камера в режиме полёта существует только у клиента, поэтому координаты считаются на клиенте и отправляются на сервер служебной командой:
- `tp` → `tpat <вектор>`;
- `move hunterN` → `moveat <где враг>|<куда>`.

Сервер ищет hunter по координатам: ближайший в радиусе 5 м. По имени искать нельзя: у акторов, заспавненных во время игры, на клиенте и на сервере разные имена.

**Список предметов (`item`, `items`, подсказка).** Это виртуальный список: сначала `ListOfItems` у `BP_J_Director` на уровне, потом `DA_CheatItems`.
- `DA_CheatItems` загружается по **текстовому пути** (`EnsureCheatList`: `MakeSoftObjectPath` → `LoadAssetBlocking`). Текстовый путь не считается ссылкой между плагинами.
- Классы предметов загружаются при первом обращении (`LoadClassAssetBlocking`), поэтому первый `items` или первая подсказка дают заметную паузу.
- Имя предмета берётся из `B_J_SpecificData.ItemName`. Если его нет или оно равно `None`, используется `Name` из PickUpData.
- Повторы нумеруются: `Book`, `Book#2`, `Book#3` (`BuildDisplayNames`). Номер зависит от порядка в списке.
- Сравнение без пробелов и регистра (`ItemKey`).

**Подсказка.** Срабатывает по событию изменения текста в `Input`, функция `UpdateHint`. Работает для `item `, `enemy ` (hunter), `dna ` (типы), `move ` (hunter на уровне, ближайший первым, с расстоянием) и `quest ` (ключи квестов с названием и пометкой DONE).

**Квесты.** `BuildQuestList` строит ключи по `B_J_MissionComponent.QuestStates` на GameState:
- `main` для главного квеста, `side1`, `side2`… для побочных по порядку;
- затем `side` (все побочные) и `all` (все квесты).

`QuestCmd` разбирает аргумент: `all` → `CompleteAllQuests`, `side` → `CompleteSideQuests`, иначе ключ или номер → `QuestIndexOf` → `CompleteQuest`. Список квестов реплицируется, поэтому подсказка работает и у клиента. Строки с `;` не подсказываются. Enter выполняет команду с выбранным вариантом.

## Команды (на 2026-12-25)

`help`, `ui 0/1`, `fov`, `fly [0/1]`, `speed`, `logs 0/1`, `items`, `item <name>`, `kill` (убивает своего персонажа, при включённом `immortal` не действует), `immortal 0/1`, `stamina 0/1`, `mana 0/1`, `ammo <n>`, `tp`, `dna <human|mammal|bird|plant|unknown|all> <n>`, `quests`, `quest main/side1..3/side/all/<n>`, `slomo [x]`, `freeze 0/1`, `smooth <n>`, `dof <cm> [fstop]` / `dof 0`, `exposure <bias>/off`, `mark <n>`, `goto <n>`, `names 0/1`, `hands 0/1`, `enemies`, `enemy [hunter]`, `move [hunterN]`, `ai 0/1`, `npc`, `npc cow`, `npcwake 0/1`, `npcsolo 0/1`, `tkpoint 0/1` ([предметы висят на точке захвата](TK01.md#тяга-за-точку), правило для всех игроков, по умолчанию включено), `music 0/1`, `gfx cinematic/epic`.

## Как добавить предметы в список спавна

Открой `/Game/AllienTookMyStaff/Cheats/DA_CheatItems` и добавь класс предмета в `CheatItems`. В `BPC_Cheats` ничего менять не нужно.

## Подводные камни

- **Ошибки `illegally references ... (AssetValidator_AssetReferenceRestrictions)`.**
  - Причина: в проекте включено правило, что Game Feature плагин ссылается только на плагины из своих зависимостей. AllienTookMyStaff зависит от Jelly, а не наоборот. С 22.12.2026 весь этот контент лежит в `/Game`, поэтому ограничение между Jelly и AllienTookMyStaff больше не действует.
  - Как избежать: в ассетах Jelly не держать ссылки, даже мягкие, на контент AllienTookMyStaff. Данные класть в AllienTookMyStaff и загружать по текстовому пути.
- **Список предметов должен быть Soft Class, а не Soft Object.** Soft Object на Blueprint-предмет указывает на сам Blueprint, а в собранной игре его нет.
- **Предмет не попадёт в сборку, если на него никто не ссылается.** В сборку идут карты из `MapsToCook` и то, на что они ссылаются. Предметы, которых нет на картах, попадают в билд только через ссылки из `DA_CheatItems`, а сам он — через `DirectoriesToAlwaysCook`.
- **Значение по умолчанию у компонента не равно значению на контроллере.** Если менять значение по умолчанию у `BPC_Cheats`, компонент `Cheats` на `Allien_PlayerController` может хранить своё старое значение. Данные держи в отдельном ассете (DA), а не в переменных компонента.
- **Hunter после переноса висит в воздухе.** Персонаж без контроллера, например расставленный на уровне hunter без ИИ, не обрабатывает падение на сервере. При переносе включается `bRunPhysicsWithNoController` и режим `MOVE_Falling`, как в `tp`.
- **FOV задаёт не камера, а модификатор.** `BP_JellyCameraManager` на старте добавляет `BP_FOVModifier`, и тот каждый кадр ставит свой `FOV` (значение из настроек игры). Поэтому `fov` пишет в `BP_FOVModifier.FOV` (`SetCheatFov`), а `fov` без числа возвращает значение из `LomGameUserSettings`. Менять FOV у `CameraComponent` бесполезно.
- **Капсула hunter: половина высоты 100 см.** Ставить его нужно на точку пола плюс половину высоты капсулы с запасом, иначе он проваливается.

## Как проверить

1. PIE, 2 игрока (Listen Server + клиент). На каждом открой консоль F10 и введи `help`: должно быть 7 строк справки.
2. `item ` → в подсказке выбери предмет стрелками → Enter: предмет появляется перед камерой. Повтори на клиенте.
3. `enemy`, затем `move ` → выбери hunter → Enter: hunter встаёт под прицел и опускается на пол.
4. Перезапусти PIE и нажми ↑: история команд сохранилась.
5. Сохрани `BPC_Cheats`: в Message Log не должно быть `illegally references`.
