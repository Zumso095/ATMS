# Воскрешение товарища

## Назначение

Живой игрок держит E над телом погибшего, и через `ReviveTime` секунд тот возвращается в игру. Пока идёт воскрешение, воскрешающий стоит на коленях (анимация), не может ходить, прыгать и приседать, а в виде от первого лица видит свою голову.

Общий поток смерти и возрождения (менеджер, наблюдатель, счётчики) описан в [Architecture.md](../Architecture.md).

## Ключевые ассеты

| Ассет | Роль |
|---|---|
| `/Game/Jelly/Character/Ability/Interact/GA_J_Resapawn` | Способность на E. Каждые 0.1 с трассирует от камеры на 300 см, при попадании в `RespawnArea` тела вызывает `BeginRevive`, при промахе или отпускании E вызывает `EndRevive` |
| `/Game/Jelly/Character/BPC_J_Revive` | Компонент на каждом `CH_Allien`. Хранит состояние воскрешения **этого тела** и делает всё остальное |
| `/Game/Jelly/Character/Ability/Revive/GE_J_ReviveLock` | Infinite GE на воскрешающего: выдаёт тег `Input.Block.Movement`, блокирует способности с тегами `Jelly.Ability.Jump`, `Jelly.Ability.Crouch` |
| `/Game/Jelly/Alien2/Anim/AS_DailyLife_Grooming_ScrubbingKneel_01` | Анимация на коленях. Ретаргет с `SK_Mannequin` пака DailyLife через `/Game/Jelly/Alien2/RTG_Manenquin_Alien` |
| `/Game/Jelly/Alien2/Animation/ABP_UnarmedAlien` | Слот `DefaultSlot` на всё тело и ослабление RigidBody на время слота (см. [Animation.md](Animation.md)) |

## Как работает

**Сервер.** `BeginRevive(InReviver)` (только с authority и если таймер не идёт): `ReviveDuration = ReviveTime`, ставит `ReviveStartTime` и `Reviver`, `bIsReviving = true` (RepNotify), запускает таймер `OnReviveCompleted`, накладывает `GE_J_ReviveLock` на воскрешающего. `EndRevive`: `bIsReviving = false`, сбрасывает таймер, снимает GE. `OnReviveCompleted` вызывает менеджер `HandlePlayerRespawned` и всегда заканчивается `EndRevive`.

**Время воскрешения** — переменная `ReviveTime` в `BPC_J_Revive` (10 с, проверено 2026-12-05). Меняй её на компоненте в `CH_Allien`, а не только в самом `BPC_J_Revive` (см. подводные камни).

**Все машины.** `OnRep_bIsReviving` срабатывает у всех клиентов и на хосте. По порядку:
1. `UpdateReviverAnim` — у персонажа `Reviver` играет `PlaySlotAnimationAsDynamicMontage(..., "DefaultSlot", blend 0.2/0.2, LoopCount 100)` или `StopSlotAnimation(0.2, "DefaultSlot")`. Отдельного ассета монтажа нет.
2. `UpdateReviverHead` — если `bShowHeadWhileReviving` и `Reviver` управляется локально: показать кость `Head` и отдать тень основному мешу (при `false` — наоборот). Это тот же набор действий, что в функции `CH_Allien.Show Head`.
3. `RefreshReviveVisuals` — виджет прогресса над телом (`W_RespawnUI` анимирует полосу сам по `ReviveStartTime`).
4. Звук воскрешения (FMOD).

**Блокировка управления.** `SetReviverMovementBlocked(Blocked)`: применяет `GE_J_ReviveLock` к ASC воскрешающего через `ApplyGameplayEffectToSelf`, запоминает `ReviveLockHandle` и `ReviveLockASC`. Снимает по handle. Непустой `ReviveLockASC` = эффект уже наложен, поэтому повторные `EndRevive` безопасны. Тег `Input.Block.Movement` проверяется в C++ `ALomCharacter::AddMovementInput`, `Input.Block.Look` — в `AddController*Input`.

## Подводные камни

- **`Reviver` должен реплицироваться.** Иначе в `OnRep_bIsReviving` на клиентах он пустой, и анимацию с головой некому показывать. Он приходит в том же обновлении, что и `bIsReviving`.
- **`EndRevive` вызывается несколько раз** (по окончании таймера и при завершении способности). Всё, что он снимает, должно быть идемпотентным. Поэтому блокировка — GE по handle, а не loose-теги: двойное снятие replicated loose-тега может увести счётчик в минус.
- **Значения компонента правь в `CH_Allien`.** Компонент внутри `CH_Allien` хранит свои значения. Если новую переменную добавили и уже потом поменяли default в `BPC_J_Revive`, в `CH_Allien` остаётся старое значение. Так было с `bShowHeadWhileReviving` (стоял `false`, голова не показывалась).
- **Поворот анимации на ~45°.** В исходной анимации DailyLife повёрнут таз (`pelvis`), а не `root`, поэтому Force Root Lock не помогает. Исправляется ключом на `pelvis` в самой анимации (additive layer track).
- **Голова в виде от первого лица.** `CH_Allien` прячет её `HideBoneByName("Head")` при спавне (функция `Show Head`). Логика продублирована в `UpdateReviverHead`: при изменении `Show Head` поправь и её. Прямой вызов через MCP не создаётся, потому что в `CH_Allien` есть custom event `ShowHead` с тем же именем.
- **`DefaultSlot` общий.** Любая будущая анимация в `DefaultSlot` тоже ослабит RigidBody (`ReviveRigidBodyAlpha`).
- **Теневой меш** (`ShadowMesh`) анимацию воскрешения не играет.

## Как проверить

PIE, 2 игрока (лучше Play As Client):
1. Убить одного, вторым держать E над телом. У воскрешающего поза на коленях — и у него, и глазами второго игрока.
2. Во время воскрешения: нельзя ходить, прыгать и приседать; камера крутится; в виде от первого лица видна голова.
3. Отпустить E посередине и довести до конца: поза снимается, управление возвращается, голова снова скрыта.
4. `showdebug abilitysystem`: `GE_J_ReviveLock` появляется и снимается.
