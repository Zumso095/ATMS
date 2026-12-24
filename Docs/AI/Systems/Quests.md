# Квесты миссии

Система написана с нуля. Старые ассеты (`/Game/Jelly/B_QuestManager`, `Items/ST_J_Quests`, `UI/W_QuestItem`, `W_QuestBox`, `UI/ServerList/WBP_Quest(s)`) — **устаревшие, не использовать**.

## Правила (дизайн)

- На миссию: 1 случайный главный квест + `SideQuestCount` побочных (сейчас 1) из белого списка главного.
- Квесты уровня общие для команды, считаются на сервере, не сохраняются.
- Достижения (не сделаны): на игрока, SaveGame, засчитываются всем.
- Всё настраивается в Data Assets.

## Ключевые ассеты (`/Game/Jelly/Quests`)

| Ассет | Роль |
|---|---|
| `B_J_QuestDef` (PrimaryDataAsset) | База квеста: `QuestTag`, `DisplayName`, `Description`, `Icon`, `RewardCurrency`, `bHideCount`, `ListenChannel`; функции `BuildRequirements`, `ApplyMessage`, `IsComplete` |
| `B_J_MainQuestDef` / `B_J_SideQuestDef` | Главный (с `AllowedSideQuests[]`) / побочный |
| Подклассы `B_J_QuestDef_*` | Логика конкретного типа (см. таблицу ниже) |
| `Data/DA_J_MissionConfig` | Список главных квестов, `SideQuestCount` |
| `B_J_MissionComponent` | GameStateComponent: реплицируемый `QuestStates` (RepNotify), обработка сообщений, старт миссии |
| `B_J_MissionStarter` | Актор на уровне: на сервере запускает миссию, на клиентах добавляет UI квестов |
| `B_J_SabotageTarget`, `B_J_SaboatgeUseItem` | Объект саботажа и предмет для него |
| Структуры | `ST_J_QuestReq {Key, Label, Required, Current, TargetActor}`, `ST_J_QuestState {Definition, bIsMain, Requirements, bCompleted}`, `ST_J_QuestMessage {Instigator, Target, Tags, Amount}`, `ST_J_QuestPoolEntry {Tag, Label, CountMin, CountMax}` |
| UI (MVVM) | `W_J_QuestPanel` + `VM_J_QuestPanel`, `W_J_QuestEntry` + `VM_J_QuestEntry` |

`B_J_MissionComponent` добавляется в `GameStateAllien` через GameFeature-действие AddComponents в `/Game/Jelly/Jelly`.

### Срок жизни HUD миссии

`B_J_MissionStarter` создаёт локальный `WBP_DNA_HUD` через `CreateMissionWidget` и хранит его в `MissionHUD`. Перед созданием проверяет отсутствие действующего виджета и наличие контроллера. После создания устанавливает модель представления и добавляет виджет через `AddToViewport`. При `EndPlay` снимает свой виджет через `RemoveFromParent`, очищает ссылку и вызывает `RemoveWidgetsForOwner` только при доступном менеджере. На выделенном сервере локального HUD нет. Проверено 23.12.2026 на ранчо с выделенным сервером и двумя клиентами, а также с хостом и клиентом.

## Как работает

1. В этапе 09 `B_J_MissionStarter` отдельно запускает серверное ожидание после `StartDelay` и локальное ожидание для HUD. [WaitForJellyMission](../../../Source/LomCharacterSystem/Game/LomJellyMissionLibrary.cpp) ждёт готовности GMD и зарегистрированного компонента миссии на GameState. Для HUD также нужен локальный контроллер. Ожидание ограничено тайм-аутом режима и отменяется при уничтожении стартера, смене мира или отказе загрузки. На клиенте запуск серверной ветки запрещён даже для локального актора с ролью Authority. `StartMission` заполняет только пустой `QuestStates`. При первом старте выбирает главный квест и побочные и вызывает у каждого `BuildRequirements`.
2. Игровые системы шлют Gameplay Messages на каналы `Jelly.Message.Quest.*` (`ItemDelivered`, `DNADelivered`, `ObjectScanned`, `Sabotaged`).
3. Компонент на сервере вызывает `ApplyMessage` каждого квеста: требование засчитывается, если тег `Key` есть в `Msg.Tags` (или `Key` == канал); если у требования задан `TargetActor`, засчитывается только этот актор. Отрицательные значения разрешены (предмет забрали из точки сдачи).
4. `HandleMessage` собирает сообщения для переходов из незавершённого состояния в завершённое. Сначала записывает весь `QuestStates`, затем рассылает `Jelly.Message.Quest.Completed`. Синхронный обработчик видит итог, а вложенный прогресс уже не затирается внешней записью. Повторная доставка без перехода не создаёт события. Если прогресс снизился, последующее выполнение считается новым переходом.
5. `OnRep_QuestStates` → broadcast `Jelly.Message.Quest.StateChanged` → UI обновляется.

Порядок событий проверяет [Lom.Jelly.Quest.CompletionOrder](../../../Source/LomCharacterSystem/Tests/LomJellyQuestTests.cpp). На ранчо запусти `Lom.JellyQuest.CheckPIE` после загрузки у обоих игроков. Сравни результаты после смены уровня и при прямом входе. Отдельно проверь подключение игрока к уже начатой миссии после изменения прогресса. Одновременный вход двух клиентов этого сценария не покрывает.

Точка сдачи — `/Game/Jelly/Items/BP_J_Target`: при сдаче сообщает о предмете и его DNA и **уничтожает предмет**.

### Переподключение клиента

В PIE открой `rancho_with_props_final` в режиме хоста с одним клиентом в том же процессе. После готовности обоих вызови `Lom.JellyQuest.CheckPIE`, затем `Lom.JellyQuest.RejoinPIE`. Вторая команда меняет состояние тестовой миссии. Она вызывает серверный `DebugAddDNA`, ждёт репликации, проверяет адрес и порт локального хоста и заново подключает единственный клиент. Результат ищи по `QUEST-02 rejoin PASS`.

23.12.2026 проверены выделенный сервер с двумя клиентами после перехода из лобби и хост с одним клиентом при прямом входе. Во втором случае после повторного входа мир клиента сменился, хост остался прежним, сохранилось по 5 единиц каждого из пяти типов ДНК и по одному HUD на игрока. Проверка сопоставляет реплицируемое состояние, источник HUD и наличие виджета во viewport. Текст на экране не считывается.

## Типы квестов

| Тип | Класс | Суть |
|---|---|---|
| Главный DNA | `B_J_QuestDef_MainDNA` | Сдать квоту DNA. `BuildRequirements`: общее число `T = rand(TotalDNAMin..TotalDNAMax)`, случайный главный тип = `T × MainTypeShare` (строка с « *», идёт первой), остальные типы перемешиваются и по рангу берут `T × SecondaryShares[i]` (лишние — последний элемент; пустой массив — старое равное деление остатка). Каждая строка округляется вверх до кратного `QuotaRoundStep` (0 — без округления). `DA_J_Main_DNA`: 0.55, [0.2, 0.15, 0.1, 0.05], шаг 50 |
| Главный «Кража» | `B_J_QuestDef_MainSteal` | Сдать конкретные предметы со всего уровня. Уникальность по `ItemName`, минимальное расстояние между целями `MinDistance` (1500 см). Засчитывается любой предмет с тем же `ItemName` |
| Главный «Саботаж» | `B_J_QuestDef_MainSabotage` | Сломать объекты `B_J_SabotageTarget`: принести нужный предмет в зону и нажать E. Одна строка на тип объекта (`SabotageTag`). Лишние цели и предметы удаляются с уровня при старте |
| Побочный DNA | `B_J_QuestDef_SideDNA` | X DNA 1–3 случайных типов |
| Побочный «Категория» | `B_J_QuestDef_SideItemCategory` | X предметов категории `Jelly.Items.Category.*` |
| Побочный «Один предмет» | `B_J_QuestDef_SideOneItem` | Конкретный ценный предмет |
| Побочный «Сбор данных» | `B_J_QuestDef_SideScan` | Просканировать предметы из пула `Entries` |

Не сделано: фото (камера), достижения, условия провала.

## Награда за квесты

Считает сервер в конце забега: `B_JellyGameMode.FinalMoney` → `GameStateAllien.MoneyInLevel`, разбивка для экрана результатов — `SetRewardBreakdown`.

- **Главный квест** платит по прогрессу: `RewardCurrency × сумма Current / сумма Required` (`Current` каждого требования ограничен его `Required`), затем × `RewardDifficultyK`.
- **Побочный квест** платит по закрытым подзадачам (элементам `Requirements`): `Round(RewardCurrency × закрытые / все)`, затем × `SideQuestMultiplierS`. Подзадача закрыта при `Current >= Required`; начатая, но не законченная не даёт ничего. При `bCompleted` платится вся награда.
- Сумма умножается на `0.1 + 0.9 × (вернувшиеся / все игроки)`.

Частичная оплата не меняет `bCompleted`: квест остаётся невыполненным. `B_J_MissionComponent.GetTotalReward` по-прежнему складывает только выполненные квесты, для итоговой выплаты его не используй.

Статус на 2026-12-22: частичная награда за побочный квест скомпилирована и сохранена, в PIE не проверена.

## Подсветка целей

В конце `StartMission` (после `RecordNonDNAMission`) сервер вызывает `B_J_MissionComponent.MarkQuestTargets`. Функция смотрит только квесты, у которых `ListenChannel` равен `Jelly.Message.Quest.ItemDelivered` или `Jelly.Message.Quest.ObjectScanned` (сдача и сканирование), и собирает цели:

- требование с `TargetActor` («Один предмет», «Кража») — подсвечивается сам актор, а для «Кражи» ещё и все предметы с тем же `ItemName` (через `B_J_QuestDef_MainSteal.ItemNameOf`), потому что засчитывается любой из них;
- требование без `TargetActor` («Категория», «Сбор данных») — подсвечиваются предметы, у которых `Key` есть среди тегов: `Tags` из `B_J_SpecificData` плюс `ItemOutlineQulityTag`, сравнение не точное (`HasAnyTags`, `bExactMatch = false`). Это то же правило, по которому квест засчитывает сдачу и скан.

Тележка (`OutlineQuality.Cart`) пропускается. Найденным `B_Pickupable` вызывается `MarkAsQuestTarget` → `OutlineQualityTag = Jelly.Items.OutlineQuality.Target` (реплицируется) → обводка stencil 5, см. [Items.md](Items.md#обводка-предмета-showoutline_j). Квесты DNA и саботажа не подсвечиваются.

Ограничения: подсвечиваются только предметы, которые есть на уровне в момент старта миссии; после выполнения квеста тег Target не снимается.

Если подсвечивается «чужой» предмет, проверь его категории: на 2026-12-18 у 201 из 407 `ID_A_*` в `B_J_SpecificData.Tags` несколько категорий (например, `ID_A_MicroWave`: Electronics, Food, Kitchen, Plant). Такой предмет и подсвечивается, и засчитывается по любой из них. В `DA_J_Side_Scan` пункт «Scan the electronics» использует тег `Category.Antiquity`.

Статус на 2026-12-18: PIE-ok.

## Подводные камни

- Новые квестовые DA — это Data Assets, созданные в сессии: перезапусти редактор перед сетевым PIE.
- Для отдельной строки саботажа нужен свой тег на тип объекта (например `Jelly.Quest.Req.Sabotage.Generator`); одинаковый тег — строки сливаются.
- Квест «Кража» опирается на `B_J_SpecificData.ItemName` — у каждого ID он должен быть осмысленным (не `BaseName`), иначе все предметы считаются одним.
- Отладка с клиента: `ServerCheat ke * DebugAddDNA`.
