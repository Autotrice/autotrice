-- Servatrice db migration from version 41 to version 42

-- Admins can disable an account: its logins are refused, its data is kept.
ALTER TABLE `cockatrice_users`
  ADD COLUMN `disabled` tinyint(1) NOT NULL DEFAULT 0 AFTER `active`;

-- Every admin view of and action on an account, for the admin user pages.
CREATE TABLE IF NOT EXISTS `cockatrice_admin_log` (
  `id` int(7) unsigned zerofill NOT NULL auto_increment,
  `created_at` datetime NOT NULL,
  `admin_name` varchar(35) NOT NULL,
  `action` varchar(35) NOT NULL,
  `target_name` varchar(35) NOT NULL DEFAULT '',
  `details` varchar(255) NOT NULL DEFAULT '',
  PRIMARY KEY  (`id`),
  KEY `target_name` (`target_name`),
  KEY `created_at` (`created_at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 DEFAULT COLLATE utf8mb4_unicode_ci;

UPDATE cockatrice_schema_version SET version=42 WHERE version=41;
