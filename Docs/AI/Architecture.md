# Архитектура: кто за что отвечает

Проверено по проекту в ноябре 2026. Имена ассетов могут меняться: сверяйся с текущим проектом.

## Распределение ответственности

Цель рефакторинга персонажа — разнести логику по «правильным» владельцам:

| Владелец | Что в нём живёт |
|---|---|
| **GameMode** `B_JellyGameMode` + компонент `BC_J_DeathRespawnManager` | Правила матча: смерть, возрождение, наблюдатель, пул цветов скинов |
| **GameState** `GameStateAllien` | Компонент миссии `B_J_MissionComponent` хранит общие для команды `QuestStates`. Сервер меняет их, клиенты получают через репликацию. [Квесты](Systems/Quests.md) |
| **PlayerController** `Allien_PlayerController` | Точки входа в локальный UI и режимы ввода владельца: панель смерти, меню паузы, таймер отлёта, квест-бар (Tab), `EnterGameInputMode` / `EnterLobbyInputMode` |
| **PlayerState** `AllienPlayerState` (родитель `LomPlayerState`) | Данные игрока, которые должны пережить смерть пешки: `DisplayName` (RepNotify), `bIsReadyToStart`, `SkinMaterial`, статистика забега `PlayerRun*` (в т. ч. `PlayerRunDeaths`, `PlayerRunRevives`) |
| **Персонаж** `CH_Allien` (родитель `CH_Jelly_Player`) | Тело: движение, меш, телекинез. UI-события персонажа — тонкие обёртки, которые перенаправляют в PC |
| **Компоненты персонажа** | `BPC_J_TagListner` — реакция на теги/атрибуты GAS (звуки, виньетка, MegaJump, LowGravity, Stun). `BPC_J_Revive` — возрождение товарища (реплицируемый) |
| **GAS** | Статусы и эффекты (GE), способности (GA), визуал эффектов — GameplayCue (например `GCN_Invisible`) |

В нативном `ALomCharacter` компонент способностей (ASC) создаётся у персонажа. Вызов `InitAbilityActorInfo(this, this)` задаёт персонажа и как OwnerActor, и как AvatarActor. При замене пешки заново определи источник способностей для UI. У `ALomGameState` есть отдельный ASC. [Персонаж](../../Source/LomCharacterSystem/Character/LomCharacter.cpp) · [GameState](../../Source/LomCharacterSystem/Game/LomGameState.cpp) · [Правила GAS](Systems/GAS.md)

Для сетевого доступа учитывай, на какой машине существует владелец. Правила GameMode выполняет сервер. PlayerController доступен серверу и управляющему клиенту. Общую информацию для других игроков получай из реплицируемого GameState или PlayerState по смыслу данных.

При смене карты GameInstance может пережить прежний мир. Получай ссылки на акторов нового мира заново. В ATMS роутер сообщений принадлежит GameInstance, а менеджер игрового UI — миру. У каждого клиента своя локальная ViewModel. Доставку состояния на клиент обеспечивает владелец игровых данных. [Gameplay Message Router](../../Plugins/GameplayMessageRouter/Source/GameplayMessageRuntime/Public/GameFramework/GameplayMessageSubsystem.h) · [UI Manager](../../Source/LomCharacterSystem/UI/LomGameUIManagerSubsystem.h)

## Смерть и возрождение

```
CH_Allien.DeathServer
  → BC_J_DeathRespawnManager.HandlePlayerDied
      → broadcast Gameplay Message  Jelly.Message.Player.Died
      → EnterSpectating (спавн + possess P_Spectator_Allien)
      → OnPlayerDied → B_JellyGameMode.DeathCheck

Возрождение (товарищ держит E над телом):
GA_J_Resapawn → BPC_J_Revive.BeginRevive / EndRevive
  → OnReviveCompleted → BC_J_DeathRespawnManager.HandlePlayerRespawned(Body, Reviver)
      → возврат управления телу, удаление наблюдателя
      → broadcast Jelly.Message.Player.Respawned
```

- Подробности воскрешения (анимация, блокировка управления, голова в 1-м лице, время) — в [Systems/Revive.md](Systems/Revive.md).
- Прогресс возрождения: сервер ставит реплицируемые `ReviveStartTime` / `bIsReviving`. Виджет `W_RespawnUI` сам анимирует полосу в Tick по `GetServerWorldTimeSeconds`, поэтому полоса плавная на всех клиентах.
- Счётчики смертей и воскрешений (декабрь 2026): `AllienPlayerState.PlayerRunDeaths` / `PlayerRunRevives` (int, Replicated), увеличиваются функциями `AddDeath` / `AddRevive`. Считает только менеджер, на сервере, в ветке `HasAuthority`: `HandlePlayerDied` → `RecordDeath(PlayerState умершего)` **первым шагом, до `EnterSpectating`** (после вселения в наблюдателя `DeadPawn.PlayerState` = None, а чистый узел пересчитывается при каждом вызове — так счётчик смертей не работал до 2026-12-14; по той же причине `CallOnPlayerDied` тоже вызывается до `EnterSpectating`, иначе подписчики получают пустой PlayerState), `HandlePlayerRespawned` → `RecordRevive(Reviver)` (Actor → Pawn → PlayerState). Отладочный респаун наблюдателя (`RespawnFromSpectatorServer`) передаёт пустой `Reviver`, поэтому воскрешением не считается. Между забегами не сбрасываются, как и остальные `PlayerRun*`. Не считай смерти/воскрешения в персонаже — менеджер единственная точка входа.
- Другие системы (туториал, ИИ) подписываются на `Jelly.Message.Player.*`, а не на персонажа напрямую.
- Камера наблюдателя (декабрь 2026, PIE не проверено): `P_Spectator_Allien.FocusCamera` крепит свой `SpringArm` к кости `pelvis` цели и включает `bDoCollisionTest`. Пробник (канал Camera) стартует внутри цели, а спринг-арм игнорирует только своего владельца (наблюдателя). Поэтому у `CH_Allien` канал Camera = **Ignore** на `RespawnArea`, `CollisionCylinder` и `CharacterMesh0`. Если вернуть Block (например, сменив пресет коллизии), камера при включённой коллизии снова прилипнет к телу или месту смерти.

## UI-слои

- Квестовая панель и её строки получают данные через свои ViewModel. Репликация `QuestStates` приводит к локальному сообщению об изменении, после которого обновляется UI. При привязке сначала прочитай текущее состояние, обновляй привязанные значения через FieldNotify, освобождай старые подписки при смене источника. Виджет передаёт намерение игрока владельцу операции. [Поток квестов](Systems/Quests.md)
- У полосы воскрешения достаточно серверного времени начала и локального вычисления прогресса. Выбирай способ обновления по источнику данных и частоте изменения видимого значения.
- `W_J_GameHUD` живёт на слое `UI.Layer.Game` и прячет весь свой канвас по тегу `Jelly.UI.HIde`. **Не встраивай меню внутрь HUD.**
- Меню и панели кладутся на `UI.Layer.UI` через `PushContentToLayer`. Виджет должен наследоваться от `LomCommonActivatableWidget`.
  - `W_DeathPanel` — GameOnly, без фокуса.
  - `W_GamePause` — UIOnly.

## Известные ограничения

- Слушатели количества тегов (`WaitGameplayTagCountChanged`) не срабатывают для тегов, которые уже были на актёре к BeginPlay (поздний вход посреди эффекта).
- Outline-подсветка объектов держится на `OutlineMatInst` в `CH_Allien` (из `M_Outline_Inst`, добавляется через `AddOrUpdateBlendable`). Не удаляй эту переменную и не заменяй на `SetPostProcessSettings` — это затрёт блендаблы `GCN_Invisible` / `GCN_Sprint`.
