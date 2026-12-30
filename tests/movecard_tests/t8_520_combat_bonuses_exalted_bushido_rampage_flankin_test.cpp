/** @file t8_520_combat_bonuses_exalted_bushido_rampage_flankin_test.cpp
 *  @brief t8-520 combat bonuses: Exalted, Bushido, Rampage and Flanking keyword slices.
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

// Made-up cards in Forge syntax: the keyword lines are exactly what the slice expands.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"exalted", "Name:Test Exalted Squire\nManaCost:W\nTypes:Creature Human Soldier\nPT:1/1\nK:Exalted\n"},
    {"bushido", "Name:Test Bushido Warrior\nManaCost:1 W\nTypes:Creature Human Warrior\nPT:2/2\nK:Bushido:1\n"},
    {"rampage", "Name:Test Rampager\nManaCost:2 R\nTypes:Creature Beast\nPT:2/2\nK:Rampage:1\n"},
    {"giant", "Name:Test Rampage Giant\nManaCost:3 G G G\nTypes:Creature Giant\nPT:6/4\nK:Rampage:2\n"},
    {"flanker", "Name:Test Flanker\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Flanking\n"},
    {"flanker2", "Name:Test Flanker Two\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Flanking\n"},
    {"bushidox", "Name:Test Bushido X\nManaCost:1 W\nTypes:Creature Human Warrior\nPT:2/2\nK:Bushido:X\n"
                 "SVar:X:Count$xPaid\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Exalted Squire", "Test Bushido Warrior", "Test Rampager",
                             "Test Rampage Giant", "Test Flanker", "Test Flanker Two", "Test Bushido X"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CombatBonusesTest : public ::testing::Test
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

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        game->recomputeStatics(ges); // as processGameCommand does after every command
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlockers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        game->recomputeStatics(ges); // as processGameCommand does after every command
        ges.sendToGame(game);
        return response;
    }

    /// Puts @p name on player 0's battlefield and declares it against player 1.
    Server_Card *attack(const QString &name)
    {
        Server_Card *card = put(players[0], name);
        EXPECT_EQ(declare(players[0], card, players[1]->getPlayerId()), Response::RespOk);
        return card;
    }

    /// Attacks with the 6/4 rampage 2 creature and blocks it with @p count bears, up to its one offered trigger.
    void blockedGiant(int count, Server_Card *&giant, QList<Server_Card *> &blockers)
    {
        startGame();
        game->setActivePhase(kDeclareAttackers);
        giant = attack("Test Rampage Giant");
        ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        for (int i = 0; i < count; ++i) {
            blockers.append(put(players[1], "Test Bear"));
            ASSERT_EQ(block(players[1], blockers.last(), giant), Response::RespOk);
        }
        ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
        ASSERT_EQ(offers(players[0]).size(), 1);
    }

    /// Resolves the waiting rampage trigger, undoes it and resolves it again.
    void expectRampage(Server_Card *giant, const QString &pumped)
    {
        for (int pass = 0; pass < 2; ++pass) {
            ASSERT_EQ(offers(players[0]).size(), 1);
            ASSERT_EQ(resolveOffer(players[0], offers(players[0]).first()), Response::RespOk);
            EXPECT_EQ(ptOf(giant), pumped);
            EXPECT_TRUE(offers(players[0]).isEmpty()) << "the trigger is done, also when it gives nothing";
            if (pass == 0) {
                ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
                EXPECT_EQ(ptOf(giant), "6/4") << "undo takes the whole pump back";
            }
        }
    }

    /// The effective P/T the board gives @p card (printed P/T, counters and until-end-of-turn pumps), as the
    /// selectors read it.
    QString ptOf(Server_Card *card)
    {
        const rules::CardFacts facts = serverrules::factsOf(server.library, card, true, false, false, nullptr, false);
        return QStringLiteral("%1/%2").arg(facts.power).arg(facts.toughness);
    }
};

TEST_F(CombatBonusesTest, KeywordLinesAreRecognised)
{
    const auto keywordLines = [&](const char *name) {
        const auto lookup = server.library.find(name);
        if (!lookup) {
            ADD_FAILURE() << "no script " << name;
            return QList<rules::KeywordSupport>{};
        }
        return rules::checkSupport(lookup.script->faces[lookup.face]).keywordLines;
    };
    for (const char *name : {"Test Exalted Squire", "Test Bushido Warrior", "Test Rampager", "Test Flanker"}) {
        const QList<rules::KeywordSupport> lines = keywordLines(name);
        ASSERT_EQ(lines.size(), 1) << name;
        EXPECT_TRUE(lines[0].recognised) << name;
        EXPECT_TRUE(lines[0].parsed) << name << ": " << lines[0].reasons.join(",").toStdString();
        // The synthetic trigger lines the keyword expands into must be supported like a printed ones.
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(lookup) << name;
        const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
        EXPECT_FALSE(support.abilities.isEmpty()) << name;
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.supported)
                << name << ' ' << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
        }
    }
    const QList<rules::KeywordSupport> x = keywordLines("Test Bushido X");
    ASSERT_EQ(x.size(), 1);
    EXPECT_TRUE(x[0].recognised) << "an X amount is still a Bushido line, only not expanded";
    EXPECT_FALSE(x[0].parsed);
    EXPECT_TRUE(x[0].reasons.contains("keyword:Bushido.amount")) << x[0].reasons.join(",").toStdString();
}

TEST_F(CombatBonusesTest, ExaltedPumpsTheLoneAttackerUntilEndOfTurn)
{
    startGame();
    Server_Card *squire = put(players[0], "Test Exalted Squire");
    ASSERT_NE(squire, nullptr);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], squire, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOffer(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(ptOf(squire), "2/2") << "base 1/1, +1/+1 until end of turn";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(ptOf(squire), "1/1") << "the pump is one undo unit";
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOffer(players[0], offers(players[0]).first()), Response::RespOk);
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "the pump is until end of turn";
    EXPECT_EQ(ptOf(squire), "1/1");
}

TEST_F(CombatBonusesTest, ExaltedDoesNotTriggerWhenAnotherCreatureAlsoAttacks)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Exalted Squire"), nullptr);
    game->setActivePhase(kDeclareAttackers);
    attack("Test Bear");
    attack("Test Bear");
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "Exalted needs the attacker to be alone";
}

TEST_F(CombatBonusesTest, BushidoPumpsTheCreatureWhenItBlocks)
{
    startGame();
    Server_Card *bushido = put(players[1], "Test Bushido Warrior");
    ASSERT_NE(bushido, nullptr);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attack("Test Bear");
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], bushido, bear), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1) << "Bushido triggers once for blocking";
    ASSERT_EQ(resolveOffer(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(ptOf(bushido), "3/3");
}

TEST_F(CombatBonusesTest, BushidoTriggersOnceHoweverManyBlockers)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bushido = attack("Test Bushido Warrior");
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Bear");
    ASSERT_EQ(block(players[1], first, bushido), Response::RespOk);
    ASSERT_EQ(block(players[1], second, bushido), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "one becomes-blocked event, not one per blocker";
    ASSERT_EQ(offers(players[0]).first()->getOfferCount(), 1) << "the merged record is one trigger";
    ASSERT_EQ(resolveOffer(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(ptOf(bushido), "3/3");
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "nothing is left to resolve";
}

TEST_F(CombatBonusesTest, RampageCountsTheBlockersBeyondTheFirst)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *rampager = attack("Test Rampager");
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    for (int i = 0; i < 3; ++i) {
        ASSERT_EQ(block(players[1], put(players[1], "Test Bear"), rampager), Response::RespOk);
    }
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOffer(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(ptOf(rampager), "4/4") << "base 2/2, +2/+2 for the two blockers beyond the first";
}

TEST_F(CombatBonusesTest, RampageWithOneBlockerChangesNothing)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *rampager = attack("Test Rampager");
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], put(players[1], "Test Bear"), rampager), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOffer(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(ptOf(rampager), "2/2") << "one blocker is +0/+0, which must not shrink the creature";
}

TEST_F(CombatBonusesTest, RampageTwoWithOneBlockerGivesNothing)
{
    Server_Card *giant = nullptr;
    QList<Server_Card *> blockers;
    ASSERT_NO_FATAL_FAILURE(blockedGiant(1, giant, blockers));
    expectRampage(giant, "6/4");
}

TEST_F(CombatBonusesTest, RampageTwoWithThreeBlockersGivesFour)
{
    Server_Card *giant = nullptr;
    QList<Server_Card *> blockers;
    ASSERT_NO_FATAL_FAILURE(blockedGiant(3, giant, blockers));
    expectRampage(giant, "10/8");
}

TEST_F(CombatBonusesTest, RampageCountsTheBlockersLeftAsItResolves)
{
    Server_Card *giant = nullptr;
    QList<Server_Card *> blockers;
    ASSERT_NO_FATAL_FAILURE(blockedGiant(3, giant, blockers));
    ASSERT_NO_FATAL_FAILURE(bury(players[1], blockers.first()));
    expectRampage(giant, "8/6");
}

// #2807: this gave -2/-2.
TEST_F(CombatBonusesTest, RampageWithItsOnlyBlockerGoneGivesNothing)
{
    Server_Card *giant = nullptr;
    QList<Server_Card *> blockers;
    ASSERT_NO_FATAL_FAILURE(blockedGiant(1, giant, blockers));
    ASSERT_NO_FATAL_FAILURE(bury(players[1], blockers.first()));
    expectRampage(giant, "6/4");
}

TEST_F(CombatBonusesTest, BushidoStillPumpsWhenTheBlockerIsGone)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bushido = attack("Test Bushido Warrior");
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_EQ(block(players[1], bear, bushido), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_NO_FATAL_FAILURE(bury(players[1], bear));
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOffer(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(ptOf(bushido), "3/3");
}

TEST_F(CombatBonusesTest, FlankingShrinksANonFlankingBlocker)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *flanker = attack("Test Flanker");
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_EQ(block(players[1], bear, flanker), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveOffer(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(ptOf(bear), "1/1");
    EXPECT_EQ(ptOf(flanker), "2/2") << "only the blocker is pumped";
}

TEST_F(CombatBonusesTest, FlankingIgnoresABlockerWithFlanking)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *flanker = attack("Test Flanker");
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], put(players[1], "Test Flanker Two"), flanker), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a flanking blocker is not a creature without flanking";
}

TEST_F(CombatBonusesTest, AutomationOffOffersNothing)
{
    startGame(false);
    ASSERT_NE(put(players[0], "Test Exalted Squire"), nullptr);
    game->setActivePhase(kDeclareAttackers);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
