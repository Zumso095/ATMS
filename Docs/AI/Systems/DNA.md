# DNA, сканер и DNA-пылесос

## Типы DNA

Теги `Jelly.DNA.{Human, Mammal, Bird, Plant, Unknown}` (Unknown раньше назывался Unidentified, редиректы в ini; переменная в BP всё ещё `DNAUnidentified`).

## Где хранится DNA предмета

- `B_Pickupable`: реплицируемые int `DNAHuman / DNAMammal / DNABird / DNAPlant / DNAUnidentified` + `PrimaryDNA` (тег). Функции `GetDNAAmount(Tag)`, `SetDNAAmount(Tag, Amount)` (≥ 0).
- `B_J_SpecificData.DNATypes` — какие типы DNA вообще могут быть у предмета. Пусто → DNA нет.
- В инвентаре DNA лежит в tag stacks экземпляра (`Jelly.DNA.*`) и копируется при подборе/выбрасывании.

## Как DNA генерируется (только сервер)

`RollDNA` вызывается в `SetDataFromItemDef` после установки цены.

1. Цена `P = Price + PriceModifier` (модификатор только для `IsLoot`).
2. Главный тип берётся из **`/Game/Jelly/Items/DNA/DA_J_DNAConfig`**: первое правило (`ST_J_DNARule {Tag, PrimaryDNA, Gate}`), чей `Tag` есть в тегах предмета. Порядок строк = приоритет.
3. Главный тип: `rand(ceil(P × PrimaryMinFactor) .. P)`. Остальные типы из `DNATypes`: `rand(0 .. floor(P × SecondaryMaxFactor))`.
4. **Gate**: для категорий с порогом (Tools, Decor, Clutter и т. д.) неглавные типы меньше порога обнуляются. Главный тип не обнуляется.

Источник таблицы правил — гугл-таблица дизайнера «Теги и главный DNA». Отладка: актор `B_J_DNADebug` на уровне, клавиша X — сводка DNA по всем предметам.

## Сканер

`/Game/Jelly/Items/Gadgets/Scanner/B_J_Scanner` + `GA_J_Scanner`.

- После завершённого скана: `item.MarkScanned` (флаг `bScanned`, RepNotify → наложенный материал `OverlAyMatAfterScan`, виден всем), broadcast `Jelly.Message.Action.ItemScanned` (используют квесты и туториал), `ScanCompleteRPC` (полоса прогресса на меше сканера через Custom Primitive Data).
- `bScanned` сбрасывается, когда DNA предмета становится 0.
- Окно DNA при взгляде на просканированный предмет: `CH_Allien.ScanInfoWidget` (класс `/Game/Jelly/UI/Scanner/WBP_ItemDNAWidget`) показывается **локально**, обновление по таймеру 0.2 с (`SetScanFocus` / `RefreshScanInfo`). Если персонаж больше не `IsLocallyControlled` (смерть → наблюдатель) или предмет уничтожен, `RefreshScanInfo` сам вызывает `ClearScanFocus`: таймер останавливается, виджет прячется. Иначе после смерти с предметом в руке виджет висел над выпавшим предметом.
- Сетевые флаги: `StartScanningServer` = Server, `StartScanningRPC` = Multicast, `StopScanning` = Server, `ScanCompleteRPC` = Multicast Reliable.

## Новый DNA-пылесос

`/Game/Jelly/Items/Gadgets/NewDNAVacuum`. Старый пылесос (`B_J_DNAVacuum`, `GA_J_DNAVacuum`) не трогали.

- `ID_J_NewDNAVacuum` → `EID_J_NewDNAVacuum` → `AbilitySet_J_NewDNAVacuum`: `GA_J_NewDNAVacuum` (огонь — всасывание), `GA_J_NewDNAVacuum_Eject` (R — выброс капсулы), `GA_J_NewDNAVacuum_SelectDNA` (колесо — выбор типа DNA).
- Колесо: `/Game/Jelly/Input/IA_ScrollDNA` (Axis1D, `MouseWheelAxis` в `IM_Jelly_Test`, bConsumeInput = false) → тег `Jelly.Input.ScrollDNA` в `ltInputConfing_Jelly`. Абилка LocalOnly: направление берёт из `WasInputKeyJustPressed` (вверх = −1, вниз = +1) и вызывает `B_J_NewDNAVacuum.CycleSelection`; на сервер выбор уходит через `ServerSelect*`. Своих InputKey-событий и EnableInput у пылесоса больше нет.
- **Источник правды — tag stacks экземпляра:** `Jelly.Items.Ammo` = число капсул (как заряды Snap, старт 3), `Jelly.DNA.<Type>` = содержимое текущей капсулы (ёмкость 200). Актор `B_J_NewDNAVacuum` только отображает (RepNotify → `UpdateVisuals`).
- Капсула фиксируется на типе первого всосанного DNA. Колесо мыши выбирает тип, пока капсула пустая. Сосёт только просканированные предметы.
- Выброс спавнит `B_J_DNATank` (child `B_Pickupable`) с DNA внутри — его можно сдать как предмет. Пустую капсулу выбросить нельзя.
- Окно выбора типа: `WBP_J_VacuumDNASelect` (копия `WBP_ItemDNAWidget` с рамкой выбора); пока пылесос наведён, окно сканера персонажа скрывается.
- Выброшенный пылесос — актор `B_J_NewDNAVacuumPickup` (через `PickupActorClass` в ID), показывает капсулы.
- Заражение (`InfectionAmount`) — заглушка, всегда 0.

## Подводные камни

- Data Asset, созданный в текущей сессии редактора, приходит на клиенты PIE как None — перезапусти редактор (см. [Conventions.md](../Conventions.md)).
- `B_Pickupable` бросает DNA в BeginPlay после `Delay 0` — если задаёшь DNA сам при спавне (как `B_J_DNATank.InitTank`), делай это позже (таймер 0.3 с).
- Флаги RPC пяти событий `ServerSelect*` у пылесоса ставятся руками: Run on Server, Reliable.
