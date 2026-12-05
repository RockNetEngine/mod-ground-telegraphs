-- mod-ground-telegraphs 1.2: ground_telegraph_boss.yield_home (a sparring boss walks home after yielding instead of leaving).
-- Self-contained and idempotent (does nothing when the column is already there).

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

CALL `ground_telegraph_alter`('ground_telegraph_boss', 'yield_home', 1, 'ALTER TABLE `ground_telegraph_boss` ADD COLUMN `yield_home` TINYINT UNSIGNED NOT NULL DEFAULT 0 COMMENT ''1 = after yielding it walks home and is itself again (no despawn)'' AFTER `yield_say`');

DROP PROCEDURE `ground_telegraph_alter`;
