-- Servatrice db migration from version 42 to version 43

-- Player-uploaded proxy art (DanFLewis/webatrice#277). The images are files under [proxyart] path, one per id;
-- a row says who uploaded which image for which card. The same picture from two players is one file, two rows.
CREATE TABLE IF NOT EXISTS `cockatrice_proxy_art` (
  `id` varchar(40) NOT NULL,
  `owner_id` int(7) unsigned zerofill NOT NULL,
  `card_name` varchar(200) NOT NULL,
  `created_at` datetime NOT NULL,
  PRIMARY KEY  (`id`, `owner_id`),
  KEY `owner_id` (`owner_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 DEFAULT COLLATE utf8mb4_unicode_ci;

UPDATE cockatrice_schema_version SET version=43 WHERE version=42;
