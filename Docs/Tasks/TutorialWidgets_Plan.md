# План: виджеты обучения на MVVM (для ИИ, который делает вёрстку)

Дата: 2026-12-11. Состояние: модель и логика готовы, скомпилированы и сохранены. PIE не проверялся, ничего не закоммичено.
Перед работой прочитай [AGENTS.md](../../AGENTS.md), [Docs/AI/Systems/Tutorial.md](../AI/Systems/Tutorial.md), раздел MVVM в [Docs/AI/Systems/Quests.md](../AI/Systems/Quests.md) и [Docs/AI/MCP.md](../AI/MCP.md).
Правила проекта действуют полностью: сначала объясни правку и дождись согласия пользователя, git только по просьбе, PIE запускает пользователь.

## 1. Что уже сделано и что трогать нельзя

Обучение локальное (без репликации). Данные идут так:

```
B_J_TutorialManager (актор на уровне, владелец состояния)
  StartStep / HandleAction → UpdateObjective → SendObjective ─┐
  ShowPrompt / HidePrompt  → SendPrompt ──────────────────────┤  Gameplay Message
                                                              ▼
  Jelly.Message.Tutorial.UI.Objective  (payload ST_J_TutorialUIMessage: только сигнал «изменилось»)
  Jelly.Message.Tutorial.UI.Prompt     (payload ST_J_TutorialUIMessage: bVisible, Text, Icon)
                                                              ▼
W_J_TutorialObjective.PushModel → VM_J_TutorialObjective.UpdateFromManager(читает менеджер)
                                   └ Entries[] : VM_J_TutorialCondition  → W_J_TutorialConditionEntry
W_J_TutorialPrompt (OnMessageReceived) → VM_J_TutorialPrompt.SetIcon / SetPrompt
                                                              ▼
                                          View Bindings (MVVM) → тексты / видимость
```

**Не менять без отдельного согласования:** `B_J_TutorialManager`, все `VM_J_*`, теги сообщений, структуру `ST_J_TutorialUIMessage`, имена виджетов-переменных из раздела 3 (на них завязаны графы и привязки), функции `PushModel` и граф подсказки (раздел 4).
**Можно и нужно менять:** вёрстку, стили, шрифты, отступы, анимации, конвертеры видимости, вид выполненного условия, добавлять декоративные виджеты.

Виджеты выводит менеджер на якоря UI (`ObjectiveAnchor` = `UI.Anchor.QuestBar`, `PromptAnchor` = `UI.Anchor.GlobalNotification`). Классы виджетов не переименовывать и не переносить: менеджер и якоря ссылаются на них по пути.

## 2. ViewModel (контракт, только чтение)

Все в `/Game/Jelly/Tutorial/UI/`, родитель `MVVMViewModelBase`. Поля с пометкой FieldNotify можно привязывать в View Bindings.

### VM_J_TutorialObjective — панель задачи (CreateInstance в W_J_TutorialObjective)

| Поле | Тип | FieldNotify | Смысл |
|---|---|---|---|
| `bVisible` | bool | да | Показывать панель (`Manager.bObjectiveVisible`: у шага есть QuestText и обучение не завершено) |
| `Title` | Text | да | `Step.QuestText` |
| `EntryCount` | int | да | Число условий текущего шага |
| `Entries` | array of `VM_J_TutorialCondition` | нет | По одному VM на условие. Объекты пересоздаются только при изменении количества, иначе переиспользуются |
| `Manager` | `B_J_TutorialManager` | нет | Служебное, задаёт виджет |

Функция `UpdateFromManager()`: читает `Manager.CurrentStep.Conditions` и `Manager.ConditionCounts` и заполняет всё выше.

### VM_J_TutorialCondition — строка условия (Manual + setter, задаётся из PushModel)

| Поле | Тип | FieldNotify | Смысл |
|---|---|---|---|
| `Label` | Text | да | `Condition.Description` (может быть пустым) |
| `Progress` | Text | да | «текущее/нужно», например `2/3`. Пусто, если у шага `bShowProgress = false`, или если у условия нет описания и `RequiredCount = 1` |
| `bCompleted` | bool | да | `текущее >= RequiredCount` |
| `bVisible` | bool | да | Показывать строку: есть `Label` или `Progress` |

### VM_J_TutorialPrompt — подсказка (CreateInstance в W_J_TutorialPrompt)

| Поле | Тип | FieldNotify | Смысл |
|---|---|---|---|
| `bVisible` | bool | да | Показывать подсказку. Таймер `PromptDuration` живёт в менеджере |
| `Text` | Text | да | Текст подсказки |
| `bHasIcon` | bool | да | У подсказки есть иконка |
| `Icon` | Object (Texture2D) | **нет** | Иконка. MCP не умеет создавать объектные FieldNotify-поля, поэтому кисть ставится в графе (раздел 4) |

## 3. Структура виджетов (текущая, минимальная)

Обязательные имена выделены **жирным**. Остальное можно перестраивать, если обязательные виджеты остаются переменными (`Is Variable`) и того же класса.

### W_J_TutorialObjective (`/Game/Jelly/Tutorial/`)
```
Border_Bg (Border)
└ VBox (VerticalBox)
  ├ **TXT_Quest** (TextBlock)          ← Title
  └ **VB_Conditions** (VerticalBox)    ← сюда PushModel добавляет W_J_TutorialConditionEntry
```
`VB_Conditions` должен остаться `PanelWidget` (VerticalBox / ScrollBox / WrapBox): графу нужны `ClearChildren`, `AddChild`, `GetChildrenCount`. В `VB_Conditions` не кладите ничего вручную: число детей сравнивается с числом условий.

### W_J_TutorialConditionEntry (`/Game/Jelly/Tutorial/UI/`, новый)
```
HBox (HorizontalBox)
├ **TXT_Label** (TextBlock, слот Fill)        ← Label
└ **TXT_Progress** (TextBlock, Padding.Left 16) ← Progress
```

### W_J_TutorialPrompt (`/Game/Jelly/Tutorial/`)
```
Border_Bg (Border)
└ HBox (HorizontalBox)
  ├ **IMG_Icon** (Image, Padding.Right 12)          ← Icon (в графе), видимость ← bHasIcon
  └ SB_PromptText (SizeBox, MaxDesiredWidth 600)    ← ширина, по которой переносится текст
    └ **RTB_Prompt** (RichTextBlock, AutoWrapText)  ← Text
```
`RTB_Prompt` должен остаться RichTextBlock с `TextStyleSet = DT_J_TutorialTextStyles` и `DecoratorClasses = [B_J_TutorialImageDecorator]`, иначе разметка из раздела 3.1 покажется сырым текстом. Без ограничения ширины (`SB_PromptText` или другой контейнер с максимальной шириной) AutoWrapText не переносит: желаемая ширина текста не ограничена.

### 3.1 Разметка подсказок (RichText)

Подсказки (`PromptText`, `FailPromptText`, `CompletePromptText` у `B_J_TutorialStep`, `PromptText` у `B_J_TutorialTrigger`, `FinishedText` у менеджера) понимают разметку:

| Разметка | Результат |
|---|---|
| `<img id="Key_E"/>` | Иконка из строки `Key_E` таблицы `DT_J_TutorialIcons` |
| `<img id="Key_E" width="48" height="48"/>` | Иконка другого размера (по умолчанию — `ImageSize` кисти, 32×32) |
| `<accent>зону</>` | Выделенный текст (зелёный) |
| `<key>E</>` | Подпись клавиши (жёлтый) |
| Shift+Enter в поле Text | Новая строка |

Пример: `Нажми <img id="Key_E"/>, чтобы поднять предмет.` + Shift+Enter + `Брось его в <accent>зону</> — ворота откроются.`

Ассеты в `/Game/Jelly/Tutorial/UI/`:
- `DT_J_TutorialIcons` (строки `RichImageRow`, кисти 32×32): `Key_E` (текстура `/Game/Jelly/Tutorial/UI/Icons/T_J_KeyIcon_0`), `Key_F`, `Mouse_L` (пока пустые). Новая иконка — новая строка, код не нужен.
- Текстуры иконок клади в `/Game/Jelly/Tutorial/UI/Icons/`. Ссылаться из Jelly на текстуры в AllienTookMyStaff нельзя (AssetReferenceRestrictions) — копируй их.
- `DT_J_TutorialTextStyles` (строки `RichTextStyleRow`): `Default` (Roboto Bold 20, белый, тень), `accent`, `key`. Имя строки = имя тега.
- `B_J_TutorialImageDecorator`: наследник `RichTextBlockImageDecorator`, `ImageSet = DT_J_TutorialIcons`. Создан вручную в редакторе: декоратор, созданный через MCP (`BP.create`), не работал — `<img>` выводился сырым текстом.

Если иконка не находится по id, вместо неё ничего не рисуется; проверь имя строки (регистр важен).

## 4. Логика в графах виджетов (уже написана, не переписывать)

- **W_J_TutorialObjective**
  - `EventConstruct`: вызывает `PushModel`, затем слушает `Jelly.Message.Tutorial.UI.Objective` и на каждое сообщение снова вызывает `PushModel`.
  - `PushModel`: `GetActorOfClass(B_J_TutorialManager)` → `VM.SetManager` → `VM.UpdateFromManager`. Если `VB_Conditions.GetChildrenCount != Entries.Length`, очищает список и создаёт `W_J_TutorialConditionEntry` на каждый `Entries[i]` (через `SetVM_J_TutorialCondition`).
- **W_J_TutorialConditionEntry**: графа нет, всё на привязках.
- **W_J_TutorialPrompt** (`EventConstruct`)
  - Слушает `Jelly.Message.Tutorial.UI.Prompt`. В `then` вызывает `Manager.ResendUI`: подсказка, показанная до создания виджета, приходит повторно.
  - `OnMessageReceived`: Break payload → `VM.SetIcon(Icon)` → `VM.SetPrompt(bVisible, Text)` → `IMG_Icon.SetBrushResourceObject(Icon)`.

## 5. Привязки (View Bindings), уже созданные

| Виджет | Источник (VM) | Назначение | Конвертер |
|---|---|---|---|
| W_J_TutorialObjective | `Title` | `TXT_Quest.Text` | — |
| W_J_TutorialObjective | `bVisible` | self `Visibility` | `Conv_BoolToSlateVisibility` |
| W_J_TutorialConditionEntry | `Label` | `TXT_Label.Text` | — |
| W_J_TutorialConditionEntry | `Progress` | `TXT_Progress.Text` | — |
| W_J_TutorialConditionEntry | `bVisible` | self `Visibility` | `Conv_BoolToSlateVisibility` |
| W_J_TutorialPrompt | `Text` | `RTB_Prompt.Text` | — |
| W_J_TutorialPrompt | `bHasIcon` | `IMG_Icon.Visibility` | `Conv_BoolToSlateVisibility` |
| W_J_TutorialPrompt | `bVisible` | self `Visibility` | `Conv_BoolToSlateVisibility` |

Параметры конвертера MCP задать не может. Сейчас стоят значения по умолчанию (true → `Visible`). Вручную в редакторе View Bindings выставь True = `Not Hit-Testable (Self & All Children)`, False = `Collapsed`, иначе HUD перехватывает мышь. Так было до переноса.

## 6. Задачи для вёрстки (что сделать)

1. **Стиль панели задачи.** Фон, отступы, шрифт заголовка (`TXT_Quest`) и строк. Выравнивание как у `W_J_QuestPanel`/`W_J_QuestEntry`, чтобы обучение и квесты выглядели одной системой.
2. **Выполненное условие.** Привязать `bCompleted` к виду строки. Варианты: цвет `TXT_Label`/`TXT_Progress` (конвертер bool → SlateColor или функция-конвертер в виджете), галочка-Image с видимостью от `bCompleted`, `RenderOpacity`. Привязку к свойствам MCP делает (`CreateViewBinding`), к функциям — нет. Для своей функции-конвертера нужен ручной шаг в редакторе.
3. **Маркер строки.** По желанию добавь Image-«чекбокс» слева от `TXT_Label` (пустой/отмеченный по `bCompleted`).
4. **Подсказка.** Размер `IMG_Icon` (ImageSize кисти, например 48×48), ширина `SB_PromptText` под разрешение HUD, стили в `DT_J_TutorialTextStyles` (шрифт проекта вместо Roboto, цвета `accent`/`key`), при необходимости новые стили. Иконки в `DT_J_TutorialIcons` (текстуры клавиш).
5. **Анимации (по желанию).** Появление/исчезновение панели и подсказки, «вспышка» при выполнении условия. MCP не умеет анимации виджетов, их делают руками. Запуск анимации: `AddFieldValueChangedDelegate` на `bCompleted`/`bVisible` в графе виджета, не в VM.
6. **Иконка как FieldNotify (по желанию, вручную).** В `VM_J_TutorialPrompt` у переменной `Icon` включить «Field Notify», в `SetPrompt` заменить Set на Set w/ Broadcast и привязать `Icon` → `IMG_Icon.Brush` через конвертер `Texture → Brush`. После этого из графа `W_J_TutorialPrompt` убрать `SetBrushResourceObject`.

## 7. Ограничения MCP (UE 5.8), чтобы не искать зря

> Список составлен на 5.8. В 5.9 есть инструменты для анимаций виджетов (`UMG.CreateWidgetAnimation`, `AddWidgetToAnimation`), аргументов функций-конвертеров (`MVVM.SetConversionFunctionArgumentPath`, `…Literal`) и свойств VM (`MVVM.AddViewModelProperty`). В проекте их ещё не пробовали: сначала проверь на копии виджета.

- Нельзя: анимации виджетов, параметры (SavedPins) функций-конвертеров, объектные/структурные FieldNotify-свойства VM, привязки к функциям.
- Можно: `UMG.CreateAndAddWidget/RemoveWidget/RenameWidget/WrapWidgets/ReplaceWidgetWithTemplate/ToggleWidgetAsVariable`, свойства через `OBJ.SetProperties` на `'<WBP>:WidgetTree.<Name>'` и на слоты (`...HBox.HorizontalBoxSlot_N`), `MVVM.CreateViewBinding/RemoveWidgetViewBinding/ListWidgetViewBindings`.
- Настройки VM в виджете (CreationType, setter) лежат в `'<WBP>:MVVMWidgetBlueprintExtension_View_0.MVVMBlueprintView_0'.AvailableViewmodels`.
- После переименования или пересоздания виджета-переменной перепроверь привязки (`ListWidgetViewBindings`): они ссылаются на имя виджета.

## 8. Проверка (PIE делает пользователь)

Карта `/Game/AllienTookMyStaff/Maps/A_MiniTutorial`:
1. На старте видна задача первого шага, строки условий соответствуют `Conditions` шага, подсказка показана, иконка видна, если она задана у шага.
2. Шаг с двумя условиями (например, Jump ×3 и Crouch ×1): счётчики растут `0/3 → 3/3`, выполненное условие меняет вид.
3. Переход на шаг с другим числом условий: список перестраивается без дублей.
4. Подсказка с `PromptDuration > 0` исчезает по таймеру; подсказка без иконки не оставляет пустого места.
4a. Подсказка с `<img id="Key_E"/>` показывает иконку в строке, `<accent>`/`<key>` окрашены, длинный текст переносится по ширине 600, Shift+Enter даёт новую строку.
5. Провал шага (например, камера): подсказка провала, затем шаг перезапускается со счётчиками 0.
6. Финиш: панель задачи скрывается, показывается `FinishedText`.
7. В логе нет `Accessed None` из `W_J_Tutorial*` / `VM_J_Tutorial*`.
