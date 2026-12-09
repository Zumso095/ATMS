# Архитектура: кто за что отвечает

Проверено по проекту в ноябре 2026. Имена ассетов могут меняться: сверяйся с текущим проектом.

## Распределение ответственности

Цель рефакторинга персонажа — разнести логику по «правильным» владельцам:

| Владелец | Что в нём живёт |
|---|---|
| **GameMode** `B_JellyGameMode` + компонент `BC_J_DeathRespawnManager` | Правила матча: смерть, возрождение, наблюдатель, пул цветов скинов |
| **PlayerController** `Allien_PlayerController` | Весь UI и режимы ввода: панель смерти, меню паузы, таймер отлёта, квест-бар (Tab), `EnterGameInputMode` / `EnterLobbyInputMode` |
| **PlayerState** `AllienPlayerState` (родитель `LomPlayerState`) | Данные игрока, которые должны пережить смерть пешки: `DisplayName` (RepNotify), `bIsReadyToStart`, `SkinMaterial`, статистика забега `PlayerRun*` (в т. ч. `PlayerRunDeaths`, `PlayerRunRevives`) |
| **Персонаж** `CH_Allien` (родитель `CH_Jelly_Player`) | Тело: движение, меш, телекинез. UI-события персонажа — тонкие обёртки, которые перенаправляют в PC |
| **Компоненты персонажа** | `BPC_J_TagListner` — реакция на теги/атрибуты GAS (звуки, виньетка, MegaJump, LowGravity, Stun). `BPC_J_Revive` — возрождение товарища (реплицируемый) |
| **GAS** | Статусы и эффекты (GE), способности (GA), визуал эффектов — GameplayCue (например `GCN_Invisible`) |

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
- Счётчики смертей и воскрешений (декабрь 2026): `AllienPlayerState.PlayerRunDeaths` / `PlayerRunRevives` (int, Replicated), увеличиваются функциями `AddDeath` / `AddRevive`. Считает только менеджер, на сервере, последним шагом ветки `HasAuthority`: `HandlePlayerDied` → `RecordDeath(PlayerState умершего)`, `HandlePlayerRespawned` → `RecordRevive(Reviver)` (Actor → Pawn → PlayerState). Отладочный респаун наблюдателя (`RespawnFromSpectatorServer`) передаёт пустой `Reviver`, поэтому воскрешением не считается. Между забегами не сбрасываются, как и остальные `PlayerRun*`. Не считай смерти/воскрешения в персонаже — менеджер единственная точка входа.
- Другие системы (туториал, ИИ) подписываются на `Jelly.Message.Player.*`, а не на персонажа напрямую.
- Камера наблюдателя (декабрь 2026, PIE не проверено): `P_Spectator_Allien.FocusCamera` крепит свой `SpringArm` к кости `pelvis` цели и включает `bDoCollisionTest`. Пробник (канал Camera) стартует внутри цели, а спринг-арм игнорирует только своего владельца (наблюдателя). Поэтому у `CH_Allien` канал Camera = **Ignore** на `RespawnArea`, `CollisionCylinder` и `CharacterMesh0`. Если вернуть Block (например, сменив пресет коллизии), камера при включённой коллизии снова прилипнет к телу или месту смерти.

## UI-слои

- `W_J_GameHUD` живёт на слое `UI.Layer.Game` и прячет весь свой канвас по тегу `Jelly.UI.HIde`. **Не встраивай меню внутрь HUD.**
- Меню и панели кладутся на `UI.Layer.UI` через `PushContentToLayer`. Виджет должен наследоваться от `LomCommonActivatableWidget`.
  - `W_DeathPanel` — GameOnly, без фокуса.
  - `W_GamePause` — UIOnly.

## Известные ограничения

- Слушатели количества тегов (`WaitGameplayTagCountChanged`) не срабатывают для тегов, которые уже были на актёре к BeginPlay (поздний вход посреди эффекта).
- Outline-подсветка объектов держится на `OutlineMatInst` в `CH_Allien` (из `M_Outline_Inst`, добавляется через `AddOrUpdateBlendable`). Не удаляй эту переменную и не заменяй на `SetPostProcessSettings` — это затрёт блендаблы `GCN_Invisible` / `GCN_Sprint`.
