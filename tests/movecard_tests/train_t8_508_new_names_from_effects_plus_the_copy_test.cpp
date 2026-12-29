/** @file train_t8_508_new_names_from_effects_plus_the_copy_test.cpp
 *  @brief NAME-IN-EFFECT: an Animate's Name$ renames the permanent for name checks and the legend rule, and a copy's
 *         NewName$ counts there too. The effect ending (end of turn, undo) drops both. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{

// ---------------------------------------------------------------- parser

TEST(NameInEffectSpec, AnimateNameIsReadAndNoLongerRefused)
{
    const AnimateSpec spec = AnimateSpec::parse(
        ScriptAbility::parse(QStringLiteral("AB$ Animate | ValidTgts$ Creature | Name$ Purple")), {});
    EXPECT_EQ(spec.newName, QString("Purple"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();

    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test Renamer\nManaCost:1 U\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Name$ "
                       "Purple\n"));
    const FaceSupport support = checkSupport(script.faces[0]);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(',').toStdString();
    EXPECT_FALSE(support.abilities[0].reasons.contains(QStringLiteral("param:Animate.Name")));
}

TEST(NameInEffectSpec, AnimateNameTheServerCannotKnowStaysManual)
{
    const QStringList dynamic =
        AnimateSpec::parse(ScriptAbility::parse(QStringLiteral("AB$ Animate | ValidTgts$ Creature | Name$ ChosenName")),
                           {})
            .unsupported;
    EXPECT_TRUE(dynamic.contains(QStringLiteral("param:Animate.Name"))) << dynamic.join(',').toStdString();
}

// ---------------------------------------------------------------- server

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
    {"bear", "Name:Grizzly Test\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"legend one", "Name:Test Legend One\nManaCost:1 W\nTypes:Legendary Creature Human\nPT:3/3\n"},
    {"legend two", "Name:Test Legend Two\nManaCost:1 W\nTypes:Legendary Creature Human\nPT:1/1\n"},
    {"rename", "Name:Rename Creature\nManaCost:1 U\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Name$ Renamed "
               "Bear | Power$ 4 | Toughness$ 4\n"},
    {"rename legend", "Name:Rename Legend\nManaCost:1 U\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Name$ "
                      "Test Legend One\n"},
    {"copy named", "Name:Impostor King\nManaCost:2 U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
                   "NewName$ Test Legend One\n"},
    {"copy plain", "Name:Plain Copy\nManaCost:2 U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Grizzly Test", "Test Legend One", "Test Legend Two", "Rename Creature", "Rename Legend",
                             "Impostor King", "Plain Copy"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class NameInEffectTest : public ::testing::Test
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
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    rules::CardFacts factsOf(const Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, true);
    }

    QList<SbaFinding> sbasOfKind(SbaFinding::Kind kind)
    {
        QList<SbaFinding> out;
        for (const SbaFinding &finding : computeAdvisorySbas(game, server.library)) {
            if (finding.kind == kind) {
                out.append(finding);
            }
        }
        return out;
    }
};

TEST_F(NameInEffectTest, AnimateNameIsWhatNameChecksSeeAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(factsOf(bear).name, QString("Grizzly Test"));
    Server_Card *spell = put(players[0], "Rename Creature", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    const rules::CardFacts renamed = factsOf(bear);
    EXPECT_TRUE(renamed.nameKnown);
    EXPECT_EQ(renamed.name, QString("Renamed Bear"));
    EXPECT_EQ(ValidSelector::parse("Card.namedRenamed Bear").matches(renamed), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.namedGrizzly Test").matches(renamed), Match::No);
    // The script is still the card's own: the buff only changed the name rules read.
    EXPECT_EQ(bear->getName(), QString("Grizzly Test"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(factsOf(bear).name, QString("Grizzly Test"));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(NameInEffectTest, AnimateNameEndsWithTheTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Rename Creature", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(factsOf(bear).name, QString("Renamed Bear"));
    game->setActivePlayer(1); // the next turn: until-end-of-turn buffs lapse
    EXPECT_EQ(factsOf(bear).name, QString("Grizzly Test"));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(NameInEffectTest, AnimateNameMakesTwoLegendsClash)
{
    startGame();
    Server_Card *one = put(players[0], "Test Legend One", ZoneNames::TABLE);
    Server_Card *two = put(players[0], "Test Legend Two", ZoneNames::TABLE);
    ASSERT_TRUE(sbasOfKind(SbaFinding::LegendRule).isEmpty());
    Server_Card *spell = put(players[0], "Rename Legend", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, two), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    const QList<SbaFinding> findings = sbasOfKind(SbaFinding::LegendRule);
    ASSERT_EQ(findings.size(), 1);
    EXPECT_TRUE(findings[0].cardIds.contains(one->getId()));
    EXPECT_TRUE(findings[0].cardIds.contains(two->getId()));
    EXPECT_TRUE(findings[0].reason.contains("Test Legend One")) << findings[0].reason.toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(sbasOfKind(SbaFinding::LegendRule).isEmpty());
}

TEST_F(NameInEffectTest, CopyNewNameCountsForNameChecksAndTheLegendRule)
{
    startGame();
    Server_Card *one = put(players[0], "Test Legend One", ZoneNames::TABLE);
    Server_Card *two = put(players[0], "Test Legend Two", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Impostor King", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, two), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 3);
    const Server_Card *token = table->getCards().last();
    ASSERT_TRUE(token->getCopyMods().newName == QString("Test Legend One"));
    const rules::CardFacts facts = factsOf(token);
    EXPECT_TRUE(facts.nameKnown);
    EXPECT_EQ(facts.name, QString("Test Legend One"));
    EXPECT_EQ(ValidSelector::parse("Card.namedTest Legend One").matches(facts), Match::Yes);
    const QList<SbaFinding> findings = sbasOfKind(SbaFinding::LegendRule);
    ASSERT_EQ(findings.size(), 1);
    EXPECT_TRUE(findings[0].cardIds.contains(one->getId()));
    EXPECT_TRUE(findings[0].cardIds.contains(token->getId()));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(sbasOfKind(SbaFinding::LegendRule).isEmpty());
}

TEST_F(NameInEffectTest, CopyWithoutAStatedNameKeepsItsNameUnknown)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Plain Copy", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    const Server_Card *token = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(token->getCopyOf(), QString("Grizzly Test"));
    EXPECT_FALSE(factsOf(token).nameKnown); // a copy's copied name is not trusted
}

} // namespace
