/** @file undo_move_old_id_test.cpp
 *  @brief Undo of a move gives the card back the id it had before the move, whatever the zones or face-down flag:
 *         Magar of the Magic Strings (real script), face-down destinations, manifest, and ChangeZoneAll.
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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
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

QString realScript(const QString &relative)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"divination", "Name:Divination\nManaCost:2 U\nTypes:Sorcery\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"fdbf",
     "Name:Test FaceDown Battlefield\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Card.YouOwn | Origin$ Graveyard | Destination$ Battlefield | FaceDown$ True\n"},
    {"fdex", "Name:Test FaceDown Exile\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Exile | ExileFaceDown$ True\n"},
    {"manifest", "Name:Test Manifester\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Manifest | Amount$ 1\n"},
    {"rise",
     "Name:Test Rise\nManaCost:7 B B\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True\n"},
    {"jar", "Name:Test Exile Hands\nManaCost:3 U\nTypes:Sorcery\n"
            "A:SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand | Destination$ Exile | ExileFaceDown$ True\n"},
};

class UndoMoveOldIdTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    QStringList extraDeck;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck().toStdString());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    QString makeDeck() const
    {
        DeckList deck;
        for (const QString &name : extraDeck) {
            deck.addCard(name, "main");
        }
        for (int i = 0; i < 20; ++i) {
            deck.addCard(QStringLiteral("Forest"), "main");
        }
        return deck.writeToString_Native();
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *fromZone = zone(player, from);
            const QList<Server_Card *> cards = fromZone->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, fromZone, {&move}, zone(player, to), 0, 0), Response::RespOk);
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(from->getZone()->getName().toStdString());
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

TEST_F(UndoMoveOldIdTest, MagarReturnsTargetToGraveyardWithItsOldId)
{
    const QString magar = realScript(QStringLiteral("m/magar_of_the_magic_strings.txt"));
    if (magar.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    server.library.addScript(QStringLiteral("magar_of_the_magic_strings"), magar);
    extraDeck << QStringLiteral("Divination") << QStringLiteral("Magar of the Magic Strings");
    startGame();

    Server_Card *magarCard = put(players[0], QStringLiteral("Magar of the Magic Strings"), ZoneNames::TABLE);
    ASSERT_NE(magarCard, nullptr);
    Server_Card *divination = put(players[0], QStringLiteral("Divination"), ZoneNames::GRAVE);
    ASSERT_NE(divination, nullptr);
    const int oldId = divination->getId();
    EXPECT_EQ(oldId, 0) << "Divination is the first card of the deck";

    GameEventStorage ges;
    Command_ActivateAbility activate;
    activate.set_card_id(magarCard->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    Server_Card *ability = stackTop(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(players[0], ability, divination), Response::RespOk);
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);

    ASSERT_EQ(divination->getZone()->getName(), QString(ZoneNames::TABLE));
    ASSERT_TRUE(divination->getFaceDown());
    EXPECT_NE(divination->getId(), oldId);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(divination->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(divination->getId(), oldId);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(oldId), divination);
}

TEST_F(UndoMoveOldIdTest, FaceDownBattlefieldRestoresOldId)
{
    extraDeck << QStringLiteral("Test FaceDown Battlefield") << QStringLiteral("Test Bear");
    startGame();
    Server_Card *target = put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(target, nullptr);
    const int oldId = target->getId();
    Server_Card *spell = put(players[0], QStringLiteral("Test FaceDown Battlefield"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(target->getZone()->getName(), QString(ZoneNames::TABLE));
    ASSERT_TRUE(target->getFaceDown());
    EXPECT_NE(target->getId(), oldId);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(target->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(target->getId(), oldId);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(oldId), target);
}

TEST_F(UndoMoveOldIdTest, FaceDownExileRestoresOldId)
{
    extraDeck << QStringLiteral("Test FaceDown Exile");
    startGame();
    // The top card of the library is the one the spell exiles face down.
    ASSERT_FALSE(zone(players[0], ZoneNames::DECK)->getCards().isEmpty());
    Server_Card *top = zone(players[0], ZoneNames::DECK)->getCards().first();
    const int oldId = top->getId();
    Server_Card *spell = put(players[0], QStringLiteral("Test FaceDown Exile"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    Server_Card *exiled = zone(players[0], ZoneNames::EXILE)->getCards().first();
    ASSERT_TRUE(exiled->getFaceDown());
    EXPECT_NE(exiled->getId(), oldId);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(exiled->getZone()->getName(), QString(ZoneNames::DECK));
    EXPECT_EQ(exiled->getId(), oldId);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first(), exiled);
}

TEST_F(UndoMoveOldIdTest, ManifestUndoRestoresLibraryCardId)
{
    extraDeck << QStringLiteral("Test Manifester");
    startGame();
    ASSERT_FALSE(zone(players[0], ZoneNames::DECK)->getCards().isEmpty());
    Server_Card *top = zone(players[0], ZoneNames::DECK)->getCards().first();
    const int oldId = top->getId();
    Server_Card *spell = put(players[0], QStringLiteral("Test Manifester"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(top->getZone()->getName(), QString(ZoneNames::TABLE));
    ASSERT_TRUE(top->getFaceDown());
    EXPECT_NE(top->getId(), oldId);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(top->getZone()->getName(), QString(ZoneNames::DECK));
    EXPECT_EQ(top->getId(), oldId);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first(), top);
}

TEST_F(UndoMoveOldIdTest, ZoneAllGainControlUndoRestoresOwnerGraveyardId)
{
    extraDeck << QStringLiteral("Test Rise") << QStringLiteral("Test Bear");
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    const int oldId = bear->getId();
    Server_Card *spell = put(players[0], QStringLiteral("Test Rise"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    ASSERT_EQ(bear->getZone()->getPlayer(), players[0]);
    EXPECT_NE(bear->getId(), oldId);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
    ASSERT_EQ(bear->getZone()->getPlayer(), players[1]);
    EXPECT_EQ(bear->getId(), oldId);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCard(oldId), bear);
}

TEST_F(UndoMoveOldIdTest, ZoneAllExileHandFaceDownUndoRestoresHandId)
{
    extraDeck << QStringLiteral("Test Exile Hands") << QStringLiteral("Test Bear");
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    const int oldId = bear->getId();
    Server_Card *spell = put(players[0], QStringLiteral("Test Exile Hands"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));
    ASSERT_TRUE(bear->getFaceDown());
    EXPECT_NE(bear->getId(), oldId);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND));
    ASSERT_EQ(bear->getZone()->getPlayer(), players[1]);
    EXPECT_EQ(bear->getId(), oldId);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCard(oldId), bear);
}

} // namespace
