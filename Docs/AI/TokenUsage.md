# Расход токенов по чатам ИИ

В конце каждого чата ИИ-ассистент добавляет сюда строку.

Как считать (Claude Code): сложить `usage` всех ответов ассистента из транскрипта чата (`~/.claude/projects/<проект>/<id чата>.jsonl`), не считая повторы одного и того же `message.id` дважды.
- **Вход** — новые входные токены.
- **Запись в кэш** — `cache_creation_input_tokens`.
- **Чтение кэша** — `cache_read_input_tokens`: каждый ответ заново читает весь контекст. Поэтому это самая большая часть, но и самая дешёвая.
- **Выход** — `output_tokens`.

| Дата | Ассистент | Тема чата | Ответов | Вход | Запись в кэш | Чтение кэша | Выход | Всего |
|---|---|---|---|---|---|---|---|---|
| 2026-12-06 | Claude Code (Opus 5.5) | Читы для контент-мейкеров: BPC_Cheats + консоль F10, immortal (C++), tp, dna по типам, квесты | 226 | 484 | 433 916 | 45 420 432 | 204 781 | 46 059 613 |
| 2026-12-07 | Claude Code (Opus 5.5) | Читы: help/лог консоли, сохранение истории, подсказки item/enemy/dna/move, перемещение hunter, все предметы ItemsS через DA_CheatItems (ограничения ссылок плагинов), Book#2 | 195 | 446 | 326 168 | 38 729 213 | 163 610 | 39 219 437 |
| 2026-12-07 | Claude Code (Opus 5.5) | Читы, проверка: tp (MOVE_None → MOVE_Falling), ввод консоли UI-only без залипания клавиш, quest main/sideN/side + подсказка, fov через BP_FOVModifier | 94 | 218 | 132 528 | 12 442 326 | 64 244 | 12 639 316 |
| 2026-12-07 | Claude Code (Opus 5.5) | Где +40 к цене при расчёте DNA (PriceModifier в B_J_DNAConfig, GetModifiedPrice в B_Pickupable), расход токенов | 11 | 28 | 33 034 | 853 265 | 3 800 | 890 127 |
| 2026-12-15 | Claude Code (Opus 5.5) | Громкость звука удара B_Pickupable от силы удара (Δv = импульс/масса, GetHitVolume, Volume в PlayHitSound/MC, FMOD SetVolume после Play, HitDeltaVMax 900), PIE-ok | 63 | 140 | 98 624 | 7 329 960 | 38 813 | 7 467 537 |
| 2026-12-18 | Claude Code (Opus 5.5) | Hunter бесконечно стреляет: GE_J_ShotGunDamage1 (cue ShotGunFire) стал Infinite+Period 1+Health −1 на самом hunter → вернул Instant без модификаторов, saved, PIE-ok | 31+ | 64 | 87 002 | 3 165 252 | 16 581 | 3 268 899 (без финальных ответов) |
| 2026-12-18 | Claude Code (Opus 5.5) | GameAnalytics: воронка funnel:* (5 попыток, автозакрытие DNA, SG_J_Analytics), run:dna:reached_X:attempt_N вместо 100/500/1200, плейтайм playtime:total/session каждые 5 мин (до 600m); saved, не PIE; 12-19 справочник Systems/Analytics.md | 106+ | 222 | 464 332 | 18 852 780 | 113 137 | 19 430 471 (без финальных ответов) |
| 2026-12-22 | Claude Code (Opus 5.6) | Частичная награда за побочный квест: FinalMoney в B_JellyGameMode платит долю за полностью закрытые подзадачи; saved, не PIE | 14+ | 32 | 98 608 | 1 521 215 | 11 191 | 1 631 046 (без финальных ответов) |
| 2026-12-22 | Claude Code (Opus 5.6) | Перенос контента плагинов Jelly и AllienTookMyStaff в /Game (ветка feature/move-content-to-game): переименование, патч путей в ассетах, редиректы, ContentLayout.md; карты проверены headless, не PIE, не cook | 79+ | 156 | 554 448 | 17 773 942 | 102 030 | 18 430 576 (без финальных ответов) |
