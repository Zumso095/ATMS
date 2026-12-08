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
2. Главный тип берётся из **`/Jelly/Items/DNA/DA_J_DNAConfig`**: первое правило (`ST_J_DNARule {Tag, PrimaryDNA, Gate}`), чей `Tag` есть в тегах предмета. Порядок строк = приоритет.
3. Главный тип: `rand(ceil(P × PrimaryMinFactor) .. P)`.
4. Второстепенные типы (остальные из `DNATypes`) перемешиваются и получают ранг 0, 1, 2… Тип ранга `i`: `rand(0 .. floor(P × SecondaryMaxFactors[i]))`. Если типов больше, чем элементов массива, берётся последний элемент. Если массив пустой — старое общее `SecondaryMaxFactor`. Сейчас `PrimaryMinFactor = 0.55`, `SecondaryMaxFactors = [0.2, 0.15, 0.1]`.
5. **Gate**: для категорий с порогом (Tools, Decor, Clutter и т. д.) неглавные типы меньше порога обнуляются. Главный тип не обнуляется.
6. **Округление** (после порога): если `DNARoundStep > 0` (сейчас 50), каждое значение (главный + второстепенные) округляется вверх до кратного шагу: `ceil(X / Step) × Step` (130 → 150, 7 → 50, 0 остаётся 0). `DNARoundStep = 0` выключает округление.

Источник таблицы правил — гугл-таблица дизайнера «Теги и главный DNA». Отладка: актор `B_J_DNADebug` на уровне, клавиша X — сводка DNA по всем предметам.

## Сканер

`/Jelly/Items/Gadgets/Scanner/B_J_Scanner` + `GA_J_Scanner`.

- После завершённого скана: `item.MarkScanned` (флаг `bScanned`, RepNotify → наложенный материал `OverlAyMatAfterScan`, виден всем), broadcast `Jelly.Message.Action.ItemScanned` (используют квесты и туториал), `ScanCompleteRPC` (полоса прогресса на меше сканера через Custom Primitive Data).
- `bScanned` сбрасывается, когда DNA предмета становится 0.
- Окно DNA при взгляде на просканированный предмет: `CH_Allien.ScanInfoWidget` (класс `/Jelly/UI/Scanner/WBP_ItemDNAWidget`) показывается **локально**, обновление по таймеру 0.2 с (`SetScanFocus` / `RefreshScanInfo`). Если персонаж больше не `IsLocallyControlled` (смерть → наблюдатель) или предмет уничтожен, `RefreshScanInfo` сам вызывает `ClearScanFocus`: таймер останавливается, виджет прячется. Иначе после смерти с предметом в руке виджет висел над выпавшим предметом.
- Сетевые флаги: `StartScanningServer` = Server, `StartScanningRPC` = Multicast, `StopScanning` = Server, `ScanCompleteRPC` = Multicast Reliable.

## Новый DNA-пылесос

`/Jelly/Items/Gadgets/NewDNAVacuum`. Старый пылесос (`B_J_DNAVacuum`, `GA_J_DNAVacuum`) не трогали.

- `ID_J_NewDNAVacuum` → `EID_J_NewDNAVacuum` → `AbilitySet_J_NewDNAVacuum`: `GA_J_NewDNAVacuum` (огонь — всасывание), `GA_J_NewDNAVacuum_Eject` (R — выброс капсулы).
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
