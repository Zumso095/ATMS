# Анимации персонажа: слои, присед, гаджеты

## Назначение

Основной AnimBP пришельца отвечает за локомоцию. Позу рук с гаджетом и присед с гаджетом задают подключаемые слои анимаций (Anim Layers). Гаджет при экипировке подключает свой класс слоёв, при снятии отключает его.

## Ключевые ассеты

| Ассет | Роль |
|---|---|
| `/Game/Jelly/Alien2/Animation/ABP_UnarmedAlien` | Основной AnimBP. Стейт-машины `Main States` и `Locomotion`. Здесь же реализация слоёв по умолчанию (без гаджета) |
| `/Game/Jelly/Alien2/Animation/ABP_UnarmedAlienShadowMesh` | AnimBP теневого меша. Копия логики основного, правится отдельно |
| `/Game/Jelly/AI/AnimManager/ALI_Test` | Интерфейс слоёв: `PistolAim`, `CrouchLocomotion`, `MoveLayer`, `Interactionlayer`, `Sitting_*` |
| `/Game/Jelly/AI/AnimManager/ABP_GadgetLayersBase` | Базовый класс слоёв гаджетов. Переменные `HoldPose` и `CrouchBlendSpace` |
| `ABP_HoldGadget`, `ABP_Telekines`, `ABP_ItemUse` | Наследники базового класса. Задают только значения переменных (`ABP_ItemUse` ещё и свои `Sitting_*`) |
| `/Game/Jelly/Items/Gadgets/*/EII_*` | Вызывают `LinkAnimClassLayers` / `UnlinkAnimClassLayers` и на `Mesh`, и на `ShadowMesh` |

## Как работает

- **`PistolAim`** вызывается после `Main States`. Реализация в базовом классе — Layered blend per bone от `spine_05`: поза рук берётся из `HoldPose`. Включён **Mesh Space Rotation Blend**.
- **`CrouchLocomotion`** имеет входы `CrouchDirection` и `CrouchSpeed`. В `ABP_UnarmedAlien` узел слоя стоит один раз в корне AnimGraph → Save Cached Pose `CrouchLoco`. Состояния `Idle` и `Walk / Run` берут его через Use Cached Pose в True-вход Blend Poses by bool по `IsCrouched`.
- **Blendspace приседа.** Без гаджета играет `BS_Crouch_Unarmed`. С гаджетом играет `CrouchBlendSpace` из класса гаджета, по умолчанию тоже `BS_Crouch_Unarmed`. Blendspace в слое стоит в sync group `Locomotion`, как и обычная локомоция.
- **Новый гаджет.** Создать дочерний AnimBP от `ABP_GadgetLayersBase`, задать `HoldPose` (и при желании `CrouchBlendSpace`) и подключить его в EII гаджета. Графы рисовать не нужно.
- **Слоты монтажей.** `uperbody` (верх тела от `spine_01`: Catch, Flash и т. п.), `Arm_R` (правая рука от `upperarm_r`, Mesh Space: скан), `DefaultSlot` (всё тело, стоит последним перед RigidBody: воскрешение). Порядок в AnimGraph: `uperbody` → `Arm_R` → `DefaultSlot` → RigidBody/ModifyBone → Output.
- **RigidBody-колебания.** Сила (`RiggidBodyAlpha`) считается в `UpdateRigidBodyAlpha` для чужих персонажей (у своего 0) как произведение множителей: `GadgetRigidBodyAlpha` (есть предмет в руках), `CrouchRigidBodyAlpha` (присед), `Lerp(1, ReviveRigidBodyAlpha, вес DefaultSlot)`. Все переменные в категории `RigidBody`.
- **Наклон камеры.** После слоёв `ABP_UnarmedAlien` поворачивает `spine_03…05`, шею и голову на долю наклона камеры (`UpdateAimPitch`, вес `HandsAimBlend`). `HandsAim` = «в руках есть экипированный предмет».

## Подводные камни

- **Слой можно поставить в AnimBP только один раз.** Ошибка «Linked anim layer node … is also used by graph …, layers can be used only once». Если результат нужен в нескольких состояниях → один узел в корне + Save/Use Cached Pose.
- **Подключённый класс заменяет все слои интерфейса**, а не только те, что в нём нарисованы. Нереализованный слой даёт пустую (reference) позу. Поэтому все классы слоёв наследуются от `ABP_GadgetLayersBase`, где реализованы все слои.
- **`UnlinkAnimClassLayers` возвращает слои основного AnimBP, а не предыдущего подключённого класса.** Например, гаджет в руках → сели на диван (`ABP_ItemUse`) → встали: слои гаджета нужно подключить заново.
- **Имена входов слоя не должны совпадать с переменными AnimBP**, который реализует интерфейс. Например, вход `Direction` в `ABP_UnarmedAlien` ломает компиляцию («Direction is not blueprint visible»).
- **После переименования входов слоя** в каждом графе реализации остаются связи на старые пины. Компилятор пишет «N Fatal Issue(s)» без текста ошибки: переподключить вход Input Pose заново.
- **Позу рук накладывать в Mesh Space.** В локальном пространстве руки наследуют наклон корпуса и в приседе смотрят в землю. Проверено в PIE 2026-12-04.
- **Пистолетный присед с позой рук.** В `BS_Crouch_Pistol` корпус повёрнут под прицел, а позы рук сделаны под ровный корпус, поэтому смотреть результат нужно в PIE. Ещё в нём нет сэмпла шага влево.
- **Теневой меш.** Слои гаджетов подключаются и на `ShadowMesh`. При правке слоёв или стейт-машины основного AnimBP нужно решить, что делать с `ABP_UnarmedAlienShadowMesh`.
- **MCP и анимграфы.** Узлы внутри состояний стейт-машины MCP не создаёт (удалять может). Узел Linked Anim Layer, созданный через MCP, получается без входов-параметров. Такие узлы ставить руками.

## Как проверить

PIE, 2 игрока:
1. Присед без гаджета: стоя и на ходу во все стороны.
2. Присед со сканером, камерой, пылесосом и с телекинезом: рука держит гаджет прямо, следует за взглядом вверх и вниз.
3. Убрать гаджет, оставаясь в приседе.
4. Сесть на диван и встать.
5. Всё то же глазами второго клиента.
