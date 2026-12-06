-- mod-ground-telegraphs 1.3: gossip options on a boss (start the fight, or talk) and a path on summon.
-- Self-contained and idempotent. Fresh installs also get summon_path from ground_telegraph_00_base.sql.

CREATE TABLE IF NOT EXISTS `ground_telegraph_gossip` (
  `entry` INT UNSIGNED NOT NULL COMMENT 'boss creature_template entry',
  `option_id` TINYINT UNSIGNED NOT NULL COMMENT 'gossip_menu_option.OptionID of the boss''s menu',
  `action` TINYINT UNSIGNED NOT NULL DEFAULT 1 COMMENT '1 = fight (turns faction, attacks the player); 2 = talk (credit, line, despawn)',
  `faction` INT UNSIGNED NOT NULL DEFAULT 14 COMMENT 'fight: the faction for the fight (the template faction comes back on evade / yield_home)',
  `credit` INT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'talk: kill credit of this entry to the player (0 = none)',
  `say` VARCHAR(255) NOT NULL DEFAULT '' COMMENT 'a line; with %s it is an emote',
  `despawn_s` INT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'talk: leaves after this many seconds (0 = stays)',
  `comment` VARCHAR(255) NOT NULL DEFAULT '',
  PRIMARY KEY (`entry`, `option_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='mod-ground-telegraphs: boss gossip options';

DROP PROCEDURE IF EXISTS `ground_telegraph_alter`;
DELIMITER //
CREATE PROCEDURE `ground_telegraph_alter`(IN tbl VARCHAR(64), IN col VARCHAR(64), IN want_present TINYINT, IN ddl TEXT)
BEGIN
    IF EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = tbl)
        AND (SELECT COUNT(*) FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = tbl AND COLUMN_NAME = col) <> want_present
    THEN
        SET @ground_telegraph_ddl = ddl;
        PREPARE s FROM @ground_telegraph_ddl;
        EXECUTE s;
        DEALLOCATE PREPARE s;
    END IF;
END//
DELIMITER ;

CALL `ground_telegraph_alter`('ground_telegraph_boss', 'summon_path', 1, 'ALTER TABLE `ground_telegraph_boss` ADD COLUMN `summon_path` INT UNSIGNED NOT NULL DEFAULT 0 COMMENT ''waypoint path walked when the boss is summoned (0 = none)'' AFTER `yield_home`');

DROP PROCEDURE `ground_telegraph_alter`;
