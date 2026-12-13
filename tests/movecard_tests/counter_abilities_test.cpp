/** @file counter_abilities_test.cpp
 *  @brief Counter | TargetType$ Activated / Triggered (W21-7): a counterspell that targets an ability token on the
 *         stack. The ability just ceases to exist (CR 701.6a); the spell kinds still work. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rules/unless_spec.h>
#include "game/server_mana.h"
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"sink", "Name:Test Sink\nManaCost:U\nTypes:Instant\nA:SP$ Counter | TargetType$ Activated | ValidTgts$ Card\n"},
    {"snuff", "Name:Test Snuff\nManaCost:U\nTypes:Instant\nA:SP$ Counter | TargetType$ Triggered | ValidTgts$ Card\n"},
    {"stifle", "Name:Test Stifle\nManaCost:U\nTypes:Instant\n"
               "A:SP$ Counter | TargetType$ Activated,Triggered | ValidTgts$ Card,Emblem\n"},
    {"ruin", "Name:Test Ruin\nManaCost:U U\nTypes:Instant\n"
             "A:SP$ Counter | TargetType$ Spell,Activated,Triggered | ValidTgts$ Card,Emblem\n"},
    {"scrap", "Name:Test Scrap\nManaCost:R\nTypes:Instant\n"
              "A:SP$ Counter | TargetType$ Activated | ValidTgts$ Artifact\n"},
    {"seer", "Name:Test Seer\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
             "A:AB$ GainLife | Cost$ 5 | LifeAmount$ 3\n"},
    {"idol", "Name:Test Idol\nManaCost:2\nTypes:Artifact\nA:AB$ GainLife | Cost$ 5 | LifeAmount$ 3\n"},
    {"limiter", "Name:Test Limiter\nManaCost:2\nTypes:Creature Test\nPT:1/1\n"
                "A:AB$ GainLife | Cost$ 5 | LifeAmount$ 3 | ActivationLimit$ 1\n"},
    {"decay", "Name:Test Decay\nManaCost:B G\nTypes:Instant\n"
              "R:Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen\n"
              "A:SP$ GainLife | LifeAmount$ 1\n"},
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Sink", "Test Snuff", "Test Stifle", "Test Ruin", "Test Scrap", "Test Seer",
                             "Test Idol", "Test Limiter", "Test Decay", "Test Insight"}) {
        for (int copy = 0; copy < 3; ++copy) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CounterAbilitiesTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    /// Moves the first card called @p name from the library or hand to @p to outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = player->cmdUndoResolve(cmd, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// @p player activates ability @p index of @p source (cost not paid); returns the new stack token, or null.
    Server_Card *activate(Server_Player *player, Server_Card *source, int index = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        if (player->cmdActivateAbility(cmd, rc2, ges) != Response::RespOk) {
            return nullptr;
        }
        ges.sendToGame(game);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    /// A triggered-ability token of @p source on @p player's stack (trigger index 0), as a trigger offer makes it.
    Server_Card *triggerToken(Server_Player *player, Server_Card *source)
    {
        GameEventStorage ges;
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        Server_Card *token = player->createTokenCard(stack, {source->getName(), source->getProviderId()},
                                                     stack->getCards().size(), 0, QString(), true, ges, false,
                                                     QString(), QString(), AbilityTokenMark{source, -1, 0});
        ges.sendToGame(game);
        return token;
    }

    static int lifeOf(Server_Player *player)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getId() == 0) {
                return c->getCount();
            }
        }
        return -1;
    }

    static bool onStack(Server_Player *player, const Server_Card *card)
    {
        return zone(player, ZoneNames::STACK)->getCards().contains(const_cast<Server_Card *>(card));
    }

    static int graveTotal(const QList<Server_Player *> &all)
    {
        int n = 0;
        for (Server_Player *p : all) {
            n += zone(p, ZoneNames::GRAVE)->getCards().size();
        }
        return n;
    }

    QList<Server_Player *> everyone() const
    {
        return {players[0], players[1], players[2]};
    }

    bool sawCounteredNotice() const
    {
        return uis[0]->notices.contains(Event_GameLogNotice::SPELL_COUNTERED);
    }
};

TEST(CounterAbilities, SupportCheckReadsTheTargetTypeWords)
{
    const auto reasons = [](const char *text) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(text), false);
    };
    for (const char *type : {"Spell", "Activated", "Triggered", "Activated,Triggered", "Spell,Activated,Triggered",
                             "Activated,Triggered,Spell"}) {
        EXPECT_TRUE(reasons((QStringLiteral("SP$ Counter | TargetType$ %1 | ValidTgts$ Card,Emblem").arg(type))
                                .toUtf8()
                                .constData())
                        .isEmpty())
            << type;
    }
    // The dotted forms, other words and a missing TargetType$ stay manual.
    for (const char *type : {"Activated.YouDontCtrl,Triggered.YouDontCtrl", "Spell.nonCreature", "Instant,Sorcery",
                             "Bogus", ""}) {
        const QStringList out = reasons((QStringLiteral("SP$ Counter | TargetType$ %1 | ValidTgts$ Card,Emblem")
                                             .arg(type))
                                            .toUtf8()
                                            .constData());
        EXPECT_FALSE(out.isEmpty()) << type;
        EXPECT_TRUE(out.contains(QStringLiteral("targets:Counter.TargetType.") + type)) << type;
    }
}

TEST_F(CounterAbilitiesTest, CountersAnActivatedAbilityWhichThenNeverResolves)
{
    startGame();
    Server_Card *seer = place(players[1], "Test Seer", ZoneNames::TABLE);
    Server_Card *token = activate(players[1], seer);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_NE(token, nullptr);
    ASSERT_NE(sink, nullptr);
    ASSERT_TRUE(token->isOfferedAbility());
    ASSERT_EQ(arrowCmd(players[0], sink, players[1], token), Response::RespOk);
    const int graves = graveTotal(everyone());
    ASSERT_EQ(resolveCmd(players[0], sink), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], token)) << "the ability ceased to exist";
    EXPECT_EQ(graveTotal(everyone()), graves + 1) << "only the counterspell reached a graveyard";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(lifeOf(players[1]), 40);
    EXPECT_TRUE(sawCounteredNotice());
}

TEST_F(CounterAbilitiesTest, ActivatedOnlyIgnoresSpellsAndTriggers)
{
    startGame();
    Server_Card *seer = place(players[1], "Test Seer", ZoneNames::TABLE);
    Server_Card *trigger = triggerToken(players[1], seer);
    Server_Card *spell = place(players[2], "Test Insight", ZoneNames::STACK);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_NE(trigger, nullptr);
    ASSERT_TRUE(trigger->isOfferedTrigger());
    ASSERT_FALSE(trigger->isOfferedAbility());
    ASSERT_EQ(arrowCmd(players[0], sink, players[1], trigger), Response::RespOk);
    resolveCmd(players[0], sink);
    EXPECT_TRUE(onStack(players[1], trigger)) << "Activated does not name a triggered ability";
    EXPECT_TRUE(onStack(players[0], sink)) << "an illegal target leaves the counterspell unresolved";

    Server_Card *sink2 = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], sink2, players[2], spell), Response::RespOk);
    resolveCmd(players[0], sink2);
    EXPECT_TRUE(onStack(players[2], spell)) << "Activated does not name a spell";
    EXPECT_EQ(zone(players[2], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(CounterAbilitiesTest, TriggeredOnlyCountersATriggerAndNotAnActivation)
{
    startGame();
    Server_Card *seer = place(players[1], "Test Seer", ZoneNames::TABLE);
    Server_Card *activated = activate(players[1], seer);
    Server_Card *trigger = triggerToken(players[1], seer);
    Server_Card *snuff = place(players[0], "Test Snuff", ZoneNames::STACK);
    ASSERT_NE(activated, nullptr);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrowCmd(players[0], snuff, players[1], activated), Response::RespOk);
    resolveCmd(players[0], snuff);
    EXPECT_TRUE(onStack(players[1], activated));
    EXPECT_TRUE(onStack(players[0], snuff));

    Server_Card *snuff2 = place(players[0], "Test Snuff", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], snuff2, players[1], trigger), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snuff2), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], trigger));
    EXPECT_TRUE(onStack(players[1], activated)) << "only the targeted object is countered";
}

TEST_F(CounterAbilitiesTest, StifleCountersEitherKindButNotSpells)
{
    startGame();
    Server_Card *seer = place(players[1], "Test Seer", ZoneNames::TABLE);
    Server_Card *activated = activate(players[1], seer);
    Server_Card *trigger = triggerToken(players[2], seer);
    Server_Card *spell = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *first = place(players[0], "Test Stifle", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], first, players[1], activated), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], first), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], activated));
    Server_Card *second = place(players[0], "Test Stifle", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], second, players[2], trigger), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], second), Response::RespOk);
    EXPECT_FALSE(onStack(players[2], trigger)) << "an ability another player controls";
    Server_Card *third = place(players[0], "Test Stifle", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], third, players[1], spell), Response::RespOk);
    resolveCmd(players[0], third);
    EXPECT_TRUE(onStack(players[1], spell)) << "Activated,Triggered does not name a spell";
}

TEST_F(CounterAbilitiesTest, MixedFormCountersASpellItsControllerDoesNotOwn)
{
    startGame();
    // B controls the spell, C owns it: it goes to C's graveyard (CR 701.6a), not B's.
    Server_Card *spell = place(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setAnnotation(QStringLiteral("Owner: C"));
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], spell), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin), Response::RespOk);
    EXPECT_EQ(zone(players[2], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[2], ZoneNames::GRAVE)->getCards().first()->getName(), QStringLiteral("Test Insight"));
}

TEST_F(CounterAbilitiesTest, MixedFormHonoursCantBeCounteredForSpellsOnly)
{
    startGame();
    Server_Card *decay = place(players[1], "Test Decay", ZoneNames::STACK);
    Server_Card *seer = place(players[2], "Test Seer", ZoneNames::TABLE);
    Server_Card *token = activate(players[2], seer);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], decay), Response::RespOk);
    resolveCmd(players[0], ruin);
    EXPECT_TRUE(onStack(players[1], decay)) << "can't be countered";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);

    Server_Card *ruin2 = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin2, players[2], token), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin2), Response::RespOk);
    EXPECT_FALSE(onStack(players[2], token));
}

TEST_F(CounterAbilitiesTest, ValidTgtsIsJudgedOnTheSourceOfTheAbility)
{
    startGame();
    Server_Card *idol = place(players[1], "Test Idol", ZoneNames::TABLE);
    Server_Card *seer = place(players[1], "Test Seer", ZoneNames::TABLE);
    Server_Card *idolToken = activate(players[1], idol);
    Server_Card *seerToken = activate(players[1], seer);
    Server_Card *scrap = place(players[0], "Test Scrap", ZoneNames::STACK);
    ASSERT_NE(idolToken, nullptr);
    ASSERT_NE(seerToken, nullptr);
    ASSERT_EQ(arrowCmd(players[0], scrap, players[1], seerToken), Response::RespOk);
    resolveCmd(players[0], scrap);
    EXPECT_TRUE(onStack(players[1], seerToken)) << "a creature's ability is not an artifact's";
    Server_Card *scrap2 = place(players[0], "Test Scrap", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], scrap2, players[1], idolToken), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], scrap2), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], idolToken));
    EXPECT_TRUE(onStack(players[1], seerToken));
}

TEST_F(CounterAbilitiesTest, AnAbilityThatAlreadyLeftTheStackIsAnIllegalTarget)
{
    startGame();
    Server_Card *seer = place(players[1], "Test Seer", ZoneNames::TABLE);
    Server_Card *token = activate(players[1], seer);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], sink, players[1], token), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[1], token), Response::RespOk); // the ability resolves first
    EXPECT_EQ(lifeOf(players[1]), 43);
    const int graves = graveTotal(everyone());
    resolveCmd(players[0], sink);
    EXPECT_EQ(lifeOf(players[1]), 43) << "nothing happens to the source";
    EXPECT_LE(graveTotal(everyone()), graves + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1) << "the permanent is untouched";
}

TEST_F(CounterAbilitiesTest, ACounteredAbilityKeepsItsActivationLimitUse)
{
    startGame();
    Server_Card *limiter = place(players[1], "Test Limiter", ZoneNames::TABLE);
    Server_Card *token = activate(players[1], limiter);
    ASSERT_NE(token, nullptr);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], sink, players[1], token), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], sink), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], token));
    EXPECT_EQ(activate(players[1], limiter), nullptr) << "the countered activation still counts for the turn";
}

TEST_F(CounterAbilitiesTest, UndoPutsTheCounteredAbilityBack)
{
    startGame();
    Server_Card *seer = place(players[1], "Test Seer", ZoneNames::TABLE);
    Server_Card *token = activate(players[1], seer);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], sink, players[1], token), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], sink), Response::RespOk);
    ASSERT_FALSE(onStack(players[1], token));
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    int abilityTokens = 0;
    for (const Server_Card *card : zone(players[1], ZoneNames::STACK)->getCards()) {
        abilityTokens += card->isOfferedAbility() && card->getOfferedAbility() == 0 ? 1 : 0;
    }
    EXPECT_EQ(abilityTokens, 1) << "the ability is back on the stack";
    EXPECT_EQ(graveTotal(everyone()), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the counterspell is back";
}

} // namespace
