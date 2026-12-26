/** @file t8_kw_stickersheet_p1_test.cpp
 *  @brief STICKERSHEET p1: a sticker sheet reads into stickers, and a card keeps a list of the stickers put on it,
 *  cleared when it changes zone.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abstract_player.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class StickerSheetTest : public ::testing::Test
{
protected:
    ServerInfo_User user;
    FakeServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    GameConfig config{.creatorInfo = user,
                      .gameId = 1,
                      .description = QString(),
                      .password = QString(),
                      .maxPlayers = 2,
                      .gameTypes = QList<int>(),
                      .onlyBuddies = false,
                      .onlyRegistered = false,
                      .spectatorsAllowed = false,
                      .spectatorsNeedPassword = false,
                      .spectatorsCanTalk = false,
                      .spectatorsSeeEverything = false,
                      .startingLifeTotal = 20,
                      .shareDecklistsOnLoad = false};
    Server_Game game{config, &room};
    Server_AbstractPlayer player{&game, 1, user, false, nullptr};
    Server_CardZone hand{&player, ZoneNames::HAND, false, ServerInfo_Zone::PublicZone};
    Server_CardZone table{&player, ZoneNames::TABLE, true, ServerInfo_Zone::PublicZone};
    Server_CardZone grave{&player, ZoneNames::GRAVE, false, ServerInfo_Zone::PublicZone};
    Server_Card *card = nullptr;

    void SetUp() override
    {
        card = new Server_Card({"Grizzly Bears", "bears"}, player.newCardId(), 0, 0);
        hand.insertCard(card, 0, 0);
    }
};

const char *const SHEET = "Name:Test Sheet\nManaCost:no cost\nTypes:Stickers\n"
                          "K:StickerSheet:STK1,STK2,STK3,STK4\n"
                          "SVar:STK1:Kind$ Name | Word$ Hot Dog\n"
                          "SVar:STK2:Kind$ Art\n"
                          "SVar:STK3:Kind$ Ability | Tickets$ 3 | Text$ Flying | Keywords$ Flying\n"
                          "SVar:STK4:Kind$ PT | Tickets$ 2 | Power$ 1 | Toughness$ 4\n";

} // namespace

TEST(StickerSheetParse, ReadsEachStickerOfTheSheetInOrder)
{
    const rules::CardFace face = rules::CardScript::parse(QString::fromLatin1(SHEET)).faces[0];
    ASSERT_EQ(face.keywords.size(), 1);
    const QList<rules::StickerSpec> sheet = rules::parseStickerSheet(face.keywords[0], face.svars);
    ASSERT_EQ(sheet.size(), 4);
    EXPECT_EQ(sheet[0].label(), QStringLiteral("Name:Hot Dog"));
    EXPECT_EQ(sheet[1].label(), QStringLiteral("Art"));
    EXPECT_EQ(sheet[2].label(), QStringLiteral("Ability:Flying"));
    EXPECT_EQ(sheet[2].tickets, 3);
    EXPECT_EQ(sheet[2].keywords, QStringLiteral("Flying"));
    EXPECT_EQ(sheet[3].label(), QStringLiteral("PT:1/4"));
    EXPECT_EQ(sheet[3].tickets, 2);
}

TEST(StickerSheetParse, ASheetNamingAMissingOrUnknownStickerIsNotRead)
{
    EXPECT_TRUE(rules::parseStickerSheet(QStringLiteral("StickerSheet:STK1"), {}).isEmpty());
    EXPECT_TRUE(rules::parseStickerSheet(QStringLiteral("StickerSheet:STK1"), {{"STK1", "Kind$ Hologram"}}).isEmpty());
    EXPECT_TRUE(rules::parseStickerSheet(QStringLiteral("Flying"), {{"STK1", "Kind$ Art"}}).isEmpty());
}

TEST(StickerSheetParse, TheKeywordRowIsRead)
{
    for (const rules::KeywordAutomation &row : rules::keywordAutomationTable()) {
        if (row.family == QLatin1String("StickerSheet")) {
            EXPECT_EQ(row.kind, rules::KeywordKind::Read);
        }
    }
}

TEST_F(StickerSheetTest, ACardStartsWithNoStickersAndKeepsThoseAdded)
{
    EXPECT_TRUE(card->getStickers().isEmpty());
    card->addSticker(QStringLiteral("Name:Hot Dog"));
    card->addSticker(QStringLiteral("PT:1/4"));
    EXPECT_EQ(card->getStickers(), (QStringList{"Name:Hot Dog", "PT:1/4"}));
}

TEST_F(StickerSheetTest, StickersStayThroughEveryPublicZone)
{
    card->addSticker(QStringLiteral("Art"));
    for (const char *zone : {ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::STACK, ZoneNames::TABLE}) {
        card->resetOnZoneChange(ZoneNames::TABLE, zone, QLatin1String(zone) != QLatin1String(ZoneNames::TABLE));
        EXPECT_EQ(card->getStickers(), QStringList{"Art"}) << zone;
    }
}

TEST_F(StickerSheetTest, StickersAreRemovedWhenTheCardGoesToAHandOrLibrary)
{
    for (const char *zone : {ZoneNames::HAND, ZoneNames::DECK}) {
        card->addSticker(QStringLiteral("Art"));
        card->resetOnZoneChange(ZoneNames::GRAVE, zone, true);
        EXPECT_TRUE(card->getStickers().isEmpty()) << zone;
    }
}

TEST(StickerSheetParse, AStickerSheetCardStillReportsAGap)
{
    const rules::CardFace face = rules::CardScript::parse(QString::fromLatin1(SHEET)).faces[0];
    bool seen = false;
    for (const rules::KeywordSupport &read : rules::checkSupport(face).keywordLines) {
        if (read.family == QLatin1String("StickerSheet")) {
            seen = true;
            EXPECT_FALSE(read.reasons.isEmpty());
        }
    }
    EXPECT_TRUE(seen);
}
