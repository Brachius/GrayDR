# Activity-settings migration ledger (2026-08-22 23:32)

## Tirax
### Added (0)
### Needs decision (7)
- sell_loot_money_on_hand: activities.keep_platinum? (unit conversion?) | lich value: "20 platinum"
- textbook: boolean enable; noun migrates via textbook_type | lich value: true
- pick_blind: pick blind-mode home unclear | lich value: false
- appraisal_training: app training driven by training_abilities now | lich value: ["art", "gear", "pouches"]
- sell_loot_pouch: activities.sell_gem_pouch? (semantics differ?) | lich value: false
- osrel_favor_god: favor_god field exists; semantics differ (OM orb god) | lich value: "Kerenhappuch"
- tithe: theurgy configuration home unclear | lich value: false

## Alaint
### Added (0)
### Needs decision (8)
- textbook: boolean enable; noun migrates via textbook_type | lich value: true
- train_with_burgle: master-train/burgle coordination not config-driven yet | lich value: true
- sell_loot_pouch: activities.sell_gem_pouch? (semantics differ?) | lich value: false
- sell_loot_money_on_hand: activities.keep_platinum? (unit conversion?) | lich value: "20 platinum"
- train_workorders: master-train rows drive workorders now | lich value: ["Tailoring", "Blacksmithing"]
- workorders_cash_on_hand: workorders.cash_on_hand_platinum (unit conversion?) | lich value: 20000
- blacksmithing_tools: crafting.forging_tools already used by forging_tools? | lich value: ["leather bellows", "tongs", "forging hammer"]
- repair_withdrawal_amount: repair-pickup port setting home unclear | lich value: 20000

## Dehaka
### Added (0)
### Needs decision (8)
- textbook: boolean enable; noun migrates via textbook_type | lich value: true
- repair_withdrawal_amount: repair-pickup port setting home unclear | lich value: 200000
- sell_loot_pouch: activities.sell_gem_pouch? (semantics differ?) | lich value: false
- sell_loot_money_on_hand: activities.keep_platinum? (unit conversion?) | lich value: "20 platinum"
- pick_blind: pick blind-mode home unclear | lich value: false
- workorder_cash_on_hand: workorders.cash_on_hand_platinum (unit conversion?) | lich value: 20000
- blacksmithing_tools: crafting.forging_tools already used by forging_tools? | lich value: ["bellows", "shovel", "tongs", "forging hammer"]
- buff_nonspells: barb ability buffs live in activities.barb_magic | lich value: {"barb_buffs" => ["Piranha", "Monkey", "Avalanche", "Tornado", "Earthquake", "Wildfire", "Tenacity"]}

## Jang
### Added (0)
### Needs decision (9)
- textbook: boolean enable; noun migrates via textbook_type | lich value: true
- sell_loot: activity is invoked by master-train; enable flag has no direct home | lich value: true
- sell_loot_pouch: activities.sell_gem_pouch? (semantics differ?) | lich value: false
- sell_loot_money_on_hand: activities.keep_platinum? (unit conversion?) | lich value: "20 platinum"
- pick_blind: pick blind-mode home unclear | lich value: false
- workorder_cash_on_hand: workorders.cash_on_hand_platinum (unit conversion?) | lich value: 100000
- train_workorders: master-train rows drive workorders now | lich value: ["Tailoring", "Blacksmithing", "Shaping"]
- work_order_disciplines: master-train rows drive disciplines now | lich value: ["Tailoring", "Blacksmithing", "Shaping"]
- appraisal_training: app training driven by training_abilities now | lich value: ["art", "gear"]

## Braxa
### Added (0)
### Needs decision (10)
- textbook: boolean enable; noun migrates via textbook_type | lich value: true
- sell_loot_pouch: activities.sell_gem_pouch? (semantics differ?) | lich value: false
- sell_loot_money_on_hand: activities.keep_platinum? (unit conversion?) | lich value: "20 platinum"
- pick_live_boxes: pick live-box home unclear | lich value: false
- training_box_list: locksmithing training source home unclear | lich value: ["training box"]
- consumable_lockboxes: pick consumables home unclear | lich value: ["keepsake box", "jewelry box"]
- prioritize_consumable_lockboxes: pick consumables home unclear | lich value: true
- workorder_cash_on_hand: workorders.cash_on_hand_platinum (unit conversion?) | lich value: 200000
- appraisal_training: app training driven by training_abilities now | lich value: ["pouches", "gear"]
- pray_to_chadatru: theurgy configuration home unclear | lich value: true

## No GrayDR home yet (feature not ported; identical for all characters)
- adjustable_tongs
- alchemy_room
- autostarts
- caravan_coins_on_hand
- caravan_training_skills
- cornmaze_containers
- enchanting_room
- footwear
- hollow_eve_junk
- hollow_eve_loot_container
- listen
- log_directory
- lumber_quantity
- master_trainer
- maze_junk
- mine_use_packet
- mine_while_training
- mines_to_mine
- mining_buddy_mine_every_room
- mining_buddy_vein_list
- mining_implement
- mining_skip_populated
- outdoor_room
- pet_boxes_on_hand
- ritual_focus
- sanowret_no_use_scripts
- script_watch_display_arguments
- script_watch_display_hidden
- script_watch_enable_links
- script_watch_ignored_scripts
- script_watch_script_postfix
- script_watch_script_prefix
- script_watch_script_separator
- tome_settings
- trade_contract_container
- vault_scrolls_keep
- waggle_force_cambrinth
- worn_instrument
- yarn_quantity