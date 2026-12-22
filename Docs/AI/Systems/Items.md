# Физические предметы: B_Pickupable, толкание, тележка

См. также: [Telekinesis.md](Telekinesis.md) (захват и бросок), [DNA.md](DNA.md) (DNA предметов).

## Иерархия

`B_Grabbable` → `/Game/Jelly/Items/Base/B_Pickupable` → дочерние (`B_Pickupable_Cart`, `B_J_DNATank`, `B_J_SaboatgeUseItem`, `B_J_NewDNAVacuumPickup`, …).
Двери `B_Pickupable_Door` (+ `_Twin`) — **не** наследники, это отдельный Actor на PhysicsConstraint.

Данные предмета берутся из ItemDefinition (`ID_A_*` в `/Game/AllienTookMyStaff/ItemsS`, `ID_J_*` в `/Game/Jelly/Items`), фрагмент `B_J_SpecificData`: `ItemName`, `Tags` (категории `Jelly.Items.Category.*`, локации), `ItemQulityTag`, `Price`, `IsLoot`, `IsAddable`, `DNATypes`, физика.

## Физика из ItemDefinition

- `B_J_SpecificData`: в покое `Mass 200 / LinearDamping 2 / AnagullrDamping 5` (опечатка в имени сохранена), в телекинезе `TKMass 200 / TKLinearDamping 10 / TKAngularDamping 18`.
- `B_Pickupable.ApplyItemPhysics(TK)` применяет нужный набор; значение `<= 0` → запасное (те же цифры).
- **Всегда используй функцию `GetItemDefObject`, а не переменную `ItemDefObject`**: переменная создаётся лениво и на клиентах бывает пустой.
- `IsLoot = false` ставит профиль IgnorePawn: сквозь предмет можно пройти, нет обводки и телекинеза.

## Спавн предметов: `BP_J_ItemSpawner_New`

`/Game/Jelly/Items/BP_J_ItemSpawner_New` на `BeginPlay` (если `NeedToSpawn`) вызывает `Spawn`:

1. Случайный номер записи из `ST_SpawnInfo` сохраняется в `SpawnIndex`. Предмет (ItemDefinition) и трансформ берутся из одной записи.
2. Класс актора берётся из фрагмента `B_InventoryFragment_PickUpData`, поле `PickupActorClass` (soft class). Если поле пустое или класс не наследник `B_Pickupable`, спавнится `B_Pickupable`.
3. Затем `SetDataSpawnerItem` (предмет, трансформ, цена), задержка 0.2 с, спавнер удаляется.

Чтобы спавнер создавал дочерний класс (тележку, канистру и т. п.), задай `PickupActorClass` во фрагменте PickUpData нужного `ID_*`. Сейчас задано у `ID_A_Cart` (`B_Pickupable_Cart`). Это же поле читает `GA_J_DropItem` при выбрасывании.

Подводный камень: у узлов Cast в этой цепочке выход `CastFailed` подключён к запасной ветке. Если его отключить, предметы без `PickupActorClass` перестанут спавниться.

Статус на 2026-12-07: скомпилировано и сохранено, в PIE не проверено.

**Только сервер.** Спавнер стоит на уровне, поэтому его `BeginPlay` срабатывает и на клиентах. Событие `Spawn` начинается с `Switch Has Authority` (Remote никуда не подключён). Без этого клиент создавал свою локальную копию предмета вдобавок к реплицированной: двойной спавн. То же сделано в `BP_J_ShopSpawner` (событие `SpawnShopItems`). Новые спавнеры предметов делай так же. Статус на 2026-12-08: скомпилировано и сохранено, в PIE не проверено.

На уровне rancho, кроме `BP_J_ItemSpawner_New`, стоят ещё 332 старых спавнера `/Game/Jelly/Items/BP_J_ItemSpawner` (в списке актёров `ItemSpawner_C_*`, потому что `/Game/Jelly/Items/ItemSpawner` — редиректор на него). В его событие `Spawn` 2026-12-08 тоже добавлен `Switch Has Authority`. Симптом без проверки: у клиента предметы разлетаются при спавне, потому что локальная копия и реплицированный предмет появляются в одной точке и расталкивают друг друга. Кроме того, у клиента остаются предметы, которых нет на сервере. Статус на 2026-12-08: проверено в PIE.

**Меш по умолчанию = None.** Клиент получает меш через `OnRep_BaseMesh` → `ApplyMesh` (`AsyncLoadAsset`). Физика включается только после установки меша. Предметы приходят на клиент за много кадров. Раньше по умолчанию у `StaticMesh` стояла сфера движка диаметром 1 м с коллизией `BlockAllDynamic`, и она выталкивала уже упавших соседей. У клиента предметы разлетались, а на сервере лежали ровно. Клиент не исправлялся сам: в `OnComponentSleep` у предмета без владельца выключается тик SmoothSync, и спящий предмет не шлёт позицию. 2026-12-08 сфера заменена на None. Не возвращай сферу в компонент: без меша предмет просто невидим. Статус на 2026-12-08: проверено в PIE (Listen Server + клиент) вместе с `Switch Has Authority` в обоих спавнерах.

### Спавн по строковому пути и кук

Ассеты Jelly не могут ссылаться на AllienTookMyStaff (`AssetReferenceRestrictions`), поэтому `ID_A_*` из Jelly загружают по строке: `MakeSoftClassPath("/Game/AllienTookMyStaff/ItemsS/ID_X.ID_X_C")` → `ToSoftClassReference` → `LoadClassAssetBlocking` → Cast to `LomInventoryItemDefinition` class.

**Кукер строку ссылкой не считает.** Если на ассет больше никто не ссылается (например, ID только что создан), он не попадёт в билд. В редакторе всё работает, а в билде загрузка вернёт пусто, Cast не пройдёт, и предмет молча не заспавнится. Поэтому `/Game/AllienTookMyStaff/ItemsS` добавлена в `DirectoriesToAlwaysCook` в `Config/DefaultGame.ini`. Новые ассеты, которые грузятся по строке из другой папки, добавляй туда же. Проверка: файл есть в `Saved/Cooked/Windows/LomCharacterSystem/Plugins/...` после кука.

Пример: сбитый замок двери. В `B_Pickupable_Door` при третьем ударе (ветка `Register Lock Impact` = true, только сервер) функция `SpawnBrokenLockPickup` спавнит `B_Pickupable` с `ID_A_Lock` в точке компонента `Lock` и даёт импульс назад, к ударившему. Падающий визуальный обломок из C++ `LockImpactComponent` убран. Статус на 2026-12-15: в PIE работает, в билде без `DirectoriesToAlwaysCook` предмет не появлялся; после правки ini билд не перепроверен.

## Кто симулирует предмет (владение)

Позицию рассылает **SmoothSync**: если `Owner` актора ведёт к PlayerController, отправляет этот клиент, иначе сервер.

- **Толкание телом.** `B_Grabbable.TakePushOwnership` (из `OnComponentHit`): сервер отдаёт владение толкающему удалённому игроку и через 3 с забирает обратно (`ReleaseTKOwnerDelayed`). Без этого клиент толкал свою копию, а SmoothSync телепортировал её назад — дрожь и откидывание.
- C++ `LomCharacterMovementComponent`: пока клиент толкает свой предмет (до 0.5 с, расхождение ≤ 150 см), сервер принимает позицию клиента, а не корректирует его. Для актёров с тегом `AcceptClientPush` — то же для серверных объектов.
- `CharacterMovement.PushForceFactor = 60000` у `CH_Allien` (было 700000 — предметы улетали).
- **Стоять на предмете.** Описано в разделе «Заморозка под ногами».
- **Двери** при толкании: владение отдаётся клиенту, клиент шлёт трансформ `ServerSetDoorTransform` (Run on Server, unreliable); через 3 с снова серверная физика. Заблокированные/на защёлке двери не отдаются.

## Обводка предмета (`ShowOutline_J`)

`GA_J_TraceOutline` вызывает у предмета `ShowOutline_J`. В `B_Pickupable` (EventGraph) это событие включает Custom Depth на `StaticMesh` и выбирает stencil по переменной актора `OutlineQualityTag` (GameplayTag, Replicated, категория Outline). Цвет по stencil рисует `M_Outline`.

`OutlineQualityTag` заполняется при спавне в `SetDataFromItemDef` (только на сервере, после `RollDNA`) из `ItemOutlineQulityTag` в `B_J_SpecificData` (раньше поле называлось `ItemQulityTag`). Чтобы сменить подсветку во время игры, задавай `OutlineQualityTag` **на сервере**: клиенты получат значение репликацией, и новый цвет появится при следующем наведении (уже показанная обводка сама не перекрашивается). `B_J_MissionComponent` и `B_J_SabotageTarget` по-прежнему читают `ItemOutlineQulityTag` из ItemDef, переменная актора на них не влияет. Статус на 2026-12-09: скомпилировано и сохранено, в PIE не проверено.

Порядок проверок: Commom → Rare → High|Priceless → Cart → Target → запасная ветка.

| Тег `ItemOutlineQulityTag` | Stencil |
|---|---|
| `Jelly.Items.OutlineQuality.Commom` | 1 |
| `Jelly.Items.OutlineQuality.Rare` | 2 |
| `Jelly.Items.OutlineQuality.High`, `Jelly.Items.OutlineQuality.Priceless` | 2 |
| `Jelly.Items.OutlineQuality.Cart` (`ID_A_Cart`, `ID_A_Cart1`) | 4 |
| `Jelly.Items.OutlineQuality.Target` (квестовая цель, ставится во время игры) | 5 |
| любое другое, в том числе пустое | 1 (запасная ветка) |

**Квестовые цели (stencil 5).** Тег Target в ItemDef не ставят: его выставляет на сервере `B_J_MissionComponent.MarkQuestTargets` при старте миссии через функцию предмета `MarkAsQuestTarget` (см. [Quests.md](Quests.md#подсветка-целей)). Цвет задаётся в `M_Outline_Inst` параметрами `LineColor_5` / `Color_5`. Параметр `LineColor_Target` к квестовым целям не относится: это цвет stencil 2, то есть Rare/High/Priceless. Статус на 2026-12-18: PIE-ok.

**High снят с предметов (2026-12-18).** Тег `OutlineQuality.High` был только у `ID_A_Book3`, `ID_A_GoldBar2`, `ID_A_MoneyDollars`. Теперь у них поле пустое: обводка stencil 1, и в выбор квеста «Один предмет» они не попадают. Ветка High в `ShowOutline_J` осталась на случай, если тег вернут.

Новую проверку ставь перед запасной веткой (в `else` последнего Branch), а не после записи другого stencil: так в 2026-12-09 проверка Cart стояла после ветки stencil 2 и тележка всегда получала 1. Дочерние классы не должны сами выставлять stencil после `Parent:ShowOutline_J`: `B_Pickupable_Cart` так перезаписывал его на 1, это убрано (2026-12-09, PIE-ok).

**`M_Outline` (`/Game/Allien`) различает stencil 1–5.** Цвет контура и цвет заливки выбирают две Custom-ноды `StencilPick5_Line` / `StencilPick5_Fill` (вход `S` = CustomStencil, `C1…C5` = цвета; stencil > 5 рисуется цветом 5, 0 не обводится).

| Stencil | Контур | Заливка |
|---|---|---|
| 1 | `LineColor_Friend` | `ColorFriend` |
| 2 | `LineColor_Target` | `ColorTarget` |
| 3 | `LineColor_Enemy` | `ColorEnemy` |
| 4 | `LineColor_4` | `Color_4` |
| 5 | `LineColor_5` | `Color_5` |

`M_Outline_Inst` переопределяет `LineColor_Friend` и `LineColor_Target` — меняй цвета там. В графе остались неподключённые `If_1`/`If_3` и параметр `Custom Stencil` (ни на что не влияют). Статус на 2026-12-09: сохранено, в PIE не проверено.

Раньше обрабатывались только Commom и Rare: предметы с High (`ID_A_Book3`, `ID_A_MoneyDollars`, `ID_A_GoldBar2`) вообще не обводились. Новое качество добавляй в эту же цепочку, иначе оно получит stencil 1. Статус на 2026-12-08: скомпилировано и сохранено, в PIE не проверено.

Если не обводится один конкретный предмет:
1. `ItemQulityTag` в `B_J_SpecificData`. У `ID_A_Apparatura2` там по ошибке стоит тег категории `Jelly.Items.Category.Clutter`.
2. Материал меша. **Полупрозрачный материал не пишет в Custom Depth**, пока у родительского материала не включён `Allow Custom Depth Writes` (в инстансе это не переопределить). Так было с очками: `MI_Glasses` переключён на Translucent, флаг включён в `Fantasy_Cozy_Furnitures/.../M_Standard` (2026-12-08). Обводятся только пиксели с непрозрачностью выше порога.
3. `IsLoot = false` → обводки нет (см. выше).
4. На уровне стоит не предмет, а StaticMeshActor или BP из паки с тем же мешем.

## Заморозка под ногами

Пока на предмете стоит игрок, у предмета выключена физика. Без этого предмет уезжает из-под ног, а сервер и клиент расходятся (коррекции, телепорты).

**Обнаружение (`CH_Allien`).** Работает там, где у капсулы срабатывает Hit: на сервере и у владеющего клиента.
- `OnComponentHit` капсулы → Cast в `B_Pickupable` → `HandleUnderFootHit(Item)`. Функция запоминает `LastPickupHitTime` и запускает таймер. Если низ капсулы выше центра bounds предмета, заморозка включается сразу (`SetStandingItem`). На `GetMovementBase` при ударе полагаться нельзя: в прыжке Hit приходит, пока персонаж ещё падает, и база пустая.
- Таймер `CheckStandingItem` (0.1 с, по имени функции) читает `GetMovementBaseActor`. Если это `B_Pickupable`, вызывает `SetStandingItem`, иначе `ClearStandingItem`. Через 1 с после последнего Hit таймер останавливается.
- Текущий предмет хранится в `AsBPickupableUnderFoot`. `ClearStandingItem` сначала вызывает `PlayerStopStanding`, потом обнуляет переменную. Геттер чистый и перечитывается, поэтому при обратном порядке Stop уходит в None и предмет остаётся замороженным.
- `StopUnderFootCheck` (таймер + Clear) вызывается в `OnCharacterDead` и `EndPlay`, иначе счётчик на предмете залипает.

**Предмет (`B_Pickupable`).**
- `PlayerStartStanding` обнуляет скорость. На сервере: счётчик `PlayerStandingItem` + 1, `bFrozenUnderFoot = true` (RepNotify → `SetSimulatePhysics(false)`), `CanGrab = false` (реплицируется). На клиенте только сразу выключает физику (предсказание).
- `PlayerStopStanding`. На сервере: счётчик − 1, на нуле `bFrozenUnderFoot = false`, `CanGrab = true`, `ReleaseTKOwnerDelayed`. Клиент включает физику, только если сервер уже разморозил, иначе ждёт RepNotify.

**C++.** `LomCharacterMovementComponent::ApplyImpactPhysicsForces` не толкает физический предмет, если удар сверху (`ImpactNormal.Z ≥ NoPushFromAboveNormalZ`, по умолчанию 0.7). Движок толкает по −ImpactNormal, то есть при приземлении вдавливал предмет в пол. Боковое толкание не изменилось, 0 выключает проверку.

**Мелкие предметы.** Предметы с наибольшим размером ≤ `SmallItemMaxSize` (40 см) игнорируют канал Pawn (`UpdatePawnCollision`): капсула проходит сквозь них, и встать на них нельзя.

**Провал мелких предметов сквозь пол.** Причина в коллизии пола, а не в заморозке. У полов `SM_building_floor_*` (`/Game/AllienTookMyStaff/Assets/Meshes_New/stylized_house/meshes/building/`) кроме 02, 03, 14 стоит `Use Complex As Simple`: физика сталкивается с треугольниками без толщины, и мелкий предмет, продавленный ниже поверхности, выталкивается вниз. У 04, 06, 08–13, 15 простой коллизии нет вовсе. Исправление: простая коллизия (коробки) и Collision Complexity = `Project Default`. Автоматическое convex-разбиение (8 оболочек) на этих плитах 20 см ломало коллизию для персонажа, поэтому было откачено. Коробки ставятся вручную.

Статус на 2026-12-08: BP сохранены, C++ собран. Заморозка и разморозка проверены в PIE (хост и клиент). Полы не исправлены.

## Звуки удара и скольжения

Оба звука запускаются из `OnComponentHit(StaticMesh)` в `B_Pickupable`. Общие блокировки: `bBlockSound` (охотник задел предмет — тишина 5 с) и `StartClosed`.

- **Удар:** `NormalImpulse > 100` и скорость > 20 → `DoOnce` → `PlayHitSound` → `PlayHitSoundMC` (`sfx_obj_drop`) + `MakeNoiseItem` (шум для ИИ). Повтор не чаще чем раз в 0.5 с.
- **Скольжение** (ветка `else` той же проверки) → `TryPlaySlideSound(Hit_ImpactNormal)`. Звук играет, если скорость вдоль поверхности `|v − n·(v·n)|` > `SlideMinSpeed` (50), `ImpactNormal.Z` > 0.5 (только пол, не стены), прошло больше `SlideSoundInterval` (0.35 с) и у предмета есть `PhysMaterial`. Затем `PlaySlideSound` → `PlaySlideSoundMC` (`sfx_obj_slide`). Шума для ИИ скольжение не создаёт.
- Оба MC-события: `PlayEventAttached` на StaticMesh, окклюзия (Visibility, 5 лучей), FMOD-параметр `Object_Material` = `SurfaceType` из `PhysMaterial` предмета.
- В FMOD оба события one-shot. Параметра скорости нет.
- **Громкость удара от силы** (режим `bScaleHitVolumeByDeltaV`, категория Sound|Hit, по умолчанию выключен → громкость 1.0). Порог срабатывания тот же. Перед `PlayHitSound` вызывается `GetHitVolume(NormalImpulse, HitComponent)`: Δv = `|NormalImpulse| / масса` (см/с), `MapRangeClamped(Δv, HitDeltaVMin 50, HitDeltaVMax 900, HitVolumeMin 0.25, HitVolumeMax 1.0)`. Δv, а не импульс — чтобы тяжёлые предметы не были всегда громкими. `Volume` идёт параметром через `PlayHitSound` → `PlayHitSoundMC` → FMOD `SetVolume` **после** `Play` (до `Play` экземпляра FMOD ещё нет, и `SetVolume` молча ничего не делает — в отличие от параметров, громкость плагин не запоминает). Параметры у RPC-событий добавлены вручную (MCP не умеет). Новые переменные выставлены в Class Defaults у `B_Pickupable_Cart`, `B_J_DNATank`, `B_J_SaboatgeUseItem`, `B_J_NewDNAVacuumPickup` (были 0 → был бы беззвучный удар). Статус 2026-12-15: сохранено, в PIE работает (громкость растёт с высотой падения).
- Скольжение рассчитано на то, что Chaos присылает Hit каждый кадр, пока предмет едет по полу. Если на каком-то предмете звука нет, это первое, что нужно проверить.
- Если звук скольжения у предмета играет без остановки, проверь Class Defaults его класса: `SlideMinSpeed` (50), `SlideSoundInterval` (0.35), `LastSlideSoundTime` (-100). У `B_Pickupable_Cart`, `B_J_DNATank` и `B_J_SaboatgeUseItem` все три были 0, и звук запускался каждый кадр при любом касании. 2026-12-15 значения выставлены. Эти классы создавались через MCP (`create` + `set_parent`), и переменные, добавленные в `B_Pickupable` позже, у них могут оказаться нулевыми.

Статус на 2026-12-14: скольжение добавлено и сохранено. Репликацию `PlaySlideSound`/`PlaySlideSoundMC` нужно выставить вручную, как у `PlayHitSound`/`PlayHitSoundMC` (через MCP флаги RPC не задаются). В PIE не проверено.

## Тележка `B_Pickupable_Cart`

Ящик, предметы внутри сохраняют физику (в стиле R.E.P.O.).

- Tick: поиск предметов внутри (повёрнутый box trace) → вошедшие получают владельца тележки (и CCD) → вышедшие отпускаются → `EnsureItemsOwner` (все предметы внутри принадлежат тому же, кто держит тележку; иначе предмет и ящик симулируются на разных машинах и проваливаются) → `ApplyGrip` (предметы «прилипают» к скорости ящика) → `ApplyUpright` (опционально, `bKeepUpright`).
- Настройки в категории **Cart**: `InsideOffset`, `InsideExtent`, `Grip`, `GripMinSpeed`, `bKeepUpright`, `UprightStrength`, `UprightDamping`.
- Предметы внутри получают массу `min(своя, ContainedItemMassKg)` (по умолчанию 1 кг, `RefreshContainedMass` → `B_Pickupable.UpdateContainedMass`); при выходе масса возвращается.
- `ID_A_Cart` и `ID_A_Cart1`: `Mass 900` (в покое тяжёлая, предметы её не опрокидывают), `TKMass 300` (в телекинезе легче). `ApplyItemPhysics` переключает массы при захвате и через ~1 с после отпускания. `PickupActorClass = B_Pickupable_Cart` у обоих, поэтому спавнер создаёт именно тележку (см. «Спавн предметов»).
- Скорость тележки в телекинезе задаёт `CartTKSpeedFactor` (категория Telekinesis) вместо множителя от массы. Сила телекинеза — ускорение (`AddForce`, `bAccelChange`), поэтому масса на скорость не влияет, только множитель. Менять значение нужно в **`CH_Allien`** (реальный класс игрока): у него своё значение, правка в `CH_Jelly_Player` до него не доходит (так 2026-12-14 в игре читался 0).
- `UprightTorque` (для `bKeepUpright`) прикладывает момент только при `IsSimulatingPhysics(StaticMesh)`: без этой проверки, пока физика ящика выключена (на нём стоит игрок и т. п.), в лог сыпалось «has to have 'Simulate Physics' enabled» (исправлено 2026-12-14).
- Тележка, капсулы DNA и предметы для саботажа исключены из главного квеста «Кража».

## Подводные камни

- `B_Pickupable` переопределяет `Event Hit` пустым узлом без вызова родителя → урон от удара из `B_Grabbable` (скорость > 300) для pickupable не работает.
- После создания дочернего BP через MCP (`create + set_parent`) значения CDO родителя **не наследуются** — сравни CDO и скопируй (например `CanGrab`, `DNAConfig`). Уже поставленные на уровень экземпляры нужно переставить.
- Визуальные компоненты на физическом предмете: ставь `collisionProfileName = NoCollision`, иначе предмет крутится от самоколлизии.
- **Триггеры блокируют выстрел охотника.** У канала `HunterShot` (`ECC_GameTraceChannel1`, `Config/DefaultEngine.ini`) ответ по умолчанию Block. В стандартных пресетах `OverlapAll`, `OverlapAllDynamic`, `Trigger` для него нет строки, поэтому скрытый триггер с таким пресетом останавливает трассу `GA_J_ShootGun`. Симптом: двери между охотником и игроком не видно, но урон не проходит. В логе сервера появляется `[HunterShot] HitActor=… | HitComponent=<триггер> | InitialOverlap=true`. Так было с выбитой дверью: охотник стоит в проёме, а ствол оказывается внутри `BoxDoor`. Этот триггер прикреплён к `Scene`, поэтому остаётся в проёме, даже когда дверь открыта. Фикс 2026-12-21: в `B_Pickupable_Door` у `BoxDoor` и `BoxLock` пресет Custom, прежние Overlap и `HunterShot = Overlap`; `_Twin` наследует (сохранено, в PIE не проверено). Новым триггерам, через которые охотник должен стрелять, ставь так же. То же касается канала `SpectatorCamera`.
