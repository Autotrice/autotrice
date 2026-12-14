-- Servatrice db migration from version 43 to version 44

CREATE TABLE IF NOT EXISTS `cockatrice_server_icon` (
  `id_server` tinyint(3) NOT NULL,
  `icon_png` mediumblob,
  `icon_url` varchar(1024) NOT NULL DEFAULT '',
  `icon_hash` varchar(64) NOT NULL,
  `updated_at` datetime NOT NULL,
  `updated_by` varchar(35) NOT NULL DEFAULT '',
  PRIMARY KEY (`id_server`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 DEFAULT COLLATE utf8mb4_unicode_ci;

UPDATE cockatrice_schema_version SET version=44 WHERE version=43;
