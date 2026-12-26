# Физические предметы: B_Pickupable, толкание, тележка

См. также: [Telekinesis.md](Telekinesis.md) (захват и бросок), [DNA.md](DNA.md) (DNA предметов).

## Иерархия

`B_Grabbable` → `/Game/Jelly/Items/Base/B_Pickupable` → дочерние (`B_Pickupable_Cart`, `B_J_DNATank`, `B_J_SaboatgeUseItem`, `B_J_NewDNAVacuumPickup`, …).
Двери `B_Pickupable_Door` (+ `_Twin`) — **не** наследники, это отдельный Actor на PhysicsConstraint.

Данные предмета берутся из ItemDefinition (`ID_A_*` в `/Game/AllienTookMyStaff/ItemsS`, `ID_J_*` в `/Game/Jelly/Items`), фрагмент `B_J_SpecificData`: `ItemName`, `Tags` (категории `Jelly.Items.Category.*`, локации), `ItemQulityTag`, `Price`, `IsLoot`, `IsAddable`, `DNATypes`, физика.

## Выбор телекинеза в ID

Открой `ID_A_*` или `ID_J_*` и выбери **Class Defaults → Telekinesis → Telekinesis Mode**. Поле объявлено в [LomInventoryItemDefinition.h](../../../Source/LomCharacterSystem/Inventory/LomInventoryItemDefinition.h) и действует для всех экземпляров этого ID.

| Режим | Что происходит при захвате |
|---|---|
| **Shared Physics** (по умолчанию) | Совместный ТК для [лута, тележек, гаджетов](TK01.md#tk09-для-предметов-уровня), резервуара ДНК, предмета саботажа и нового пылесоса. Подходят `B_Pickupable` и его наследники, если в ID заданы `Mass` и `TKMass` больше нуля. |
| **Legacy (old telekinesis)** | Предмет остаётся у старой способности Jelly: держит один игрок, силу прикладывает сервер. До 24.12.2026 режим назывался Legacy (Smooth Sync), значение в ID то же. |
| **Disabled** | Обе системы ТК пропускают предмет. Сохраняются обычная физика, сетевая синхронизация и правила подбора в инвентарь. |

В `GA_J_Telekinetic` функция `FindTKTarget` проверяет режим при прямом попадании и при поиске цели для автоприцела. На сервере `ServerTrace` повторяет проверку перед `StartTelekenetic`. Для объектов без ID, например дверей, действуют их обычные правила.

**Вес в руках.** Обычный предмет любого веса поднимает один игрок, но чем больше `TKMass`, тем он медленнее. Вдвоём намного легче ([формула](TK01.md#вес-и-сложение-сил)).

**Тяжёлый в покое, лёгкий в руках.** Адаптер по-прежнему сравнивает массу покоя и массу в руках по порогу 40 кг на игрока. Если предмет с `IsLoot = false` в покое требует больше игроков, чем при захвате, адаптер оставляет его на старом ТК. Так было с аптечкой `ID_J_Medkit` (200 и 1 кг). С 24.12.2026 она весит 2 кг и работает на совместном ТК.

Для сравнения сделай две копии `ID_A_Lock` или `ID_A_MetalBox`. Дубликат наследует режим исходника. Оставь у оригинала **Shared Physics**, у копий выбери **Legacy (old telekinesis)** и **Disabled**. Скомпилируй и сохрани копии, назначь три разных ID в `InventoryItemDef` трёх `B_Pickupable` и заново запусти PIE. Разнеси предметы, чтобы автоприцел не выбрал соседа. Менять массу и фрагменты для такого сравнения не нужно.

## Физика из ItemDefinition

- `B_J_SpecificData`: в покое `Mass 200 / LinearDamping 2 / AnagullrDamping 5` (опечатка в имени сохранена), в телекинезе `TKMass 200 / TKLinearDamping 10 / TKAngularDamping 18`.
- `B_Pickupable.ApplyItemPhysics(TK)` применяет нужный набор; значение `<= 0` → запасное (те же цифры). Совместный ТК так же подставляет демпфирование, если в ID стоит 0 (все гаджеты). Масса 0 для него ошибка: предмет останется на старом ТК. Гаджеты и аптечка весят 2 кг.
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

**Меш по умолчанию = None.** Клиент получает меш через `OnRep_BaseMesh` → `ApplyMesh` (`AsyncLoadAsset`). Физика включается только после установки меша. Предметы приходят на клиент за много кадров. Раньше по умолчанию у `StaticMesh` стояла сфера движка диаметром 1 м с коллизией `BlockAllDynamic`, и она выталкивала уже упавших соседей. У клиента предметы разлетались, а на сервере лежали ровно. Клиент не исправлялся сам: прежний плагин SmoothSync не слал позицию спящего предмета. 2026-12-08 сфера заменена на None. Не возвращай сферу в компонент: без меша предмет просто невидим. Статус на 2026-12-08: проверено в PIE (Listen Server + клиент) вместе с `Switch Has Authority` в обоих спавнерах.

### Спавн по строковому пути и кук

Ассеты Jelly не могут ссылаться на AllienTookMyStaff (`AssetReferenceRestrictions`), поэтому `ID_A_*` из Jelly загружают по строке: `MakeSoftClassPath("/Game/AllienTookMyStaff/ItemsS/ID_X.ID_X_C")` → `ToSoftClassReference` → `LoadClassAssetBlocking` → Cast to `LomInventoryItemDefinition` class.

**Кукер строку ссылкой не считает.** Если на ассет больше никто не ссылается (например, ID только что создан), он не попадёт в билд. В редакторе всё работает, а в билде загрузка вернёт пусто, Cast не пройдёт, и предмет молча не заспавнится. Поэтому `/Game/AllienTookMyStaff/ItemsS` добавлена в `DirectoriesToAlwaysCook` в `Config/DefaultGame.ini`. Новые ассеты, которые грузятся по строке из другой папки, добавляй туда же. Проверка: файл есть в `Saved/Cooked/Windows/LomCharacterSystem/Plugins/...` после кука.

Пример: сбитый замок двери. В `B_Pickupable_Door` при третьем ударе (ветка `Register Lock Impact` = true, только сервер) функция `SpawnBrokenLockPickup` спавнит `B_Pickupable` с `ID_A_Lock` в точке компонента `Lock` и даёт импульс назад, к ударившему. Падающий визуальный обломок из C++ `LockImpactComponent` убран. Статус на 2026-12-15: в PIE работает, в билде без `DirectoriesToAlwaysCook` предмет не появлялся; после правки ini билд не перепроверен.

## Кто симулирует предмет (владение)

**Отдельный тест TK04.** В [лобби Jelly](TK01.md#пилот-с-gas-в-лобби-jelly) команда `Lom.JellyTK.Start lock` создаёт один `B_Pickupable` и до `FinishSpawning` задаёт `InventoryItemDef = ID_A_Lock`. [Адаптер](../../../Source/LomCharacterSystem/Telekinesis/LomTKPickupAdapter.cpp) ждёт загрузки `SM_Lock`, отключает старый захват через `CanGrab`, включает штатную репликацию движения актора и CCD. Все силы получает физический корень самого замка. Вспомогательное тело TK не симулирует второй меш. В пилоте замок игнорирует столкновения с пешками. Команда `Lom.JellyTK.Stop` удаляет тестовый экземпляр. Ниже описаны обычные предметы.

В `B_Pickupable` и `B_Pickupable_Cart` захват, столкновение, наступание и сход с предмета сохраняют `Owner=None`. Сервер симулирует движение. Во всех режимах движение передаёт Unreal: у `B_Grabbable` и `B_Pickupable` включён `Replicate Movement`. В `Shared Physics` к этому добавлено клиентское сглаживание. Его нет у резервуара ДНК и нового пылесоса: сглаженная копия показывает только корневой меш, и жидкость с надписью отставали бы от корпуса. `TK_Owner` хранит участника старого захвата и не определяет сетевое владение.

- **Толкание телом.** На обычном предмете и тележке `B_Grabbable.TakePushOwnership` не должен назначать владельца. После столкновения проверяй `GetOwner()` на сервере и обеих копиях, в том числе сразу после `PlayerStopStanding`.
- В `LomCharacterMovementComponent` есть отдельное послабление для движения персонажа при толкании и для акторов с тегом `AcceptClientPush`. Наличие этого условия не означает, что предмет передаётся клиенту.
- `CharacterMovement.PushForceFactor = 60000` у `CH_Allien` (было 700000 — предметы улетали).
- **Стоять на предмете.** Описано в разделе «Заморозка под ногами».
- **Двери** владельца не меняют. Дверь двигает сервер, угол и скорость рассылает [LomDoorSyncComponent](Telekinesis.md#двери-кто-двигает-телекинез-щеколда-и-замок).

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
- `PlayerStopStanding` уменьшает счётчик на сервере. Когда он равен нулю, сервер снимает `bFrozenUnderFoot` и возвращает `CanGrab` без передачи `Owner`. Клиент ждёт `RepNotify`, если сервер ещё не снял заморозку.

**C++.** `LomCharacterMovementComponent::ApplyImpactPhysicsForces` не толкает физический предмет, если удар сверху (`ImpactNormal.Z ≥ NoPushFromAboveNormalZ`, по умолчанию 0.7). Движок толкает по −ImpactNormal, то есть при приземлении вдавливал предмет в пол. Боковое толкание не изменилось, 0 выключает проверку.

**Мелкие предметы.** Предметы с наибольшим размером ≤ `SmallItemMaxSize` (40 см) игнорируют канал Pawn (`UpdatePawnCollision`): капсула проходит сквозь них, и встать на них нельзя.

**Провал мелких предметов сквозь пол.** Причина в коллизии пола, а не в заморозке. У полов `SM_building_floor_*` (`/Game/AllienTookMyStaff/Assets/Meshes_New/stylized_house/meshes/building/`) кроме 02, 03, 14 стоит `Use Complex As Simple`: физика сталкивается с треугольниками без толщины, и мелкий предмет, продавленный ниже поверхности, выталкивается вниз. У 04, 06, 08–13, 15 простой коллизии нет вовсе. Исправление: простая коллизия (коробки) и Collision Complexity = `Project Default`. Автоматическое convex-разбиение (8 оболочек) на этих плитах 20 см ломало коллизию для персонажа, поэтому было откачено. Коробки ставятся вручную.

Статус на 2026-12-08: BP сохранены, C++ собран. Заморозка и разморозка проверены в PIE (хост и клиент). Полы не исправлены.

## Звуки удара и скольжения

Оба звука запускаются из `OnComponentHit(StaticMesh)` в `B_Pickupable`. Общие блокировки: `bBlockSound` (охотник задел предмет — тишина 5 с) и `StartClosed`.

Перед проверкой импульса, `DoOnce` и `TryPlaySlideSound` общий граф вызывает `ULomTKPickupLibrary::IsPickupSoundSource`. Предмет без сетевого владельца обрабатывает сервер. Если у предмета есть действующее соединение с удалённым владельцем, звук запрашивает только локальная копия этого игрока. Это относится и к тележке. Копии наблюдателей не отправляют серверу звуковые RPC. Ради звука передавать владение предметом не требуется.

- **Удар:** `NormalImpulse > 100` и скорость > 20 → `DoOnce` → `PlayHitSound` → `PlayHitSoundMC` (`sfx_obj_drop`) + `MakeNoiseItem` (шум для ИИ). Повтор не чаще чем раз в 0.5 с.
- **Скольжение** (ветка `else` той же проверки) → `TryPlaySlideSound(Hit_ImpactNormal)`. Звук играет, если скорость вдоль поверхности `|v − n·(v·n)|` > `SlideMinSpeed` (50), `ImpactNormal.Z` > 0.5 (только пол, не стены), прошло больше `SlideSoundInterval` (0.35 с) и у предмета есть `PhysMaterial`. Затем `PlaySlideSound` → `PlaySlideSoundMC` (`sfx_obj_slide`). Шума для ИИ скольжение не создаёт.
- Оба MC-события: `PlayEventAttached` на StaticMesh, окклюзия (Visibility, 5 лучей), FMOD-параметр `Object_Material` = `SurfaceType` из `PhysMaterial` предмета.
- В FMOD оба события one-shot. Параметра скорости нет.
- **Громкость удара от силы** (режим `bScaleHitVolumeByDeltaV`, категория Sound|Hit, по умолчанию выключен → громкость 1.0). Порог срабатывания тот же. Перед `PlayHitSound` вызывается `GetHitVolume(NormalImpulse, HitComponent)`: Δv = `|NormalImpulse| / масса` (см/с), `MapRangeClamped(Δv, HitDeltaVMin 50, HitDeltaVMax 900, HitVolumeMin 0.25, HitVolumeMax 1.0)`. Δv, а не импульс — чтобы тяжёлые предметы не были всегда громкими. `Volume` идёт параметром через `PlayHitSound` → `PlayHitSoundMC` → FMOD `SetVolume` **после** `Play` (до `Play` экземпляра FMOD ещё нет, и `SetVolume` молча ничего не делает — в отличие от параметров, громкость плагин не запоминает). Параметры у RPC-событий добавлены вручную (MCP не умеет). Новые переменные выставлены в Class Defaults у `B_Pickupable_Cart`, `B_J_DNATank`, `B_J_SaboatgeUseItem`, `B_J_NewDNAVacuumPickup` (были 0 → был бы беззвучный удар). Статус 2026-12-15: сохранено, в PIE работает (громкость растёт с высотой падения).
- Скольжение рассчитано на то, что Chaos присылает Hit каждый кадр, пока предмет едет по полу. Если на каком-то предмете звука нет, это первое, что нужно проверить.
- Если звук скольжения у предмета играет без остановки, проверь Class Defaults его класса: `SlideMinSpeed` (50), `SlideSoundInterval` (0.35), `LastSlideSoundTime` (-100). У `B_Pickupable_Cart`, `B_J_DNATank` и `B_J_SaboatgeUseItem` все три были 0, и звук запускался каждый кадр при любом касании. 2026-12-15 значения выставлены. Эти классы создавались через MCP (`create` + `set_parent`), и переменные, добавленные в `B_Pickupable` позже, у них могут оказаться нулевыми.

На 24.12.2026 у `PlayHitSound` и `PlaySlideSound` через MCP подтверждён режим `RunOnServer`, у обоих событий `MC` подтверждён `Multicast`. Все четыре события надёжные. При регрессии проверь в логах обе ветки, особенно `No owning connection` после броска клиентом.

## Тележка `B_Pickupable_Cart`

Для сравнения режимов сделай копию `ID_A_Cart` с **Legacy (old telekinesis)**, сохрани в ней `PickupActorClass = B_Pickupable_Cart` и назначь два разных ID двум тележкам. Перезапусти PIE. Смена `IsLoot` для сравнения не требуется. У `ID_A_Cart` он выключен, у `ID_A_Cart1` включён.

В **Shared Physics** тележка остаётся у сервера. Для настройки подъёма измени `TKMass` во фрагменте `B_J_SpecificData` своего ID, скомпилируй и сохрани ID, затем перезапусти PIE. Поле `Mass` задаёт массу в покое.

| `TKMass` | Один игрок | Два игрока | Один игрок отпустил после совместного подъёма |
|---|---|---|---|
| До 40 кг включительно | Может поднять | Могут поднять | Второй продолжает держать в воздухе |
| Свыше 40 кг | Тянет по поверхности | Могут поднять | Тележка опускается, затем её снова можно тянуть |

С первого захвата действуют масса и демпфирование ТК из ID. Последний игрок отпускает тележку, и возвращается профиль покоя. Для броска тележки любого веса нужны два голоса. В режиме **Disabled** захват запрещён обеим способностям.

В `Shared Physics` Blueprint тележки находит предметы в объёме `ScanInside`. [Серверный адаптер](../../../Source/LomCharacterSystem/Telekinesis/LomTKPickupAdapter.cpp) фиксирует груз относительно тележки и реплицирует положение и ориентацию. Уложенный груз не добавляет нагрузку к подъёму и не раскачивает тележку.

- При извлечении предмета адаптер освобождает его, возвращает коллизию и физическую симуляцию. При повторном захвате проверь, что второй предмет остаётся на месте, а извлечённый предмет снова двигается самостоятельно.
- Настройки в категории **Cart**: `InsideOffset`, `InsideExtent`, `Grip`, `GripMinSpeed`, `bKeepUpright`, `UprightStrength`, `UprightDamping`.
- У старого пути есть ограничение массы груза `ContainedItemMassKg`. Для закреплённого груза `Shared Physics` оно не определяет порог подъёма тележки. Сценарии проверки перечислены в [TK01](TK01.md#tk09-для-предметов-уровня).
- `ID_A_Cart` и `ID_A_Cart1` могут иметь разные профили. В **Legacy** массу переключает `ApplyItemPhysics` с задержкой около секунды после отпускания. В **Shared Physics** профиль переключает `ALomTelekinesisBody`.
- В **Legacy** скорость тележки задаёт `CartTKSpeedFactor` в **`CH_Allien`**. В **Shared Physics** скорость тяги зависит от профиля массы и количества игроков.
- `UprightTorque` (для `bKeepUpright`) прикладывает момент только при `IsSimulatingPhysics(StaticMesh)`: без этой проверки, пока физика ящика выключена (на нём стоит игрок и т. п.), в лог сыпалось «has to have 'Simulate Physics' enabled» (исправлено 2026-12-14).
- Тележка, капсулы DNA и предметы для саботажа исключены из главного квеста «Кража».

## Подводные камни

- `B_Pickupable` переопределяет `Event Hit` пустым узлом без вызова родителя → урон от удара из `B_Grabbable` (скорость > 300) для pickupable не работает.
- После создания дочернего BP через MCP (`create + set_parent`) значения CDO родителя **не наследуются** — сравни CDO и скопируй (например `CanGrab`, `DNAConfig`). Уже поставленные на уровень экземпляры нужно переставить.
- Визуальные компоненты на физическом предмете: ставь `collisionProfileName = NoCollision`, иначе предмет крутится от самоколлизии.
- **Триггеры блокируют выстрел охотника.** У канала `HunterShot` (`ECC_GameTraceChannel1`, `Config/DefaultEngine.ini`) ответ по умолчанию Block. В стандартных пресетах `OverlapAll`, `OverlapAllDynamic`, `Trigger` для него нет строки, поэтому скрытый триггер с таким пресетом останавливает трассу `GA_J_ShootGun`. Симптом: двери между охотником и игроком не видно, но урон не проходит. В логе сервера появляется `[HunterShot] HitActor=… | HitComponent=<триггер> | InitialOverlap=true`. Так было с выбитой дверью: охотник стоит в проёме, а ствол оказывается внутри `BoxDoor`. Этот триггер прикреплён к `Scene`, поэтому остаётся в проёме, даже когда дверь открыта. Фикс 2026-12-21: в `B_Pickupable_Door` у `BoxDoor` и `BoxLock` пресет Custom, прежние Overlap и `HunterShot = Overlap`; `_Twin` наследует (сохранено, в PIE не проверено). Новым триггерам, через которые охотник должен стрелять, ставь так же. То же касается канала `SpectatorCamera`.
