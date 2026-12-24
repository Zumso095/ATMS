# Gameplay Ability System в ATMS

Выбирай раздел по операции, которую меняешь. Для сетевого транспорта и локальной рассылки см. [соглашения команды](../Conventions.md#gameplay-messages-и-теги).

## ASC и срок жизни

Найди Ability System Component (ASC) через существующую ссылку или интерфейс. OwnerActor задаёт владельца в GAS, AvatarActor — представителя в мире. Для RPC отдельно важна owning connection актора. У нативного персонажа ATMS обе роли GAS выполняет сам персонаж. При смене аватара или источника данных проверь инициализацию actor info, отвязку UI от старого ASC и получение текущих значений с нового. [Архитектура ATMS](../Architecture.md#распределение-ответственности)

## Выдача, ввод и снятие

- Сервер выдаёт способности из `ULomAbilitySet`. Если выдачу предстоит снимать, сохрани её handles у получателя. В ATMS экземпляр экипировки хранит `FLomAbilitySetGrantedHandles`, который привязан к исходному ASC. При снятии освобождай только результаты этой выдачи. [Ability Set](../../../Source/LomCharacterSystem/AbilitySystem/LomAbilitySet.cpp) · [Экземпляр экипировки](../../../Source/LomCharacterSystem/Equipment/LomEquipmentItemInstance.cpp)
- Для способности от ввода используй существующий маршрут по тегу. `PressInputWithTag` находит spec и вызывает `TryActivateAbility`, `ReleaseInputWithTag` передаёт отпускание активной способности. Для активации игровым событием используй Gameplay Event и ожидаемый payload. Например, подбор предмета запускает `Jelly.Events.Item.Pickup`. Выбор машины, на которой событие поступит в ASC, входит в реализацию вызывающей стороны. [Ввод ASC](../../../Source/LomCharacterSystem/AbilitySystem/LomAbilitySystemComponent.cpp) · [Инвентарь](Inventory.md)
- При изменении экипировки проверь сценарий `Lom.Equipment.AbilitySetIsolation`: два игрока используют один набор, у одного два предмета, повторное снятие сохраняет чужую выдачу. [Тест проекта](../../../Source/LomCharacterSystem/Tests/LomAbilitySetTests.cpp)

### Телекинез Jelly на ЛКМ

[GA_J_Telekinetic_New](../../../Content/Jelly/Character/Ability/Telekinetic/GA_J_Telekinetic_New.uasset) наследует `ULomGameplayAbility_Telekinesis`. В лобби и игре обе способности удержания используют общий тег ввода из соответствующего AbilitySet. Здесь показаны текущие настройки проекта.

| GMD | PawnData | AbilitySet | Тег |
|---|---|---|---|
| `GMD_Allien_Lobby` | `PawnData_Allien_Player_Lobby` | `AbilitySet_AlleinPlayer_Lobby` | `InputTag.Fire` |
| `GMD_Allien_Game` | `PawnData_Allien_Player_Game` | `AbilitySet_AlleinPlayer_Game` | `Jelly.Input.StartTelekinetic` |

Для другого режима добавь `GA_J_Telekinetic_New` в AbilitySet персонажа один раз. Выбери тег действия из действующего InputConfig и проверь привязку этого действия в Enhanced Input. Не выдавай одновременно родительский класс и Blueprint. Для старых целей оставь в наборе `GA_J_Telekinetic`, для заряженного броска — `GA_J_ThrowItem`.

`PressInputWithTag` сверяет входной тег с выдачей способности. При подходящей цели `Shared Physics` ввод получает новый захват, при остальных целях действуют обычные правила ASC. На отпускание реагирует получатель нажатия, даже если прицел сместился. Вне диагностического режима компонент устанавливается по фактической выдаче, включая позднее появление персонажа или способности. Имена GMD, персонажа и тег ввода можно менять. Нужны управляемая игроком пешка и ASC с этим аватаром. Выдачу от экипировки с `SourceObject` компонент пропускает.

В Class Defaults новой способности редактируются теги GAS, эффекты и параметры прицеливания. [Правила удержания и проверки](TK01.md#подключение-в-игре-и-pie) относятся к обычным предметам мира.

`GA_J_Telekinetic` и `GA_J_Telekinetic_New` используют один `GE_Telekinetic` на время подтверждённого захвата. Этот эффект выдаёт `Jelly.Ability.Telekinetic`, `Jelly.Effects.BlockManaRegen` и запускает `GameplayCue.Telekinetic`. Дублирование двух последних тегов в `ActivationOwnedTags` приводит к конфликту режимов репликации `Count to Owner` и `None`. После отпускания отдельный `GE_J_BlockManaRegen` может продолжать задержку регенерации на оставшееся время. Не снимай чужие эффекты при завершении ТК.

## Выполнение и отмена

Проверяй настройки изменяемой GA. В конструкторе `ULomGameplayAbility` заданы `LocalPredicted`, `InstancedPerActor` и `ReplicateNo`. Дочерняя способность может выбрать другие значения. [Базовая способность](../../../Source/LomCharacterSystem/AbilitySystem/Ability/LomGameplayAbility.cpp)

| Net Execution Policy | Где выполняется способность |
|---|---|
| Local Only | На стороне, локально управляющей актором. Это может быть и сервер. |
| Local Predicted | Управляющий клиент начинает действие до подтверждения. Окончательный результат определяет сервер. |
| Server Only | На сервере. Другим экземплярам результат доставляется механизмом соответствующего состояния или эффекта. |
| Server Initiated | Стартует на сервере и выполняется также у управляющего клиента, если он есть. Визуал у остальных игроков проверяй отдельно. |

Instancing Policy задаёт срок жизни экземпляра GA. При повторной активации проверь, какие поля могут сохраниться или быть перезаписаны. Replication Policy относится к репликации самого экземпляра способности. Режим репликации **ASC** (`Full`, `Mixed`, `Minimal`) задаёт, каким получателям передаются подробности активных Gameplay Effects. При его изменении проверь отдельно владельца и наблюдателя. [Политики выполнения UE 5.9](https://dev.epicgames.com/documentation/unreal-engine/API/Plugins/GameplayAbilities/EGameplayAbilityNetExecutionPoli-?application_version=5.9)

Для ожидания ввода, цели или монтажа используй подходящий Ability Task. Проследи успешное завершение, отмену и отказ в активации. Если способность успела поставить свой таймер, подписку или блокировку, у этих действий должен быть соответствующий путь очистки. Учитывай автоматическое завершение задач при окончании GA.

## Эффекты, атрибуты и предсказание

- Стоимость проверяй в `CheckCost` и списывай через `ApplyCost`; базовая GA ATMS расширяет их через `CustomCosts`. Для перезарядки проверь отдельный cooldown Gameplay Effect и его теги. Gameplay Tags выражают требования и блокировки, Gameplay Effects меняют атрибуты и накладывают статусы, Gameplay Cues воспроизводят визуальную или звуковую реакцию. UI получает значения из локального представления ASC и отправляет команду по существующему пути активации. [Базовая GA](../../../Source/LomCharacterSystem/AbilitySystem/Ability/LomGameplayAbility.cpp)
- Для изменения здоровья проверь обработку и ограничения значения в `UHealthAttributeSet`. При репликации атрибута сохрани связку уведомления GAS и свойства (`GAMEPLAYATTRIBUTE_REPNOTIFY`, `REPNOTIFY_Always` для соответствующих атрибутов). [HealthAttributeSet.cpp](../../../Source/LomCharacterSystem/AbilitySystem/Attribute/HealthAttributeSet.cpp)
- Когда клиент предсказывает действие, используй контекст prediction key GAS. Проверяй присланные target data на сервере по правилам способности. Поддержка коррекции зависит от операции: GAS умеет согласовать предсказанную дельту атрибута, а расчёт урона через метаатрибут и произвольные побочные действия требуют отдельного рассмотрения. Для отказа проверь фактический остаток ресурса, теги и завершение временного визуала. [Механизм предсказания UE 5.9](https://dev.epicgames.com/documentation/unreal-engine/API/Plugins/GameplayAbilities/FPredictionKey?application_version=5.9)
- **Периодический эффект повторяет свой Gameplay Cue.** У Gameplay Effect с `Period > 0` его `GameplayCues` срабатывают заново на каждом периоде, а при `Infinite` это продолжается бесконечно. Если стакинга нет (`StackingType = None`), каждое новое применение добавляет ещё один экземпляр. Эффект, который нужен только для звука или вспышки, делай `Instant` и без модификаторов. Пример (проверено в PIE 2026-12-18): `GA_J_ShootGun` при каждом выстреле накладывает на самого hunter `GE_J_ShotGunDamage1` с cue `GameplayCue.Weapon.ShotGunFire`. Когда этот эффект сделали `Infinite`, `Period 1`, `Health −1`, после первого выстрела звук и вспышка стали повторяться каждую секунду и накапливаться, а hunter наносил урон сам себе. Урон по цели идёт через отдельный `GE_J_ShotGunDamage`.
- **`GA_J_ShootGun` без сокета `Rocket`.** Ветка проверки `DoesSocketExist "Rocket"` не имеет пути «иначе». Если у меша hunter нет этого сокета, способность не вызывает `EndAbility`, и задача `STT_UseGameplayAbility` (ждёт сообщение `Jelly.AI.Action.EndAbility`) зависает в `UseShotgun`. Состояние на 2026-12-18, не исправлено.
