# Ввод: старая система и Enhanced Input в UE 5.9

Проверено 24.12.2026 на UE 5.9: по исходникам движка и в PIE с хостом и клиентом (скрытый процесс, нажатия подавал скрипт).

**Главное:** новые клавиши делай через Enhanced Input: Input Action и привязка в `/Game/Jelly/Input/IM_Jelly_Test`. Обычный узел клавиши (`F10`, `Left Mouse Button`) во время игры может не сработать.

## Что изменилось в 5.9

В `APlayerController` появилась проверка `ShouldSuppressLegacyInputDelegates()`. Если она возвращает `true`, `UPlayerInput` не вызывает привязки старой системы ввода. На Enhanced Input это не влияет. В 5.7 и 5.8 этой проверки нет.

Подавление включается в двух случаях:
1. Для контроллера вызван `SetInputMode` с `FInputModeUIOnly`.
2. CommonUI перешёл в режим `ECommonInputMode::Menu`. Тогда `UCommonUIActionRouterBase::RefreshInputModes` вызывает `SetForceSuppressionOfLegacyInputDelegates(true)`.

Что перестаёт работать:
- узлы клавиш в Blueprint;
- `InputAction` и `InputAxis` из Project Settings → Input;
- `BindKey`, `BindAction` и `BindAxis` старой системы в C++;
- встроенное управление `ADefaultPawn` и `ASpectatorPawn`: WASD и обзор мышью.

## Почему это задело проект

HUD `W_J_GameHUD` унаследован от `CommonActivatableWidget` и не задаёт Desired Input Config. В `DefaultGame.ini` включён `bEnableDefaultInputConfig=True`, поэтому CommonUI берёт режим по умолчанию, а это `Menu`. Подавление включено во время обычной игры.

Проверка причины: при запуске с `bEnableDefaultInputConfig=False` узел F10 сработал и у хоста, и у клиента.

## Как распознать

- Клавиша нажимается, но событие в Blueprint не вызывается. Ошибок в логе нет, действия Enhanced Input работают.
- После команды `Log LogUIActionRouter VeryVerbose` в логе есть строка `InputMode: ... New (ECommonInputMode::Menu)`.

## Как исправлять

1. **Перевести клавишу на Enhanced Input.** Основной способ.
2. **Задать HUD режим `Game` или `All`** через Get Desired Input Config. Может измениться захват мыши и курсор. В проекте не пробовали.
3. **Вернуть старое поведение целиком:** в `ALomPlayerController` переопределить `ShouldSuppressLegacyInputDelegates()`, чтобы она возвращала `false`. В проекте не пробовали.

## Состояние на 24.12.2026

| Где | Клавиши | Состояние |
|---|---|---|
| `Allien_PlayerController` | F10, Insert (консоль читов) | Переведены на `/Game/Jelly/Cheats/IA_CheatConsole` |
| `P_Spectator_Allien` | Обзор мышью, ЛКМ и ПКМ (смена игрока) | Переведены на `IA_Look`, `IA_Fire`, `IA_Throw`. `bAddDefaultMovementBindings` выключен, чтобы камера не поворачивалась дважды |
| `Allien_PlayerController` | Escape, Shift+Escape | Старые узлы |
| `CH_Allien` | Колесо мыши | Старые узлы |
| `P_Spectator_Allien_Dev` | Свои клавиши | Старые узлы |

Список неполный: весь проект на старые узлы не проверяли.

**Причина неизвестна:** Escape у пользователя на клиенте работает, хотя это старый узел. При проверке скриптом он не сработал.
