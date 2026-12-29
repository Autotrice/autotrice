/** @file train_t8_510_chosen_player_or_number_kept_on_the_test.cpp
 *  @brief t8-510: a static that pumps `Creature.attacking ChosenPlayer` reads the player kept on its source.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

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
    {"wisp", "Name:Test Wisp\nManaCost:2 W\nTypes:Creature Spirit\nPT:1/3\nK:Flying\n"
             "S:Mode$ Continuous | Affected$ Creature.attacking ChosenPlayer | AddPower$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Wisp"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ChosenAttackTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card from @p player's battlefield to the graveyard.
    static void bury(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    Response::ResponseCode resolveOffer(Server_Player *player, Server_Card *offer)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdResolveCard(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmAttackers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Wisp and a bear for player 0; a bear attacks @p defender.
    Server_Card *attackWith(int defender)
    {
        Server_Card *bear = put(players[0], "Test Bear");
        EXPECT_EQ(declare(players[0], bear, defender), Response::RespOk);
        return bear;
    }
};

TEST_F(ChosenAttackTest, TheStaticParsesAndStaysAutomated)
{
    const auto lookup = server.library.find("Test Wisp");
    ASSERT_TRUE(lookup);
    const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(",").toStdString();
    EXPECT_FALSE(support.vetoedByStatic);
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ": "
                                       << ability.reasons.join(",").toStdString();
    }
}

TEST_F(ChosenAttackTest, OnlyCreaturesAttackingTheChosenPlayerGetThePump)
{
    startGame();
    Server_Card *wisp = put(players[0], "Test Wisp");
    ASSERT_NE(wisp, nullptr);
    wisp->setChosenPlayerId(players[1]->getPlayerId());
    game->setActivePhase(kDeclareAttackers);
    Server_Card *chosenBear = attackWith(players[1]->getPlayerId());
    Server_Card *otherBear = attackWith(players[2]->getPlayerId());
    EXPECT_EQ(chosenBear->getPT(), "3/2");
    EXPECT_EQ(otherBear->getPT(), "2/2");
}

TEST_F(ChosenAttackTest, ChoosingAgainMovesThePump)
{
    startGame();
    Server_Card *wisp = put(players[0], "Test Wisp");
    ASSERT_NE(wisp, nullptr);
    wisp->setChosenPlayerId(players[2]->getPlayerId());
    game->setActivePhase(kDeclareAttackers);
    Server_Card *chosenBear = attackWith(players[2]->getPlayerId());
    Server_Card *otherBear = attackWith(players[1]->getPlayerId());
    EXPECT_EQ(chosenBear->getPT(), "3/2");
    EXPECT_EQ(otherBear->getPT(), "2/2");
}

TEST_F(ChosenAttackTest, WithoutAChoiceNobodyGetsThePump)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Wisp"), nullptr);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attackWith(players[1]->getPlayerId());
    EXPECT_EQ(bear->getPT(), "2/2");
}

TEST_F(ChosenAttackTest, ThePumpEndsWithTheCombat)
{
    startGame();
    Server_Card *wisp = put(players[0], "Test Wisp");
    ASSERT_NE(wisp, nullptr);
    wisp->setChosenPlayerId(players[1]->getPlayerId());
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attackWith(players[1]->getPlayerId());
    EXPECT_EQ(bear->getPT(), "3/2");
    game->setActivePhase(9); // second main phase: CR 506.4 / 511.3
    EXPECT_EQ(bear->getPT(), "2/2");
}

TEST_F(ChosenAttackTest, MixedLinesKeepTheirRefusals)
{
    for (const char *extra : {"RemoveAllAbilities$ True", "Goad$ True"}) {
        const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Spirit\nPT:1/1\n"
                                            "S:Mode$ Continuous | Affected$ Creature.attacking ChosenPlayer | "
                                            "AddPower$ 1 | ") +
                             QString::fromLatin1(extra) + QLatin1Char('\n');
        const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        bool refused = !support.vetoReasons.isEmpty();
        for (const rules::AbilitySupport &ability : support.abilities) {
            refused = refused || !ability.supported;
        }
        EXPECT_TRUE(refused) << extra;
    }
}

} // namespace
