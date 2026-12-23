# Тепловизор (гаджет Thermal)

## Назначение

Гаджет на кнопке Snap. При нажатии на `Duration` секунд включает у нажавшего «тепловой» экран: фон тёмный, а других пришельцев, Hunter и учебных манекенов в радиусе видно сквозь стены. Потом идёт откат `Cooldown` секунд. Зарядов нет. Радиус зависит от уровня устройства. Остальные игроки эффекта не видят, только анимацию руки и вспышку, как у Snap.

## Ключевые ассеты

Всё лежит в `/Game/Jelly/Items/Gadgets/Thermal/`.

| Ассет | Роль |
|---|---|
| `ID_J_Thermal` | Определение предмета (копия `ID_J_Snap`). Tag stack с патронами убран |
| `EID_J_Thermal`, `EII_Thermal`, `B_J_Thermal` | Экипировка и актор в руке (копии Snap). Меш, звук и вспышка пока от Snap |
| `AbilitySet_J_Thermal` | Выдаёт `GA_J_Thermal` на вход `Jelly.Input.Snap` |
| `GA_J_Thermal` | Логика: откат, уровень, поиск целей, включение пост-процесса |
| `M_PP_Thermal` | Пост-процесс (After Tonemapping), одна Custom-нода с HLSL |
| `/Game/Jelly/UI/HUD/Gadgets/WBP_J_GadgetCooldown` | Радиальный индикатор отката поверх иконки гаджета |
| `/Game/Jelly/UI/HUD/Gadgets/M_UI_RadialCooldown` | UI-материал кольца (Custom HLSL) |

## Как работает

**Активация (LocalPredicted, выполняется на клиенте и на сервере).** `EventActivateAbility`: если `GetServerTime() < GetCooldownEnd()`, способность сразу завершается. Иначе `CommitAbility`, затем `CooldownEndTime = now + Duration + Cooldown`, `SaveCooldownToItem`, потом `GameplayCue.Thermal`, `ServerFlash`, `StartThermalLocal`, `Delay(Duration)`, `EndAbility`.

**Откат хранится в предмете.** Время окончания отката записывается в tag stack `Jelly.Items.CooldownEnd` экземпляра предмета (серверное время × 10, целое). Поэтому у каждой термалки свой откат: он сохраняется, если убрать её из рук, выбросить или отдать другому игроку, и продолжает идти, пока предмет лежит.
- `GetServerTime` — `GameState.GetServerWorldTimeSeconds`. Одинаковое время на сервере и клиентах, используется в GA везде вместо `GetGameTimeInSeconds`.
- `GetCooldownEnd` — большее из переменной `CooldownEndTime` и значения tag stack × 0.1. Если значение в предмете дальше в будущем, чем `Duration + Cooldown`, оно считается устаревшим (например, после смены уровня) и не учитывается.
- `SaveCooldownToItem` — только на authority: `OverrideTagStack(Jelly.Items.CooldownEnd, Round(CooldownEndTime × 10))`. Переменная `CooldownEndTime` остаётся, чтобы клиент не мог нажать повторно, пока значение не пришло по сети.
- Перенос между инвентарём и актором: `B_Pickupable.CopyStacksFromInstance` при выбрасывании, `GA_J_PickupItem.CopyStacksToInstance` при подборе (см. [Inventory.md](Inventory.md)).
- `EventAbilityAdded` → `BroadcastCooldownResume`: если откат ещё идёт, шлёт `Jelly.UI.GadgetCooldown` с `Duration = 0` и `Cooldown = оставшееся время`.
- `ServerFlash` выполняется только с authority: вызывает `FlashOn` у `B_J_Thermal` (монтаж руки и вспышка у всех).
- `StartThermalLocal` выполняется только при IsLocallyControlled:
  - уровень: `GetEffectiveLevel` = `Level` + tag stack `Jelly.Items.Level` у экземпляра предмета, ограничено длиной массива;
  - `CurrentRadius = LevelRadius[lvl]`;
  - создаёт MID и через `ApplyBlur` передаёт в него `BlurRadius`, `FadeEnd = 0.9 × CurrentRadius` и `FadeStart`;
  - добавляет MID в камеру через `AddOrUpdateBlendable` с весом 1;
  - каждые `UpdateInterval` секунд вызывает `UpdateThermalTargets` по таймеру;
  - в конце вызывает `BroadcastCooldownStart`, который один раз шлёт локальное сообщение `Jelly.UI.GadgetCooldown` для индикатора отката (см. ниже).
- `ActivationOwnedTags = Jelly.Ability.BlockOutline`: пока работает тепловизор, `GA_J_TraceOutline` снимает обводку предметов (см. подводные камни).

**Поиск целей (`UpdateThermalTargets`, только локально).** Список кандидатов собирается так: акторы с Actor Tag `ThermalVisible` плюс все акторы классов `CH_Allien`, `BP_J_Hunter` (с наследниками, в том числе `B_J_TutorialHunter`) и `B_J_TutorialDummy`. Из него берутся кандидаты в радиусе, кроме себя. Каждому их `MeshComponent`, у которого ещё не включён Custom Depth и который не `WidgetComponent`, включается `RenderCustomDepth` со stencil 0. Включённые компоненты запоминаются в `EnabledComps` и выключаются при каждом обновлении и в конце. Это чисто визуальная правка у одного клиента, по сети ничего не передаётся.

**Окончание.** `EventOnEndAbility`: если эффект был включён у этого клиента (`bThermalActive`), вызывается `StopThermal`: остановить таймер, выключить Custom Depth, выставить вес blendable 0. Периодической рассылки для UI больше нет: индикатор сам считает время (см. ниже). `BroadcastCooldownUI` остался только в `EventAbilityAdded` и шлёт `Jelly.UI.AmmoUpdate` для старого HUD.

**Индикатор отката (`WBP_J_GadgetCooldown`).**
- Стоит в игровом HUD `/Game/Jelly/UI/HUD/Gadgets/WBP_CurrentItemWidget` внутри `ScannerMotion`, по центру поверх `ScannerIcon` (кольцо 44 px).
- Сообщение `Jelly.UI.GadgetCooldown` передаётся в `ST_J_UI_INFO`: `Owner` = pawn, `AmmoCount` = `Duration`, `AmmoMax` = `Cooldown` (числа текстом). Виджет принимает его только если `Owner == GetOwningPlayerPawn`, иначе на listen-сервере хост видел бы чужой откат.
- `StartCooldown` запоминает время начала. Дальше `UpdateView` на Tick: пока идёт эффект, оранжевое кольцо убывает за `Duration`; во время отката такое же оранжевое кольцо убывает за `Cooldown`. Цифра в центре — оставшиеся секунды. В конце кольцо 0.5 с мигает зелёным и гаснет, потом `StopCooldown` скрывает виджет.
- Скрывается и при снятии гаджета: `WBP_CurrentItemWidget` вызывает `StopCooldown` в `OnItemUnequipped_Event` и `SlotEmpty`. При повторной экипировке `BroadcastCooldownResume` снова показывает кольцо с оставшимися секундами. Кольцо начинается с полного круга, а не с оставшейся доли.
- Цвет и прогресс задаются через MID (`InitMID` берёт `GetDynamicMaterial` у картинки `Ring`, `ApplyRing` ставит `Percent` и `Color`). Параметры материала: `Percent`, `Color`, `Inner` (внутренний радиус, толщина кольца), `BgAlpha` (яркость пустой части), `DiscAlpha` (тёмный круг под цифрой).
- Виджет общий: любой гаджет может отправить `Jelly.UI.GadgetCooldown` с теми же полями.

**Шейдер `M_PP_Thermal`.** Цели определяются по пикселям с `CustomDepth < MaxDepth` и `CustomStencil == 0`.
- Фон получает «температуру» из яркости и граней сцены (`BgRange`).
- Тело: поверхности, повёрнутые к камере (наклон по градиенту Custom Depth), горячее, бока и края холоднее. Верх силуэта горячее (голова, плечи). Если цель не за стеной, добавляется её собственная светотень. Нижняя граница — `TargetMin`.
- Вокруг целей фон слегка прогревается (`Glow`).
- С расстоянием цель плавно остывает до цвета фона (smoothstep от `FadeStart` до `FadeEnd`, остаток `FarBrightness`).
- Палитра: `Palette` 0 = ironbow, 1 = радуга.
- `BlurRadius` задаётся в сантиметрах мира (0 = без размытия) и переводится в пиксели по дистанции до цели.

## Настройки

| Где | Что |
|---|---|
| `GA_J_Thermal` → Class Defaults | `Duration`, `Cooldown`, `Level`, `LevelRadius` (радиус по уровням, см), `LevelBlur` (размытие по уровням, см), `FadeStart` (см), `UpdateInterval`, `VisibleTag` |
| `M_PP_Thermal` | `Palette`, `BgRange`, `TargetMin`, `Glow`, `HeatIntensity`, `HeatBoost`, `FarBrightness`, `MaxBlurPx`, `MaxDepth` |

**Дальность** задаёт только `LevelRadius` в GA: за этим радиусом цели не подсвечиваются. `FadeEnd` в материале GA перезаписывает при каждом включении (90% радиуса), поэтому вручную в материале его менять бесполезно.

## Подводные камни

- **Стоимость из Snap.** `GA_J_Snap` тратит патрон через `CustomCosts` → `LomAbilityCost_ItemTagStack`. В копии стоимость надо убрать, иначе без патронов GAS молча отклоняет активацию: ни эффекта, ни строчки в логе.
- **Один буфер Custom Depth.** Обводка предметов (`GA_J_TraceOutline` → `ShowOutline_J`, stencil > 0) пишет в тот же буфер. Обведённый предмет перед целью перекрывает её, и цель пропадает. Поэтому на время эффекта ставится `Jelly.Ability.BlockOutline`. Предметы с постоянно включённым Custom Depth всё равно будут перекрывать цели.
- **UE 5.9 ищет номера текстур сцены прямо в тексте Custom-ноды.** Выражение с индексом в аргументах `SceneTextureLookup`, например `offs[k]` в цикле с `k = 0`, движок принял за текстуру 0 (SceneColor). В пост-процессе она запрещена, материал не компилировался, и в сборке был бы стандартный. Поэтому координаты сначала считаются в переменную `uvk`. Исправлено 23.12.2026: материал компилируется, картинка в PIE не проверена.
- **Stencil 0 у целей.** `M_Outline` рисует обводку у всего со stencil > 0. Тепловизор берёт только stencil 0 и пропускает компоненты, у которых Custom Depth уже включён, чтобы не сломать чужую обводку.
- **`WidgetComponent` — это `MeshComponent`.** Табличка с именем над головой тоже светилась, поэтому виджеты исключены.
- **Actor Tags у размещённых акторов.** Тег, добавленный в класс, может не дойти до уже стоящих в уровне экземпляров: у них в уровне сохранён свой список Tags (так было с Hunter в `A_Another_Test_Level`). Поэтому основные классы ищутся напрямую, а тег нужен для остального.
- **Откат — это tag stack, а не GE.** Отдельного cooldown GE нет: MCP не умеет создавать GameplayEffect. Переменная GA пропадает вместе со способностью при снятии предмета, поэтому источник правды — `Jelly.Items.CooldownEnd` в предмете. Если появится новый путь, по которому предмет пересоздаётся (не через `CopyStacksFromInstance` / `CopyStacksToInstance`), тег надо копировать и там, иначе откат обнулится.
- **На клиенте `EventAbilityAdded` срабатывает раньше экипировки.** `GetAssociatedEquipment` там ещё пустой, и чтение предмета давало `Accessed None ... CallFunc_GetAssociatedEquipment_ReturnValue`. Поэтому:
  - `GetCooldownEnd` сначала проверяет `IsValid(GetAssociatedEquipment)`, а если экипировки нет, возвращает только `CooldownEndTime`;
  - `BroadcastCooldownResume` при пустой экипировке вызывает `RetryCooldownResume`: повтор через 0,2 с (`SetTimerbyFunctionName`), не больше 10 раз (счётчик `ResumeTries`).
  
  Если кольцо всё равно не появилось (например, виджет скрылся после события смены слота), сам откат соблюдается: сервер проверяет его по предмету.
- **Два HUD гаджета.** Режим `GMD_Allien_Game` использует `WBP_CurrentItemWidget`. Старый `WBP_CurrentWeapponInfo` (внутри `WBP_GameplayUIRoot`) в этом режиме не создаётся, поэтому то, что добавлено только в него, в игре не видно.
- **Выход VectorParameter по умолчанию — RGB.** Если подать его в Custom-ноду, а в коде обратиться к `.a`, материал не скомпилируется и кольцо не нарисуется без ошибок в логе. Подключать надо выход `RGBA`.
- **Custom Depth — это глубина по оси камеры, а не расстояние.** У краёв экрана она меньше реального расстояния, поэтому `FadeEnd` = 90% радиуса, с запасом.

## Как проверить

PIE, Play As Client, 2 игрока, Hunter и манекен в уровне:
1. Выдать `ID_J_Thermal`, нажать кнопку Snap. Должны сыграть анимация руки и вспышка, у нажавшего экран становится тепловым на 5 с.
2. Второй игрок, Hunter и манекен в радиусе видны сквозь стены и за подсвеченными предметами. Табличка с именем не светится.
3. Отойти к краю радиуса: цель плавно гаснет, а не пропадает резко.
4. У второго игрока экран не меняется. Повторное нажатие во время отката ничего не делает.
5. Над иконкой гаджета оранжевое кольцо с отсчётом 5…1, затем 10…1, в конце зелёная вспышка. При смене гаджета кольцо пропадает.
6. Включить термалку, убрать из рук (F) и достать снова: кольцо показывает оставшиеся секунды, нажатие до конца отката ничего не делает.
7. Включить и выбросить: если поднять сразу, откат продолжается; если через 15+ с — готова. У двух выброшенных термалок откаты независимые. Если поднимет другой игрок, у него тот же откат.
