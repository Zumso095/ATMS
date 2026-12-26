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

## Состояние на 25.12.2026

| Где | Клавиши | Состояние |
|---|---|---|
| `Allien_PlayerController` | F10, Insert (консоль читов) | `/Game/Jelly/Cheats/IA_CheatConsole` |
| `Allien_PlayerController` | Escape (меню паузы) | `/Game/Jelly/Input/IA_PauseMenu` → `TogglePauseMenu`. Shift+Escape вызывает то же действие. Закрывает меню `W_GamePause.OnKeyDown` |
| `Allien_PlayerController` | Tab (панель квестов) | `IA_ExtendedHUD`, пин **Started** → `ToggleQuestBar`. У привязки триггер Hold, поэтому `Triggered` сработает только после удержания |
| `CH_Allien` | Колесо мыши (расстояние при ТК) | `IA_ChangeObjectDistance`, шаг 10 см. Двигает `TelekinesTarget` для старого ТК и вызывает `AdjustDistance` у `LomTelekinesisComponent` для `Shared Physics` |
| `CH_Jelly_Player` | Left Alt (поворот предмета) | `IA_RotateObject` включает и выключает `AltHold` |
| `P_Spectator_Allien` | Обзор мышью, ЛКМ и ПКМ (смена игрока) | `IA_Look`, `IA_Fire`, `IA_Throw`. `bAddDefaultMovementBindings` выключен, чтобы камера не поворачивалась дважды |
| `P_Spectator_Allien_Dev` | Свои клавиши | Старые узлы |

`Shared Physics` не читает `TelekinesTarget`: расстояние хранит компонент захвата. Одного сдвига этой точки для нового ТК недостаточно.

Поиск `K2Node_InputKey` 25.12.2026 нашёл старые узлы ещё в демо-ассетах и в `CH_Jelly_ChaosPlayer`, `B_J_DNADebug`, `BP_BaseDrivable01`. Какие из них нужны в игре, не проверяли.
