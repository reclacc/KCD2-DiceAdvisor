# Каталог блях Steam 1.5.6

Все 36 записей DiceBadge из XML-членов установленного Data/Tables.pak: 35 в Libs/Tables/item/item.xml и одна в item__test.xml. Английское и русское отображаемые названия, ключи и описания проверены по последней колонке соответствующих строк text_ui_items.xml в English_xml.pak и Russian_xml.pak. Эффекты ниже пересказаны. Числа отражают описания предметов и требуют отдельной проверки реализации движком.

Type обозначает уровень: 0 — олово (plumb), 1 — серебро (silver), 2 — золото (gold). SubType обозначает семейство из dice_badge_subtype.xml. Классификация указана по тому, какую часть математической модели меняет эффект. Дополнительное действие означает отдельный вариант выбора, доступность которого зависит от фазы и заряда.

## 0. Headstart

Влияние на решатель — начальный счёт.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Tin Headstart badge / Оловянная бляха преимущества | 0 (олово) / 0 | `HeadStartDiceBadgePlumb` · `a16e6c86-2970-4106-a25b-9f4ffa181972` | `ui_mn_headstart_dice_badge_plumb` / `ui_headstart_plumb` | Малый стартовый перевес. В v5 экспериментально наблюдалось +100 в первом готовом счёте без отмены. При расчёте использовать уже записанный счёт. |
| Silver Headstart badge / Серебряная бляха преимущества | 1 (серебро) / 0 | `HeadStartDiceBadgeSilver` · `34a822bc-21b5-4b7f-9088-be794b94d4e3` | `ui_mn_headstart_dice_badge_silver` / `ui_headstart_silver` | Средний стартовый перевес в очках. Значение бонуса не указано. |
| Gold Headstart badge / Золотая бляха преимущества | 2 (золото) / 0 | `HeadStartDiceBadgeGold` · `b9d08c7e-94cf-48ea-a82e-6abdf8c48b33` | `ui_mn_headstart_dice_badge_gold` / `ui_headstart_gold` | Большой стартовый перевес в очках. Значение бонуса не указано. |

## 1. Formations

Влияние на решатель — начисляемые очки.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Carpenter's Advantage badge / Бляха отличия плотника | 0 (олово) / 1 | `FormationsDiceBadgePlumb` · `f953cb01-8f55-4075-a16a-f1e3a4001a9e` | `ui_mn_formations_dice_badge_plumb` / `ui_formations_plumb` | Добавляет комбинацию «Разрез» (3+5). Очки комбинации не указаны. |
| Executioner's Advantage badge / Бляха отличия палача | 1 (серебро) / 1 | `FormationsDiceBadgeSilver` · `a16e6c86-2970-4106-a25b-9e4ffa181972` | `ui_mn_formations_dice_badge_silver` / `ui_formations_silver` | Добавляет комбинацию «Виселица» (4+5+6). Очки комбинации не указаны. |
| Priest's Advantage badge / Бляха отличия священника | 2 (золото) / 1 | `FormationsDiceBadgeGold` · `d9d807a4-58d1-4504-a904-7c2c8d15c092` | `ui_mn_formations_dice_badge_gold` / `ui_formations_gold` | Добавляет комбинацию «Око» (1+3+5). Очки комбинации не указаны. |

## 2. Null

Влияние на решатель — прочие эффекты.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Tin Defence badge / Оловянная бляха защиты | 0 (олово) / 2 | `NullDiceBadgePlumb` · `b16e6c86-2970-4106-a25b-9e4ffa181972` | `ui_mn_null_dice_badge_plumb` / `ui_null_plumb` | Отменяет эффект бляхи соперника того же уровня. Лимит в описании не указан. |
| Silver Defence badge / Серебряная бляха защиты | 1 (серебро) / 2 | `NullDiceBadgeSilver` · `f654fdda-783a-4460-8c66-a6d2b5927820` | `ui_mn_null_dice_badge_silver` / `ui_null_silver` | Отменяет эффект бляхи соперника того же уровня. Лимит в описании не указан. |
| Gold Defence badge / Золотая бляха защиты | 2 (золото) / 2 | `NullDiceBadgeGold` · `b26e6c86-2970-4106-a25b-9e4ffa181972` | `ui_mn_null_dice_badge_gold` / `ui_null_gold` | Отменяет эффект бляхи соперника того же уровня. Лимит в описании не указан. |

## 3. ExtraValue

Влияние на решатель — начисляемые очки.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Gold Emperor's badge / Золотая бляха императора | 2 (золото) / 3 | `ExtraValuebadgeGold` · `24da7902-d6be-4410-b774-e8907fe71714` | `ui_mn_extra_value_dice_badge_gold` / `ui_extra_value_gold` | Тройные очки за сочетание 1+1+1. |

## 4. Antibust

Влияние на решатель — дополнительные перебросы и действия.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Tin Resurrection badge / Оловянная бляха воскрешения | 0 (олово) / 4 | `AntibustDiceBadgePlumb` · `859204c7-683e-4238-97d6-dafcd7aec3ed` | `ui_mn_antibust_dice_badge_plumb` / `ui_antibust_plumb` | Переброс после неудачного броска. Лимит за партию: 1. |
| Silver Resurrection badge / Серебряная бляха воскрешения | 1 (серебро) / 4 | `AntiBustDiceBadgeSilver` · `3acd1712-9ab9-44f1-a0c9-275e89f1b2c3` | `ui_mn_antibust_dice_badge_silver` / `ui_antibust_silver` | Переброс после неудачного броска. Лимит за партию: 2. |
| Gold Resurrection badge / Золотая бляха воскрешения | 2 (золото) / 4 | `AntibustDiceBadgeGold` · `b26e6c86-2970-4106-a25b-9e4ffa181979` | `ui_mn_antibust_dice_badge_gold` / `ui_antibust_gold` | Переброс после неудачного броска. Лимит за партию: 3. |

## 5. DoubleTake

Влияние на решатель — начисляемые очки и дополнительные действия.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Tin Doppelganger badge / Оловянная бляха удвоения | 0 (олово) / 5 | `DoubleTakeDicebadgePlumb` · `a16e6c86-2970-4106-a25b-9b4ffa181972` | `ui_mn_test_dice_badge` / `ui_test_dice_badge` | Удваивает очки последнего броска. Лимит за партию: 1. Запись из item__test.xml. В v5 соперник наблюдался с Type=0/SubType=5; пользователь сообщил это название. GUID в модели не считывался; доступность предмета для игрока остаётся неизвестной. |
| Silver Doppelganger badge / Серебряная бляха удвоения | 1 (серебро) / 5 | `DoubleTakeDiceBadge` · `a16e6c86-2970-4106-a25b-9f4ffa181982` | `ui_mn_double_take_dice_badge_silver` / `ui_double_take_silver` | Удваивает очки последнего броска. Лимит за партию: 2. |
| Gold Doppelganger badge / Золотая бляха удвоения | 2 (золото) / 5 | `DoubleTakeDiceBadgeGold` · `1ee30641-d703-4556-80d9-db9ece7cbfd3` | `ui_mn_double_take_dice_badge_gold` / `ui_double_take_gold` | Удваивает очки последнего броска. Лимит за партию: 3. |

## 6. Multiplier

Влияние на решатель — начисляемые очки и дополнительные действия.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Tin Warlord badge / Оловянная бляха военачальника | 0 (олово) / 6 | `MultiplierDiceBadgePlumb` · `f16e6c86-2970-4106-a25b-9f4ffa181983` | `ui_mn_multiplier_dice_badge_plumb` / `ui_multiplier_plumb` | Очки хода умножаются на 1,25. Лимит за партию: 1. |
| Silver Warlord badge / Серебряная бляха военачальника | 1 (серебро) / 6 | `MultiplierDiceBadgeSilver` · `140fae91-d3dd-44e7-b51f-7b335644631c` | `ui_mn_multiplier_dice_badge_silver` / `ui_multiplier_silver` | Очки хода умножаются на 1,5. Лимит за партию: 1. |
| Gold Warlord badge / Золотая бляха военачальника | 2 (золото) / 6 | `MultiplierDiceBadgeGold` · `a16e6c86-2970-4106-a25b-9f4ffa181983` | `ui_mn_multiplier_dice_badge_gold` / `ui_multiplier_gold` | Очки хода умножаются на 2. Лимит за партию: 1. |

## 7. ExtraDice

Влияние на решатель — размер пула и дополнительные действия.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Tin Might badge / Оловянная бляха силы | 0 (олово) / 7 | `ExtraDiceBadgePlumb` · `6b6575d6-a553-43a3-9ad1-5ccc900e23ad` | `ui_mn_extra_dice_dice_badge_plumb` / `ui_extra_dice_plumb` | Добавляет одну кость к броску. Лимит за партию: 1. |
| Bird King's badge / Бляха короля птиц | 1 (серебро) / 7 | `BirdKingBadge` · `b7e10a4a-08f8-4582-b71e-b562c72fe8da` | `ui_mn_bird_king_badge` / `ui_bird_king_badge` | Добавляет одну кость к броску. Лимит за партию: 2. |
| Silver Might badge / Серебряная бляха силы | 1 (серебро) / 7 | `ExtraDicebadgeSilver` · `a16e6c86-2970-4106-a25b-9b4ffa181977` | `ui_mn_extra_dice_dice_badge` / `ui_extra_dice_dice_badge` | Добавляет одну кость к броску. Лимит за партию: 2. |
| Gold Might badge / Золотая бляха силы | 2 (золото) / 7 | `ExtraDiceBadgeGold` · `6d2453f5-e251-4604-ae1e-863322604399` | `ui_mn_extra_dice_dice_badge_gold` / `ui_extra_dice_gold` | Добавляет одну кость к броску. Лимит за партию: 3. |

## 8. RerollDice

Влияние на решатель — дополнительные перебросы и действия.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Tin Fortune badge / Оловянная бляха фортуны | 0 (олово) / 8 | `RerollDiceBadgePlumb` · `3b1384f8-36bf-453b-8f17-66fb360a72f9` | `ui_mn_reroll_dice_dice_badge_plumb` / `ui_reroll_dice_plumb` | После броска можно перебросить до 1 выбранных костей. Лимит за партию: 1. |
| Silver Fortune badge / Серебряная бляха фортуны | 1 (серебро) / 8 | `RerollDiceBadgeSilver` · `8a88ac39-471b-4088-8826-5a47adf6c16c` | `ui_mn_reroll_dice_dice_badge_silver` / `ui_reroll_dice_silver` | После броска можно перебросить до 2 выбранных костей. Лимит за партию: 1. |
| Gold Wedding badge / Золотая свадебная бляха | 2 (золото) / 8 | `MatrimoniumBadge` · `bb8ecc03-acc5-4ae6-8459-163fb3f8af39` | `ui_mn_matrimonium_badge` / `ui_matrimonium_badge` | После броска можно перебросить до 3 выбранных костей. Лимит за партию: 1. |
| Gold Fortune badge / Золотая бляха фортуны | 2 (золото) / 8 | `RerollDicebadgeGold` · `d55221a0-e40c-11ec-8fea-0242ac120002` | `ui_mn_reroll_dice_dice_badge_gold` / `ui_reroll_dice_gold` | После броска можно перебросить до 3 выбранных костей. Лимит за партию: 1. |

## 9. SetDice

Влияние на решатель — изменение граней и дополнительные действия.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Tin Transmutation badge / Оловянная бляха превращения | 0 (олово) / 9 | `SetDiceDiceBadgePlumb` · `a0a9d335-44c5-4664-af92-558cf97d8283` | `ui_mn_set_dice_dice_badge_plumb` / `ui_set_dice_plumb` | После броска меняет грань одной выбранной кости на 3. Лимит за партию: 1. |
| Silver Transmutation badge / Серебряная бляха превращения | 1 (серебро) / 9 | `SetDiceDiceBadgeSilver` · `57ddd40b-3fbd-4bb3-8556-0f9ee5247f40` | `ui_mn_set_dice_dice_badge_silver` / `ui_set_dice_silver` | После броска меняет грань одной выбранной кости на 5. Лимит за партию: 1. |
| Gold Transmutation badge / Золотая бляха превращения | 2 (золото) / 9 | `SetDiceDiceBadgeGold` · `f16e6c86-2970-4106-a21c-9f4ffa181983` | `ui_mn_set_dice_dice_badge_gold` / `ui_set_dice_gold` | После броска меняет грань одной выбранной кости на 1. Лимит за партию: 1. |

## 10. RerollPips

Влияние на решатель — дополнительные перебросы и действия.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Silver Swap-out badge / Серебряная бляха обмена | 1 (серебро) / 10 | `RerollPipsBadgeSilver` · `0e292c1d-5d8b-4030-9b47-9dfc0779b095` | `ui_mn_reroll_pips_dice_badge_silver` / `ui_reroll_pips_silver` | Перебрасывает одну выбранную кость. Лимит за партию: 1. |
| Gold Swap-out badge / Золотая бляха обмена | 2 (золото) / 10 | `RerollPipsbadgeGold` · `6692bde3-cd11-48e6-a796-06e6cda4a690` | `ui_mn_reroll_pips_dice_badge_gold` / `ui_reroll_pips_gold` | Перебрасывает две кости одинакового достоинства. Лимит за партию: 1. |

## 11. BoostSixes

Влияние на решатель — начисляемые очки.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Gold Tyche badge / Золотая бляха Тихеи | 2 (золото) / 11 | `ziskejOdznacek_tycheGoldBadge` · `44cd24ab-28c5-4835-bd45-3bd87c49a89f` | `ui_nm_tyche_gold_badge` / `ui_tyche_Gold_Badge` | Двойные очки за три шестёрки по описанию. |

## 12. Balatro

Влияние на решатель — изменение граней и дополнительные действия.

| Английское название / русское название | Type / SubType | Name и GUID | Ключи UIName / UIInfo | Эффект по описанию |
|---|---|---|---|---|
| Tin Balatro's badge / Оловянная бляха балатро | 0 (олово) / 12 | `BalatroBadgePlumb` · `dd9d4349-9713-4a79-960c-859e60ed2e13` | `ui_mn_balatro_badge_plumb` / `ui_balatro_badge_plumb` | Меняет грань на символ джокера или головы дьявола у кости с такой стороной. Лимит за партию: 1. |
| Silver Balatro's badge / Серебряная бляха балатро | 1 (серебро) / 12 | `BalatroBadgeSilver` · `48fd950c-294c-439c-96f3-2d6baf88ceb6` | `ui_mn_balatro_badge_silver` / `ui_balatro_badge_silver` | Меняет грань на символ джокера или головы дьявола у кости с такой стороной. Лимит за партию: 2. |
| Gold Balatro's badge / Золотая бляха балатро | 2 (золото) / 12 | `BalatroBadgeGold` · `493e9946-4ec1-40ca-bde2-07fa5fa40307` | `ui_mn_balatro_badge_gold` / `ui_balatro_badge_gold` | Меняет грань на символ джокера или головы дьявола у кости с такой стороной. Лимит за партию: 3. |

## Сопоставление с решателем и доступность в v15

Повторное чтение установленного Data/Tables.pak подтвердило 36 строк и четыре источника: item.xml, item__test.xml, dice_badge_type.xml и dice_badge_subtype.xml в Libs/Tables/item/. У строк DiceBadge есть Name, Id, Type, SubType и ключи локализации. Отдельных атрибутов для числа зарядов, силы эффекта или начисления очков нет. Числа в каталоге выше взяты из локализованных описаний. Они обозначают статические правила или лимит партии, а не оставшиеся применения. Пара Type/SubType различает семейство и уровень. У Bird King и Silver Might, а также у Gold Wedding и Gold Fortune, пары совпадают. GUID в снимке отсутствует.

Таблица ниже присоединяется по Type/SubType к каждой записи каталога выше. Названия режимов приведены для Python и соответствующих C++ Badge. Текущий встроенный адаптер получает оснащение, тип, подтип, записанные очки и сырой операнд. Наблюдаемые остаток применений, доступность активации и факт отмены для общего случая отсутствуют. Python требует явный остаток для точного расчёта текущей позиции; C++ передаёт остаток отдельным аргументом rank.

| SubType | Модель Python / C++ | Необходимые параметры и допуск v15 |
|---|---|---|
| 0 Headstart | headstart | Оловянный эффект учтён через записанный счёт. Серебро и золото оставлены за пределами проверенного допуска. |
| 1 Formations | cut / gallows / eye | Комбинации известны. Для модели нужна точная стоимость special_score, которой нет в таблице предмета, плюс достоверное состояние эффекта. |
| 2 Null | defence и флаг cancelled | Нужен факт отмены и её цель. Сырой операнд не идентифицирует отмену. В том числе блокирует приближённый расчёт. |
| 3 ExtraValue | emperor | Множитель описан. Для живого подключения нужно подтвердить активность и правила сочетания с игровым matcher. |
| 4 Antibust | resurrection | Нужны оставшиеся применения и контекст, в котором разрешён повтор после неудачи. |
| 5 DoubleTake | doppelganger | Нужны оставшиеся применения и применимость к текущему броску владельца. v15 игнорирует в race только оловянную бляху соперника с явным предупреждением. Собственная блокирует расчёт. |
| 6 Multiplier | warlord | Уровень задаёт множитель; нужен остаток и доступность активации. |
| 7 ExtraDice | might / bird-king | Нужны остаток, доступность и достоверное распределение дополнительной кости. |
| 8 RerollDice | fortune / wedding | Уровень описывает максимальный размер переброса. Нужен текущий остаток и допустимость действия. |
| 9 SetDice | transmute | Из уровня следует целевая грань. Нужны остаток и допустимость выбранной кости. |
| 10 RerollPips | swap | Из уровня следуют правила выбора. Нужен остаток и актуальная допустимость. |
| 11 BoostSixes | tyche | Множитель описан. Для живого подключения нужно подтвердить активность и сочетание с игровым matcher. |
| 12 Balatro | отдельного эффекта нет | Нужны подтверждённые карта граней джокера, остаток и доступность. Поддержка вероятностей джокера в ядре сама по себе не реализует эту бляху. |

Таблицы не закрывают этих пробелов. В v15 допуск ограничен проверенным оловянным Headstart и приближением для оловянного Doppelganger соперника. Начисление Doppelganger относится к последнему броску владельца. Расчёт текущего броска Генри сохраняет его собственные правила, а стратегическая оценка race опускает преимущество соперника в будущих ходах. Подсказка маркируется Approximate advice: opponent badge ignored. Смена наблюдаемых блях создаёт новый ключ для результата и кеша. Справочник для сверки описаний — [INARA](https://inara.cz/kingdom-come-2/items-dice/).

## v16

Обычный расчёт после отмены Tin Headstart оловянной Tin Defence проверен в игре. Допуск действует для подтверждённой пары и не распространяется на другие эффекты Defence. The advisor uses the recorded score and emits approximate=false. Unknown operands, unmatched tiers and other Defence combinations remain gated.
