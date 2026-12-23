# Инвентарь (GAS)

## Назначение

Подбор предметов в слоты, выбрасывание, переключение «в руке / убрано». Вся логика на сервере, через Gameplay Events и способности (GA), а не через функции персонажа.

## Ключевые ассеты

| Ассет | Роль |
|---|---|
| `/Game/Jelly/Character/Ability/Inventory/GA_J_PickupItem` | Подбор. ServerOnly, InstancedPerExecution, срабатывает только от события `Jelly.Events.Item.Pickup` |
| `GA_J_DropItem` | Выбрасывание. ServerOnly. От ввода — предмет активного слота, от события `Jelly.Events.Item.Drop` — предмет из `OptionalObject` |
| `GA_J_TakeItemInHand` | Клавиша F (`Jelly.Input.SecondInteract`): если в телекинезе есть предмет — ничего не делает (с 2026-12-04 F не подбирает, подбор только по E), иначе убирает/достаёт предмет (`AddToInventory(0)`) |
| `AbilitySet_AlleinPlayer_Game` | Выдаёт эти GA игроку |
| `CH_Jelly_Player.AddToInventory(index)` | Роутер для старых вызовов (BP_Shelter, клавиши слотов) |
| C++: `LomInventoryItemInstance`, `LomQuickBarComponent`, `LomEquipmentManagerComponent` | Экземпляр предмета, слоты, экипировка |

## Как работает

**Подбор:** событие `Jelly.Events.Item.Pickup` (Target = `B_Pickupable`, EventMagnitude = слот) → проверка `IsAddable` → если слот занят, старый предмет выбрасывается событием Drop → `AddItemDefinition` → копирование tag stacks (патроны `Jelly.Items.Ammo`, DNA `Jelly.DNA.*`, откат гаджета `Jelly.Items.CooldownEnd`) из актора в экземпляр → `AddItemToSlotByIndex` → GE предмета → актор уничтожается → отмена телекинеза → через 0.2 с активируется слот.

**Выбрасывание:** `DropItemInstance` спавнит актор. Класс актора берётся из `B_InventoryFragment_PickUpData.PickupActorClass` (SoftClassPath) в ItemDefinition; если не задан или не загрузился — обычный `B_Pickupable`. Tag stacks копируются обратно в актор (`B_Pickupable.CopyStacksFromInstance`).

**Состояние предмета** (патроны, заряды, содержимое) хранится в **tag stacks экземпляра** (`LomInventoryItemInstance`), а не в акторе. Начальные значения — `InventoryFragment_SetStats`, стоимость использования — `ULomAbilityCost_ItemTagStack`.

## Делегаты для UI (C++)

- `LomInventoryItemInstance.OnTagStackChanged(Item, Tag, NewCount, OldCount)` — на сервере при Add/Override/Remove, на клиентах через OnRep с диффом.
- `LomQuickBarComponent.OnActiveSlotChanged(OldIndex, NewIndex, Item)` — `Item` на клиенте может быть пустым, если слоты пришли позже.
- `LomEquipmentManagerComponent.OnItemEquipped / OnItemUnequipped`.
- HUD-виджеты (например `WBP_J_Snap`) создаются раньше пешки: привязывайся к `PC.OnPossessedPawnChanged` и перепривязывайся к новой пешке после смерти.

## Подводные камни

- **Двойной подбор / предмет меняется дважды.** Причина была в `IA_Interact` (E) в `CH_Allien`, подключённом на **Triggered**: у действия нет триггеров, поэтому Triggered срабатывает каждый кадр, пока клавиша зажата. Для «нажал один раз» используй **Started**. В `GA_J_PickupItem` оставлен guard `IsValid(item)`.
- **E по предмету в телекинезе работал, только если трейс попадал в предмет** (исправлено 2026-12-09, в PIE не проверено). Одно нажатие E запускает два обработчика. Первым срабатывает `GA_J_Interact` (ввод контроллера): при валидном `PickedItem` вызывает `Interact` у предмета без трейса. `B_Pickupable.EventInteract` первым делом отменяет телекинез у `TK_Owner` для любого предмета. Вторым срабатывает `CH_Allien` → `IA_Interact` → `LineTrace` → `InteractServer`, но `PickedItem` уже пуст, и подбирается то, во что попал луч. Сейчас предметом в ТК занимается только GA: в `EventInteract` для гаджета (нет `F_J_Useable`, не лут) шлётся `Jelly.Events.Item.Pickup` (Target = предмет). `IA_Interact` в `CH_Allien` при валидном `PickedItem` ничего не делает. Не возвращай трейс в путь «предмет в ТК». Порядок узлов в `EventInteract` смотри через `GetConnectedSubgraph`: DSL `Read` (на 5.8) показывает его неверно.
- В GA-блюпринте пустой `Event ActivateAbility` перехватывает активацию — удали его, иначе `ActivateAbilityFromEvent` не вызовется.
- Свежий актор, который ни разу не был в инвентаре, имеет `Ammo = -1` (нет стека) — учитывай при показе зарядов.
- Не доделано: helper-библиотека `BFL_J_Inventory`, `ActivationBlockedTags` у новых GA.
