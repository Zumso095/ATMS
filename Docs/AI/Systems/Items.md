# Физические предметы: B_Pickupable, толкание, тележка

См. также: [Telekinesis.md](Telekinesis.md) (захват и бросок), [DNA.md](DNA.md) (DNA предметов).

## Иерархия

`B_Grabbable` → `/Jelly/Items/Base/B_Pickupable` → дочерние (`B_Pickupable_Cart`, `B_J_DNATank`, `B_J_SaboatgeUseItem`, `B_J_NewDNAVacuumPickup`, …).
Двери `B_Pickupable_Door` (+ `_Twin`) — **не** наследники, это отдельный Actor на PhysicsConstraint.

Данные предмета берутся из ItemDefinition (`ID_A_*` в `/AllienTookMyStaff/ItemsS`, `ID_J_*` в `/Jelly/Items`), фрагмент `B_J_SpecificData`: `ItemName`, `Tags` (категории `Jelly.Items.Category.*`, локации), `ItemQulityTag`, `Price`, `IsLoot`, `IsAddable`, `DNATypes`, физика.

## Физика из ItemDefinition

- `B_J_SpecificData`: в покое `Mass 200 / LinearDamping 2 / AnagullrDamping 5` (опечатка в имени сохранена), в телекинезе `TKMass 200 / TKLinearDamping 10 / TKAngularDamping 18`.
- `B_Pickupable.ApplyItemPhysics(TK)` применяет нужный набор; значение `<= 0` → запасное (те же цифры).
- **Всегда используй функцию `GetItemDefObject`, а не переменную `ItemDefObject`**: переменная создаётся лениво и на клиентах бывает пустой.
- `IsLoot = false` ставит профиль IgnorePawn: сквозь предмет можно пройти, нет обводки и телекинеза.

## Спавн предметов: `BP_J_ItemSpawner_New`

`/Jelly/Items/BP_J_ItemSpawner_New` на `BeginPlay` (если `NeedToSpawn`) вызывает `Spawn`:

1. Случайный номер записи из `ST_SpawnInfo` сохраняется в `SpawnIndex`. Предмет (ItemDefinition) и трансформ берутся из одной записи.
2. Класс актора берётся из фрагмента `B_InventoryFragment_PickUpData`, поле `PickupActorClass` (soft class). Если поле пустое или класс не наследник `B_Pickupable`, спавнится `B_Pickupable`.
3. Затем `SetDataSpawnerItem` (предмет, трансформ, цена), задержка 0.2 с, спавнер удаляется.

Чтобы спавнер создавал дочерний класс (тележку, канистру и т. п.), задай `PickupActorClass` во фрагменте PickUpData нужного `ID_*`. Сейчас задано у `ID_A_Cart` (`B_Pickupable_Cart`). Это же поле читает `GA_J_DropItem` при выбрасывании.

Подводный камень: у узлов Cast в этой цепочке выход `CastFailed` подключён к запасной ветке. Если его отключить, предметы без `PickupActorClass` перестанут спавниться.

Статус на 2026-12-07: скомпилировано и сохранено, в PIE не проверено.

## Кто симулирует предмет (владение)

Позицию рассылает **SmoothSync**: если `Owner` актора ведёт к PlayerController, отправляет этот клиент, иначе сервер.

- **Толкание телом.** `B_Grabbable.TakePushOwnership` (из `OnComponentHit`): сервер отдаёт владение толкающему удалённому игроку и через 3 с забирает обратно (`ReleaseTKOwnerDelayed`). Без этого клиент толкал свою копию, а SmoothSync телепортировал её назад — дрожь и откидывание.
- C++ `LomCharacterMovementComponent`: пока клиент толкает свой предмет (до 0.5 с, расхождение ≤ 150 см), сервер принимает позицию клиента, а не корректирует его. Для актёров с тегом `AcceptClientPush` — то же для серверных объектов.
- `CharacterMovement.PushForceFactor = 60000` у `CH_Allien` (было 700000 — предметы улетали).
- **Стоять на предмете.** `bFrozenUnderFoot` (RepNotify) выключает симуляцию на всех машинах, пока на предмете стоят (счётчик стоящих). Раньше физика выключалась только на сервере → коррекции и телепорты.
- **Двери** при толкании: владение отдаётся клиенту, клиент шлёт трансформ `ServerSetDoorTransform` (Run on Server, unreliable); через 3 с снова серверная физика. Заблокированные/на защёлке двери не отдаются.

## Тележка `B_Pickupable_Cart`

Ящик, предметы внутри сохраняют физику (в стиле R.E.P.O.).

- Tick: поиск предметов внутри (повёрнутый box trace) → вошедшие получают владельца тележки (и CCD) → вышедшие отпускаются → `EnsureItemsOwner` (все предметы внутри принадлежат тому же, кто держит тележку; иначе предмет и ящик симулируются на разных машинах и проваливаются) → `ApplyGrip` (предметы «прилипают» к скорости ящика) → `ApplyUpright` (опционально, `bKeepUpright`).
- Настройки в категории **Cart**: `InsideOffset`, `InsideExtent`, `Grip`, `GripMinSpeed`, `bKeepUpright`, `UprightStrength`, `UprightDamping`.
- `ID_A_Cart`: `TKMass 10000` против опрокидывания при телекинезе (бросок тележки поэтому слабый). `PickupActorClass = B_Pickupable_Cart`, поэтому спавнер создаёт именно тележку (см. «Спавн предметов»).
- Тележка, капсулы DNA и предметы для саботажа исключены из главного квеста «Кража».

## Подводные камни

- `B_Pickupable` переопределяет `Event Hit` пустым узлом без вызова родителя → урон от удара из `B_Grabbable` (скорость > 300) для pickupable не работает.
- После создания дочернего BP через MCP (`create + set_parent`) значения CDO родителя **не наследуются** — сравни CDO и скопируй (например `CanGrab`, `DNAConfig`). Уже поставленные на уровень экземпляры нужно переставить.
- Визуальные компоненты на физическом предмете: ставь `collisionProfileName = NoCollision`, иначе предмет крутится от самоколлизии.
