/** @file t6u_bookkeeping_storesvar_test.cpp
 *  @brief TRAIN-T6U-BOOKKEEPING-STORESVAR: StoreSVar expression shapes and Bookkeeping memory links, resolved and
 *         undone by the server.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// The resolve notice's reason (RESOLVE_REFUSED says why nothing changed).
QString noticeText(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    return {};
}

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // CountSVar with a plain amount (A-Maelstrom Muse, Sigarda's Splendor) and with an SVar operand (Spark Fiend).
    {"countsvar", "Name:Store Plain SVar Spell\nManaCost:G\nTypes:Sorcery\n"
                  "A:SP$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Base | SubAbility$ DBLife\n"
                  "SVar:Base:Count$Valid Creature.YouCtrl\n"
                  "SVar:X:Number$0\n"
                  "SVar:DBLife:DB$ GainLife | LifeAmount$ X\n"},
    {"countsvarop", "Name:Store SVar Operand Spell\nManaCost:G\nTypes:Sorcery\n"
                    "A:SP$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Base/Minus.Other | SubAbility$ DBLife\n"
                    "SVar:Base:Count$Valid Creature.YouCtrl\n"
                    "SVar:Other:Number$1\n"
                    "SVar:X:Number$0\n"
                    "SVar:DBLife:DB$ GainLife | LifeAmount$ X\n"},
    // Calculate with no operator (Soulgorger Orgg, Divine Deflection): the plain amount itself.
    {"calcplain", "Name:Store Plain Calculate Spell\nManaCost:G\nTypes:Sorcery\n"
                  "A:SP$ StoreSVar | SVar$ X | Type$ Calculate | Expression$ Base | SubAbility$ DBLife\n"
                  "SVar:Base:Count$Valid Creature.YouCtrl\n"
                  "SVar:X:Number$0\n"
                  "SVar:DBLife:DB$ GainLife | LifeAmount$ X\n"},
    // Count reads Forge's bare expression with the `Count$` prefix (Cosima, To the Slaughter).
    {"countprefix", "Name:Store Count Prefix Spell\nManaCost:G\nTypes:Sorcery\n"
                    "A:SP$ StoreSVar | SVar$ X | Type$ Count | Expression$ Valid Creature.YouCtrl | SubAbility$ DBLife\n"
                    "SVar:X:Number$0\n"
                    "SVar:DBLife:DB$ GainLife | LifeAmount$ X\n"},
    // Bookkeeping RememberAll$ (Day of Black Sun): remember every matching permanent, then act on Remembered.
    {"remember", "Name:Remember All Spell\nManaCost:G\nTypes:Sorcery\n"
                 "A:SP$ Bookkeeping | RememberAll$ Creature.YouCtrl | SubAbility$ DBMove\n"
                 "SVar:DBMove:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | "
                 "ChangeType$ Card.IsRemembered\n"},
    // Bookkeeping ImprintCards$ (Faerie Artisans): the remembered cards become imprinted, read as Imprinted.
    {"imprint", "Name:Imprint Remembered Spell\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ Bookkeeping | RememberAll$ Creature.YouCtrl | SubAbility$ DBImprint\n"
                "SVar:DBImprint:DB$ Bookkeeping | ImprintCards$ Remembered | SubAbility$ DBMove\n"
                "SVar:DBMove:DB$ ChangeZone | Defined$ Imprinted | Origin$ Battlefield | Destination$ Exile\n"},
    // Bookkeeping RememberAll$ with RememberZone$: every matching card of that zone.
    {"zoneremember", "Name:Remember Zone Spell\nManaCost:G\nTypes:Sorcery\n"
                     "A:SP$ Bookkeeping | RememberAll$ Card | RememberZone$ Graveyard | SubAbility$ DBMove\n"
                     "SVar:DBMove:DB$ ChangeZoneAll | Origin$ Graveyard | Destination$ Exile | "
                     "ChangeType$ Card.IsRemembered\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Store Plain SVar Spell", "main");
    deck.addCard("Store SVar Operand Spell", "main");
    deck.addCard("Store Plain Calculate Spell", "main");
    deck.addCard("Store Count Prefix Spell", "main");
    deck.addCard("Remember All Spell", "main");
    deck.addCard("Imprint Remembered Spell", "main");
    deck.addCard("Remember Zone Spell", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T6uBookkeepingStoresvarTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST_F(T6uBookkeepingStoresvarTest, CountSvarReadsAPlainAmount)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Store Plain SVar Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 42);

    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(T6uBookkeepingStoresvarTest, CountSvarOperandMayBeAnSVar)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Store SVar Operand Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    // Two bears minus the stored 1.
    EXPECT_EQ(players[0]->getLifeTotal(), 41);
}

TEST_F(T6uBookkeepingStoresvarTest, CalculateReadsAPlainAmount)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Store Plain Calculate Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 41);
}

TEST_F(T6uBookkeepingStoresvarTest, CountReadsTheBareExpression)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Store Count Prefix Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
}

TEST_F(T6uBookkeepingStoresvarTest, RememberAllFeedsTheNextLinkAndUndoes)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    Server_Card *spell = put(players[0], QStringLiteral("Remember All Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);

    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(T6uBookkeepingStoresvarTest, ImprintCardsKeepsTheRememberedCards)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Imprint Remembered Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);
}

TEST_F(T6uBookkeepingStoresvarTest, RememberZoneScansThatZone)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Remember Zone Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1); // the spell itself
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);
}
