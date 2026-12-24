/** @file t8_521_melee_test.cpp
 *  @brief t8-521 Melee keyword slice: `K:Melee` expands into its Attacks trigger and the pump it resolves.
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

// Made-up cards in Forge syntax: the keyword line is exactly what the slice expands.
const char *kScripts[][2] = {
    {"melee", "Name:Test Melee\nManaCost:1 R\nTypes:Creature Human Warrior\nPT:1/1\nK:Melee\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nTypes:Planeswalker Jace\nLoyalty:3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Melee", "Test Bear", "Test Walker"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MeleeTest : public ::testing::Test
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
        game->setActivePhase(kDeclareAttackers);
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
        game->recomputeStatics(ges); // as processGameCommand does after every command
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdUndoResolve(cmd, rc, ges);
        game->recomputeStatics(ges); // as processGameCommand does after every command
        ges.sendToGame(game);
        return response;
    }

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        game->recomputeStatics(ges); // as processGameCommand does after every command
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
        game->recomputeStatics(ges); // as processGameCommand does after every command
        ges.sendToGame(game);
        return response;
    }

    /// The effective P/T the board gives @p card (printed P/T, counters and until-end-of-turn pumps), as the
    /// selectors read it.
    QString ptOf(Server_Card *card)
    {
        const rules::CardFacts facts = serverrules::factsOf(server.library, card, true, false, false, nullptr, false);
        return QStringLiteral("%1/%2").arg(facts.power).arg(facts.toughness);
    }
};

TEST_F(MeleeTest, KeywordLineIsRecognisedAndItsTriggerSupported)
{
    const auto lookup = server.library.find("Test Melee");
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces[lookup.face];
    ASSERT_EQ(face.keywords.size(), 1);
    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].recognised);
    EXPECT_TRUE(support.keywordLines[0].parsed) << support.keywordLines[0].reasons.join(",").toStdString();
    // The synthetic trigger lines the keyword expands into must be supported like a printed one.
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ": "
                                       << ability.reasons.join(",").toStdString();
    }
}

TEST_F(MeleeTest, MeleePumpsForEachOpponentAttacked)
{
    startGame();
    Server_Card *melee = put(players[0], "Test Melee");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(melee && bear);
    ASSERT_EQ(declare(players[0], melee, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    EXPECT_EQ(offer->getOfferedEventOpponentsAttacked(), 2);
    ASSERT_EQ(resolveOffer(players[0], offer), Response::RespOk);
    EXPECT_EQ(ptOf(melee), "3/3") << "base 1/1, +2/+2 for the two opponents attacked";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(ptOf(melee), "1/1") << "the pump is one undo unit";
}

TEST_F(MeleeTest, MeleePumpsForOneOpponent)
{
    startGame();
    Server_Card *melee = put(players[0], "Test Melee");
    ASSERT_NE(melee, nullptr);
    ASSERT_EQ(declare(players[0], melee, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    EXPECT_EQ(offer->getOfferedEventOpponentsAttacked(), 1);
    ASSERT_EQ(resolveOffer(players[0], offer), Response::RespOk);
    EXPECT_EQ(ptOf(melee), "2/2") << "base 1/1, +1/+1 for the one opponent attacked";
}

TEST_F(MeleeTest, MeleeCountsEachOpponentOnce)
{
    startGame();
    Server_Card *melee = put(players[0], "Test Melee");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(melee && bear);
    ASSERT_EQ(declare(players[0], melee, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    EXPECT_EQ(offer->getOfferedEventOpponentsAttacked(), 1) << "two attackers on one opponent count once";
    ASSERT_EQ(resolveOffer(players[0], offer), Response::RespOk);
    EXPECT_EQ(ptOf(melee), "2/2");
}

TEST_F(MeleeTest, MeleeLeavesOutAPlaneswalker)
{
    startGame();
    Server_Card *melee = put(players[0], "Test Melee");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(melee && walker);
    ASSERT_EQ(declare(players[0], melee, players[1]->getPlayerId(), walker->getId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    EXPECT_EQ(offer->getOfferedEventOpponentsAttacked(), 1)
        << "attacking a planeswalker attacks its controller, counted once";
    ASSERT_EQ(resolveOffer(players[0], offer), Response::RespOk);
    EXPECT_EQ(ptOf(melee), "2/2") << "base 1/1, +1/+1 for the planeswalker's controller";
}

} // namespace
