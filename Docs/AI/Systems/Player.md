# Игрок: скины, имя, HUD-полосы, укрытие

См. общую схему владельцев в [Architecture.md](../Architecture.md).

## Уникальный цвет игрока

- `B_JellyGameMode` (категория Skin): `SkinMaterials` — список материалов; при первом запросе копируется в `AvailableSkins` и перемешивается. `AssignSkin(PS)` берёт последний и удаляет из пула; пул пуст → случайный (цвета повторяются). `ReleaseSkin` возвращает материал при выходе игрока (`OnLogout`).
- `AllienPlayerState.SkinMaterial` (RepNotify) → `CH_Allien.ApplySkin` (Mesh, слот 0). Если PlayerState ещё не пришёл — повтор через 0.1 с.
- Ограничение: после перехода лобби → игра цвет выбирается заново (новый GameMode и PlayerState).

## Имя игрока

`AllienPlayerState.DisplayName` (RepNotify): на сервере = имя Steam или `GetPlayerName`. Персонаж читает его в `UpdatePlayerNameInfo` с повтором через 0.1 с — OnRep может прийти раньше, чем появится пешка.

## HUD-полосы здоровья / стамины / маны

`/Game/Jelly/UI/MainUI/WBP_StatProgressBarHealth / Stamina / Mana` внутри `W_J_GameHUD`.

- Значения читаются в **Tick** с текущей пешки (`GetFloatAttribute`), поэтому полосы сами работают после возрождения.
- У стамины нет атрибута максимума — используется переменная виджета `MaxStamina` (100).
- Здоровье само восстанавливается только до 25 (`GA_J_HealthRegen`, `RegenMin`), с паузой 3 с после урона.

## Укрытие (шкаф) `BP_Shelter`

`/Game/Jelly/Items/Base/Shelter/BP_Shelter` (child `BP_J_Button`).

- Вход — `EventInteractServer`, выход — `OutServer` (из повторного E или из `GA_J_Interact`, когда `CH.CurrentShelter` задан).
- При смерти и поимке персонаж сначала выходит из укрытия (`CH_Allien.LeaveShelter`).
- Подсказки `ShowInfo` всегда передают `Instigator`: `W_J_Info` показывает сообщение только своей пешке, сообщение без инстигатора игнорируется.
- Обводку дверей снимает переопределённый `HideOutline_J` (родитель снимал её только со StaticMesh).
