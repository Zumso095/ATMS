# Инвентарь (GAS)

Проверено 23.12.2026 на этапе 09. В `ExampleSceneUFO` с выделенным сервером и двумя клиентами `Lom.JellyInventory.Trial` прошёл через штатные способности. Первый подбор занял слот, замена создала один предмет в мире, выброс второго освободил слот. У двух экземпляров проверены заряды 0 и 3, явное наличие нулевого стека, разные значения `CooldownEnd` и ДНК. Проверка читает серверное состояние. Визуальное обновление панели на обоих клиентах и поведение при потере пакетов остаются отдельными сценариями.

## Назначение

Подбор предметов в слоты, выбрасывание, переключение «в руке / убрано». Вся логика на сервере, через Gameplay Events и способности (GA), а не через функции персонажа.

## Ключевые ассеты

| Ассет | Роль |
|---|---|
| `/Game/Jelly/Character/Ability/Inventory/GA_J_PickupItem` | Подбор. ServerOnly, InstancedPerExecution, срабатывает только от события `Jelly.Events.Item.Pickup` |
| `/Game/Jelly/Character/Ability/DropItem/GA_J_DropItem` | Выбрасывание. ServerOnly. От ввода — предмет активного слота, от события `Jelly.Events.Item.Drop` — предмет из `OptionalObject` |
| `GA_J_TakeItemInHand` | Клавиша F (`Jelly.Input.SecondInteract`): если в телекинезе есть предмет — ничего не делает (с 2026-12-04 F не подбирает, подбор только по E), иначе убирает/достаёт предмет (`AddToInventory(0)`) |
| `AbilitySet_AlleinPlayer_Game` | Выдаёт эти GA игроку |
| `CH_Jelly_Player.AddToInventory(index)` | Роутер для старых вызовов (BP_Shelter, клавиши слотов) |
| [LomJellyInventoryLibrary](../../../Source/LomCharacterSystem/Inventory/LomJellyInventoryLibrary.cpp) | Серверные функции `TryPickupItem` и `TryCommitDrop` для обеих GA |
| [LomInventoryManagerComponent](../../../Source/LomCharacterSystem/Inventory/LomInventoryManagerComponent.cpp), [LomQuickBarComponent](../../../Source/LomCharacterSystem/Equipment/LomQuickBarComponent.cpp) | Инвентарь и быстрые слоты одного персонажа. При обмене обновляются до вызова делегатов |

## Подбор, замена и выброс · этап 09

1. `GA_J_PickupItem` получает `Jelly.Events.Item.Pickup` с `Target = B_Pickupable` и номером слота в `EventMagnitude`. `TryPickupItem` проверяет серверные полномочия, соответствие `InventoryItemDef`, признак `IsAddable` и целый индекс в пределах слотов. `PreparePickup` запоминает прежний экземпляр и создаёт новый отдельно от инвентаря. Даже одинаковые гаджеты получают разные экземпляры.
2. Для пустого слота `CommitPickup` добавляет новую запись. Для занятого слота `TryPickupItem` синхронно отправляет `Jelly.Events.Item.Drop` с прежним экземпляром в `OptionalObject`. До подтверждения замены он остаётся в инвентаре и слоте. Между событием и подтверждением нельзя вставлять `Delay` или асинхронную загрузку.
3. В обоих путях выброса `GA_J_DropItem` выполняет `SpawnDropActor` → `IsValid` → `SetInventoryItemInstance` → `TryCommitDrop`. Класс берётся из `B_InventoryFragment_PickUpData.PickupActorClass`, запасной вариант — `B_Pickupable`. После проверки определения и скопированных стеков обычный выброс удаляет экземпляр, включая предмет без быстрого слота. При замене `CommitPickup` повторно сверяет исходный актор, слот, прежний экземпляр и вместимость, затем меняет запись и слот вместе.
4. Только после успеха `GA_J_PickupItem` применяет эффект, уничтожает исходный актор, отменяет телекинез и активирует слот. До уничтожения актора метка `Lom.Inventory.Claimed` блокирует повторный подбор. `Lom.Inventory.PublishedDrop` запрещает повторно подтвердить выброс тем же актором, его можно подобрать снова.

**Вместимость и отказ.** Новая запись требует `ItemsList.Num() < slotsLimit`. При достигнутом лимите можно пополнить существующий стек или заменить предмет в занятом слоте. Одиночный выброс и замена требуют уникального экземпляра с `Amount == 1`. При отказе спавна, неверных данных или изменении слота обмен отклоняется. Удаляется только временный актор выброса. Исходный предмет остаётся в мире, чужие изменения слота сохраняются. Во время уведомлений вложенные изменения инвентаря и слотов блокируются.

**Состояние гаджета.** `InventoryFragment_SetStats` задаёт начальные значения в `LomInventoryItemInstance`, `ULomAbilityCost_ItemTagStack` расходует заряды. При подборе `TryPickupItem` переносит из актора `Jelly.Items.Ammo`, [DNA](DNA.md) и [`Jelly.Items.CooldownEnd`](Thermal.md). При выбросе `B_Pickupable.CopyStacksFromInstance` копирует их обратно. Отсутствующий `Ammo` или значение −1 оставляет начальный заряд. Явный 0 сохраняет разряженный гаджет. Проверяй `ContainsTagStack` вместе с `GetTagStackCount`, иначе отсутствие стека выглядит как ноль.

## Как проверить этап 09

- В редакторе запусти [автотесты](../../../Source/LomCharacterSystem/Tests/LomInventoryTests.cpp) командой `Automation RunTests Lom.Inventory`. `QuickBarSlotBounds` и `CapacityAndAddReentrancy` проверяют границы, лимит и вложенные добавления. `Pickup.Failure` и `Pickup.Exchange` проверяют отказ спавна, смену слота, замену при полном инвентаре и попытку второго владельца забрать тот же актор.
- Для [проверки через GA](../../../Source/LomCharacterSystem/Tests/LomInventoryPickupTests.cpp) запусти чистый PIE на `ExampleSceneUFO`. Нужен серверный мир в процессе редактора и персонаж с пустым инвентарём, свободными слотами и обеими выданными, неактивными GA. В консоли редактора выполни `Lom.JellyInventory.Trial`. До завершения не подбирай и не выбрасывай предметы вручную.
- Команда создаёт два `B_Pickupable` с `ID_J_NewDNAVacuum`, дважды отправляет Pickup в слот 0, затем Drop. Перед очисткой слот и инвентарь должны быть пусты, а в мире должны остаться ровно два тестовых пылесоса. У первого `Ammo = 0`, `Human = 57`, `CooldownEnd = 321`, у второго `Ammo = 3`, `Plant = 126`, `CooldownEnd = 654`. В Output Log ищи `JellyInventory trial PASS` или `FAIL` с номером шага.

## Делегаты для UI (C++)

- `LomInventoryItemInstance.OnTagStackChanged(Item, Tag, NewCount, OldCount)` — на сервере при Add/Override/Remove, на клиентах через OnRep с диффом.
- `LomQuickBarComponent.OnActiveSlotChanged(OldIndex, NewIndex, Item)` — `Item` на клиенте может быть пустым, если слоты пришли позже.
- `LomEquipmentManagerComponent.OnItemEquipped / OnItemUnequipped`.
- HUD-виджеты (например `WBP_J_Snap`) создаются раньше пешки: привязывайся к `PC.OnPossessedPawnChanged` и перепривязывайся к новой пешке после смерти.

## Подводные камни

- **Двойной подбор / предмет меняется дважды.** Причина была в `IA_Interact` (E) в `CH_Allien`, подключённом на **Triggered**: у действия нет триггеров, поэтому Triggered срабатывает каждый кадр, пока клавиша зажата. Для «нажал один раз» используй **Started**. В `GA_J_PickupItem` оставлен guard `IsValid(item)`.
- **E по предмету в телекинезе работал, только если трейс попадал в предмет** (исправлено 2026-12-09, в PIE не проверено). Одно нажатие E запускает два обработчика. Первым срабатывает `GA_J_Interact` (ввод контроллера): при валидном `PickedItem` вызывает `Interact` у предмета без трейса. `B_Pickupable.EventInteract` первым делом отменяет телекинез у `TK_Owner` для любого предмета. Вторым срабатывает `CH_Allien` → `IA_Interact` → `LineTrace` → `InteractServer`, но `PickedItem` уже пуст, и подбирается то, во что попал луч. Сейчас предметом в ТК занимается только GA: в `EventInteract` для гаджета (нет `F_J_Useable`, не лут) шлётся `Jelly.Events.Item.Pickup` (Target = предмет). `IA_Interact` в `CH_Allien` при валидном `PickedItem` ничего не делает. Не возвращай трейс в путь «предмет в ТК». Порядок узлов в `EventInteract` смотри через `GetConnectedSubgraph`: DSL `Read` (на 5.8) показывает его неверно.
- В GA-блюпринте пустой `Event ActivateAbility` перехватывает активацию — удали его, иначе `ActivateAbilityFromEvent` не вызовется.
- Не доделано: helper-библиотека `BFL_J_Inventory`, `ActivationBlockedTags` у новых GA.
