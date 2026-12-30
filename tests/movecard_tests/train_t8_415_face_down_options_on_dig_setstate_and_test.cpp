/** @file train_t8_415_face_down_options_on_dig_setstate_and_test.cpp
 *  @brief t8-415: `FaceDownSetType$` / `FaceDownPower$` / `FaceDownToughness$` on a SetState `Mode$ TurnFaceDown`
 *         (Cyber Conversion): the extra types while face down, the 2/2 default, and the forms that stay manual.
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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"brute", "Name:Test Brute\nManaCost:4 G\nTypes:Creature Beast\nPT:5/5\n"},
    // Shaped like Cyber Conversion.
    {"cyber",
     "Name:Test Cyber\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown | FaceDownSetType$ Artifact & Creature & Cyberman | "
     "FaceDownPower$ 2 | FaceDownToughness$ 2\n"},
    {"hide", "Name:Test Hide\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown\n"},
    {"big", "Name:Test Big\nManaCost:1 U\nTypes:Instant\n"
            "A:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown | FaceDownPower$ 4 | FaceDownToughness$ 4\n"},
    {"half", "Name:Test Half\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown | FaceDownPower$ 2\n"},
    {"typeonly", "Name:Test Type Only\nManaCost:1 U\nTypes:Instant\n"
                 "A:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown | FaceDownSetType$ Artifact\n"},
    {"wrongmode", "Name:Test Wrong Mode\nManaCost:1 U\nTypes:Instant\n"
                  "A:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceUp | FaceDownPower$ 2 | "
                  "FaceDownToughness$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Brute", "Test Cyber", "Test Hide", "Test Big", "Test Half", "Test Type Only", "Test Wrong Mode"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FaceDownOptionsTest : public ::testing::Test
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

    Response::ResponseCode castAt(Server_Player *caster, const QString &spellName, const Server_Card *target)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        EXPECT_EQ(send(caster, cmd), Response::RespOk);
        return resolve(caster, spell);
    }

    /// Whether applying the permanent type buffs adds @p type to @p card (the card's own types are not consulted).
    bool hasBuffType(Server_Card *card, const QString &type)
    {
        QStringList types{QStringLiteral("Creature")};
        game->eotApplyTypes(card->getZone()->getPlayer()->getPlayerId(), card->getId(), types);
        return types.contains(type);
    }
};

} // namespace

TEST_F(FaceDownOptionsTest, SetTypesAndTheDefaultPTApplyWhileFaceDown)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_EQ(castAt(p, "Test Cyber", brute), Response::RespOk);
    ASSERT_TRUE(brute->getFaceDown());
    EXPECT_EQ(brute->getPT(), "2/2");
    EXPECT_FALSE(brute->getPtOverride()) << "2/2 is the face-down default, no override needed";
    QStringList types{QStringLiteral("Creature")};
    EXPECT_TRUE(game->eotApplyTypes(p->getPlayerId(), brute->getId(), types));
    EXPECT_TRUE(types.contains(QStringLiteral("Artifact")));
    EXPECT_TRUE(types.contains(QStringLiteral("Cyberman")));
    EXPECT_EQ(types.count(QStringLiteral("Creature")), 1);
}

TEST_F(FaceDownOptionsTest, UndoDropsTheSetTypesAndShowsTheFace)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_EQ(castAt(p, "Test Cyber", brute), Response::RespOk);
    ASSERT_TRUE(brute->getFaceDown());
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_FALSE(brute->getFaceDown());
    EXPECT_EQ(brute->getPT(), "5/5");
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_FALSE(hasBuffType(brute, QStringLiteral("Artifact")));
}

TEST_F(FaceDownOptionsTest, PlainTurnDownAddsNoTypeBuff)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_EQ(castAt(p, "Test Hide", brute), Response::RespOk);
    ASSERT_TRUE(brute->getFaceDown());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(FaceDownOptionsTest, APTOtherThanTwoTwoStaysManual)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    EXPECT_NE(castAt(p, "Test Big", brute), Response::RespOk);
    EXPECT_FALSE(brute->getFaceDown());
}

TEST_F(FaceDownOptionsTest, PowerWithoutToughnessStaysManual)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    EXPECT_NE(castAt(p, "Test Half", brute), Response::RespOk);
    EXPECT_FALSE(brute->getFaceDown());
}

TEST_F(FaceDownOptionsTest, SetTypeWithoutCreatureStaysManual)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    EXPECT_NE(castAt(p, "Test Type Only", brute), Response::RespOk);
    EXPECT_FALSE(brute->getFaceDown());
}

TEST_F(FaceDownOptionsTest, FaceDownOptionsWithoutTurnFaceDownStayManual)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    EXPECT_NE(castAt(p, "Test Wrong Mode", brute), Response::RespOk);
}
