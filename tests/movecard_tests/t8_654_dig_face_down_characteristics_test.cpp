/** @file train_t8_654_dig_face_down_characteristics_test.cpp
 *  @brief t8-654: `FaceDown$` / `FaceDownSetType$` / `FaceDownPower$` / `FaceDownToughness$` / `GainControl$` on a
 *         Dig to the battlefield (Cybership): face-down entry under the caster, hidden names, types, and undo.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    QString events; ///< every game event container this player was sent, as text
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        events += QString::fromStdString(container.DebugString());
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Shaped like Cybership's trigger, as a spell.
    {"ship", "Name:Test Ship\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Dig | Defined$ Player.Opponent | DigNum$ 2 | GainControl$ True | ChangeNum$ All | "
             "DestinationZone$ Battlefield | FaceDown$ True | FaceDownPower$ 3 | FaceDownToughness$ 4 | "
             "FaceDownSetType$ Artifact & Creature & Cyberman\n"},
    {"tapship", "Name:Test Tap Ship\nManaCost:1 U\nTypes:Sorcery\n"
                "A:SP$ Dig | Defined$ Player.Opponent | DigNum$ 1 | GainControl$ True | ChangeNum$ All | "
                "DestinationZone$ Battlefield | Tapped$ True | WithCounters$ P1P1 | WithCountersAmount$ 2\n"},
    {"plain",
     "Name:Test Plain\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Battlefield | FaceDown$ True\n"},
    {"half", "Name:Test Half\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Battlefield | FaceDown$ True | "
             "FaceDownPower$ 3\n"},
    {"hand", "Name:Test Hand\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Hand | FaceDown$ True\n"},
    {"notype",
     "Name:Test No Type\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Battlefield | FaceDown$ True | "
     "FaceDownSetType$ Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Ship", "Test Tap Ship", "Test Plain", "Test Half", "Test Hand", "Test No Type"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DigFaceDownTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        game->setActivePhase(3); // first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    template <typename Command> Response::ResponseCode send(Server_Player *player, const Command &cmd)
    {
        GameCommand command;
        command.MutableExtension(Command::ext)->CopyFrom(cmd);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        return send(player, cmd);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        return send(player, Command_UndoResolve());
    }

    Response::ResponseCode cast(Server_Player *caster, const QString &spellName)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        return resolve(caster, spell);
    }

    static bool supported(const char *name)
    {
        for (const auto &[path, text] : kScripts) {
            if (QString::fromLatin1(text).startsWith(QStringLiteral("Name:") + QString::fromLatin1(name))) {
                const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
                return rules::checkSupport(script.faces.first()).abilities.value(0).supported;
            }
        }
        return false;
    }
};

} // namespace

TEST_F(DigFaceDownTest, CybershipShapeTakesTheOpponentsCardsFaceDownAsThreeFour)
{
    Server_Player *p = players[0];
    Server_Player *opp = players[1];
    const int libBefore = zone(opp, ZoneNames::DECK)->getCards().size();
    const int tableBefore = zone(p, ZoneNames::TABLE)->getCards().size();
    ASSERT_EQ(cast(p, "Test Ship"), Response::RespOk);
    EXPECT_EQ(zone(opp, ZoneNames::DECK)->getCards().size(), libBefore - 2);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), tableBefore + 2);
    EXPECT_TRUE(zone(opp, ZoneNames::TABLE)->getCards().isEmpty());
    for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
        EXPECT_TRUE(c->getFaceDown());
        EXPECT_EQ(c->getPT(), "3/4");
        EXPECT_TRUE(c->getPtOverride());
        QStringList types{QStringLiteral("Creature")};
        EXPECT_TRUE(game->eotApplyTypes(p->getPlayerId(), c->getId(), types));
        EXPECT_TRUE(types.contains(QStringLiteral("Artifact")));
        EXPECT_TRUE(types.contains(QStringLiteral("Cyberman")));
    }
}

TEST_F(DigFaceDownTest, FaceDownPicksAreNotNamedInTheLookNotice)
{
    ASSERT_EQ(cast(players[0], "Test Ship"), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    for (const QuietUserInterface *ui : uis) {
        EXPECT_FALSE(ui->events.contains(QStringLiteral("revealed"))) << ui->events.toStdString();
    }
}

TEST_F(DigFaceDownTest, UndoTakesTheCardsBackToTheLibrary)
{
    Server_Player *p = players[0];
    Server_Player *opp = players[1];
    const int libBefore = zone(opp, ZoneNames::DECK)->getCards().size();
    ASSERT_EQ(cast(p, "Test Ship"), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(zone(opp, ZoneNames::DECK)->getCards().size(), libBefore);
    EXPECT_TRUE(zone(p, ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DigFaceDownTest, PlainFaceDownDigKeepsTheDefaultTwoTwo)
{
    Server_Player *p = players[0];
    ASSERT_EQ(cast(p, "Test Plain"), Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *c = zone(p, ZoneNames::TABLE)->getCards().first();
    EXPECT_TRUE(c->getFaceDown());
    EXPECT_EQ(c->getPT(), "2/2");
}

TEST_F(DigFaceDownTest, UnsafeShapesStayManual)
{
    EXPECT_TRUE(supported("Test Ship"));
    EXPECT_TRUE(supported("Test Plain"));
    EXPECT_FALSE(supported("Test Half"));    // power without toughness
    EXPECT_FALSE(supported("Test Hand"));    // face down only onto the battlefield
    EXPECT_FALSE(supported("Test No Type")); // a set type must name Creature
}

TEST_F(DigFaceDownTest, GainControlDigTapsAndCountersTheCardsOnTheCastersBattlefield)
{
    Server_Player *p = players[0];
    ASSERT_EQ(cast(p, "Test Tap Ship"), Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *c = zone(p, ZoneNames::TABLE)->getCards().first();
    EXPECT_TRUE(c->getTapped());
    int total = 0;
    for (int n : c->getCounters()) {
        total += n;
    }
    EXPECT_EQ(total, 2);
}
