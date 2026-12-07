# База знаний ATMS

Заметки для команды и для ИИ-ассистентов: как устроен проект, почему сделано именно так и на какие грабли уже наступали.
Правила работы ИИ — в [AGENTS.md](../../AGENTS.md).

Проект: Unreal Engine 5.8, `LomCharacterSystem.uproject`. Основной контент лежит в `/Jelly/...` (плагин/маунт), общие ассеты в `/Game/...`. Геймплей построен на GAS (Gameplay Ability System), большая часть логики — Blueprint.

## Оглавление

| Файл | О чём |
|---|---|
| [Architecture.md](Architecture.md) | Кто за что отвечает: GameMode, PlayerController, PlayerState, персонаж, GAS, UI-слои, смерть и возрождение |
| [Conventions.md](Conventions.md) | Соглашения команды: Blueprint vs C++, merge `.uasset`, сетевые подводные камни |
| [MCP.md](MCP.md) | Как ИИ подключается к редактору через Unreal MCP и чего MCP не умеет |
| [TokenUsage.md](TokenUsage.md) | Журнал расхода токенов по каждому чату с ИИ (дописывается в конце чата) |
| [Systems/Telekinesis.md](Systems/Telekinesis.md) | Телекинез по сети (SmoothSync, владение предметом, бросок, двери: владение при толкании, шеколда, aim assist для мелких предметов) |
| [Systems/Items.md](Systems/Items.md) | Физические предметы: B_Pickupable, физика из ItemDefinition, толкание, стояние на предмете, тележка |
| [Systems/Inventory.md](Systems/Inventory.md) | Инвентарь на GAS: подбор, выбрасывание, tag stacks, делегаты для UI |
| [Systems/DNA.md](Systems/DNA.md) | Типы DNA, генерация по DA_J_DNAConfig, сканер, новый DNA-пылесос |
| [Systems/Quests.md](Systems/Quests.md) | Квесты миссии: главные и побочные, MissionComponent, точка сдачи, MVVM UI |
| [Systems/Tutorial.md](Systems/Tutorial.md) | Обучение на A_MiniTutorial: шаги, триггеры, сообщения |
| [Systems/Player.md](Systems/Player.md) | Скины игроков, имя, HUD-полосы, укрытие BP_Shelter |
| [Systems/Animation.md](Systems/Animation.md) | AnimBP пришельца, слои анимаций гаджетов, присед через CrouchLocomotion |
| [Systems/Thermal.md](Systems/Thermal.md) | Гаджет-тепловизор: подсветка целей через Custom Depth, пост-процесс M_PP_Thermal, уровни и радиус, конфликт с обводкой |
| [Systems/Revive.md](Systems/Revive.md) | Воскрешение товарища: BPC_J_Revive, анимация на коленях, блокировка через GE, голова в 1-м лице |

## Как добавлять заметку

1. Одна система — один файл в `Systems/`. Общие темы — в корне `Docs/AI/`.
2. Добавь строку в оглавление выше.
3. Структура заметки:
   - **Назначение** — что делает система, в 1–3 предложениях.
   - **Ключевые ассеты** — пути и роли (`/Jelly/...`).
   - **Как работает** — поток данных, кто сервер, кто клиент, какие RPC/RepNotify.
   - **Подводные камни** — симптом → причина → как избежать.
   - **Как проверить** — шаги для PIE (Play As Client, 2 игрока и т. п.).
4. Пиши о том, что останется верным надолго. Состояние текущей работы («не сохранено», «в процессе») сюда не пиши.
5. Указывай дату, когда факт проверен, если он может устареть.
