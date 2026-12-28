/** @file t8_739_trigger_validcause_test.cpp
 *  @brief ValidCause$ SpellAbility[.YouCtrl|.OppCtrl] on Mode$ LifeLost: the parser reads it, the server records who
 *         controlled the spell or ability that made the player lose life, and damage or a hand change has no cause.
 *         Scripts are made up.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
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
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library (standalone test)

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

class ReconnectServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    int getMaxGameInactivityTime() const override
    {
        return 120;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"sahirish", "Name:Test Sahirish\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                 "T:Mode$ DamageDone | ValidTarget$ You | ValidSource$ Card.YouCtrl | DamageAmount$ EQ1 | "
                 "TriggerZones$ Battlefield | "
                 "Execute$ Tp\n"
                 "T:Mode$ LifeLost | ValidPlayer$ You | TriggerZones$ Battlefield | ValidCause$ SpellAbility.YouCtrl | "
                 "LifeAmount$ EQ1 | Execute$ Tp | Secondary$ True\n"
                 "SVar:Tp:DB$ GainLife | LifeAmount$ 1 | SubAbility$ Dr\n"
                 "SVar:Dr:DB$ GainLife | LifeAmount$ 10 | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ2\n"
                 "SVar:X:Count$ResolvedThisTurn\n"},
    {"oppwatch", "Name:Test Oppwatch\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                 "T:Mode$ LifeLost | ValidPlayer$ You | TriggerZones$ Battlefield | ValidCause$ SpellAbility.OppCtrl | "
                 "LifeAmount$ EQ1 | Execute$ Tg\n"
                 "SVar:Tg:DB$ GainLife | LifeAmount$ 1\n"},
    {"drain", "Name:Test Drain\nManaCost:0\nTypes:Sorcery\n"
              "A:SP$ LoseLife | Cost$ 0 | Defined$ You | LifeAmount$ 1\n"},
    {"oppdrain", "Name:Test Oppdrain\nManaCost:0\nTypes:Sorcery\n"
                 "A:SP$ LoseLife | Cost$ 0 | Defined$ Opponent | LifeAmount$ 1\n"},
    {"ping", "Name:Test Ping\nManaCost:0\nTypes:Sorcery\n"
             "A:SP$ DealDamage | Cost$ 0 | Defined$ You | NumDmg$ 1\n"},
    {"pain", "Name:Test Pain\nManaCost:no cost\nTypes:Land\n"
             "A:AB$ Mana | Cost$ T | Produced$ W | SubAbility$ DBPain\n"
             "SVar:DBPain:DB$ DealDamage | NumDmg$ 1 | Defined$ You\n"},
    {"setlife", "Name:Test Setlife\nManaCost:0\nTypes:Sorcery\n"
                "A:SP$ SetLife | Cost$ 0 | Defined$ You | LifeAmount$ 39\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Sahirish", "Test Oppwatch", "Test Pain"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Test Drain", "Test Oppdrain", "Test Ping", "Test Setlife"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CauseGameTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ReconnectServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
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
        game = new Server_Game(config, room);
        room->addGame(game);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// A card called @p name in @p player's hand (moved there from the library when it is not already in it).
    static Server_Card *inHand(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                Response::RespOk);
            for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                if (!before.contains(card)) {
                    return card;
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

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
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

    int life(Server_Player *player) const
    {
        return player->getCounters().value(0)->getCount();
    }

    /// Puts the named watcher on the battlefield without a command (so it offers nothing).
    Server_Card *watcher(const QString &name)
    {
        Server_Card *card = inHand(players[0], name);
        EXPECT_NE(card, nullptr);
        if (!card) {
            return nullptr;
        }
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                       zone(players[0], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
        return card;
    }

    Server_Card *onTable(Server_Player *player, const QString &name)
    {
        Server_Card *card = inHand(player, name);
        EXPECT_NE(card, nullptr);
        if (!card) {
            return nullptr;
        }
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
        return card;
    }

    /// Casts @p name from @p player's hand and resolves it; the offers it made stay on the stack.
    void cast(Server_Player *player, const QString &name)
    {
        Server_Card *spell = inHand(player, name);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(moveCmd(player, {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        ASSERT_EQ(resolveCmd(player, spell), Response::RespOk);
    }

    void resolveOffers()
    {
        while (!offers(players[0]).isEmpty()) {
            ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
        }
    }
};

TEST_F(CauseGameTest, ASpellsLifeLossTriggersAndTheCauseIsClearedAfter)
{
    startGame();
    onTable(players[0], QStringLiteral("Test Sahirish"));
    cast(players[0], QStringLiteral("Test Drain"));
    EXPECT_EQ(life(players[0]), 39);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(game->lifeLossCauseController, -1) << "the cause lasts only while the effect runs";
    resolveOffers();
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(CauseGameTest, DamageIsNotALifeLossByASpellAndRaisesOneOffer)
{
    startGame();
    onTable(players[0], QStringLiteral("Test Sahirish"));
    cast(players[0], QStringLiteral("Test Ping"));
    EXPECT_EQ(life(players[0]), 39);
    EXPECT_EQ(offers(players[0]).size(), 1) << "damage must not also raise the LifeLost trigger";
    EXPECT_EQ(game->lifeLossCauseController, -1);
}

TEST_F(CauseGameTest, DamageAndLifeLossShareOneResolvedThisTurnCount)
{
    startGame();
    Server_Card *watcher = onTable(players[0], QStringLiteral("Test Sahirish"));
    cast(players[0], QStringLiteral("Test Ping"));
    ASSERT_EQ(offers(players[0]).size(), 1) << "the ping's damage raises the DamageDone half";
    resolveOffers();
    const int afterFirst = life(players[0]);
    EXPECT_EQ(afterFirst, 40);
    cast(players[0], QStringLiteral("Test Drain"));
    ASSERT_EQ(offers(players[0]).size(), 1);
    resolveOffers();
    EXPECT_EQ(life(players[0]), afterFirst - 1 + 1 + 10) << "the second resolution this turn runs the draw part";
    (void)watcher;
}

TEST_F(CauseGameTest, TwoLifeLossesInATurnReachTheSecondResolution)
{
    startGame();
    onTable(players[0], QStringLiteral("Test Sahirish"));
    cast(players[0], QStringLiteral("Test Drain"));
    resolveOffers();
    cast(players[0], QStringLiteral("Test Drain"));
    resolveOffers();
    EXPECT_EQ(life(players[0]), 40 - 1 + 1 - 1 + 1 + 10);
}

TEST_F(CauseGameTest, AnOpponentsSpellIsNotYourCause)
{
    startGame();
    onTable(players[0], QStringLiteral("Test Sahirish"));
    cast(players[1], QStringLiteral("Test Oppdrain"));
    EXPECT_EQ(life(players[0]), 39);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "SpellAbility.YouCtrl ignores an opposing spell";
    EXPECT_EQ(game->lifeLossCauseController, -1);
}

TEST_F(CauseGameTest, OppCtrlJudgesTheOpponentsSpell)
{
    startGame();
    onTable(players[0], QStringLiteral("Test Oppwatch"));
    cast(players[0], QStringLiteral("Test Drain"));
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "your own spell is not an opponent's";
    cast(players[1], QStringLiteral("Test Oppdrain"));
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(CauseGameTest, SetLifeBelowCurrentIsALifeLossBySpell)
{
    startGame();
    onTable(players[0], QStringLiteral("Test Sahirish"));
    cast(players[0], QStringLiteral("Test Setlife"));
    EXPECT_EQ(life(players[0]), 39);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(game->lifeLossCauseController, -1);
}

TEST_F(CauseGameTest, PainlandDamageIsNotALifeLossBySpellEvenInsideAnotherCauseScope)
{
    startGame();
    onTable(players[0], QStringLiteral("Test Oppwatch"));
    Server_Card *pain = onTable(players[0], QStringLiteral("Test Pain"));
    ASSERT_NE(pain, nullptr);
    // a mana ability tapped while some other effect's cause is set must not inherit it (CR 119.3a: damage has no cause)
    const Server_Game::LifeLossCauseScope outer(game, players[1]->getPlayerId());
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_TapForMana::ext);
    cmd->set_card_id(pain->getId());
    cmd->set_ability_index(0);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(life(players[0]), 39);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the painland's damage is not a spell or ability life loss";
    EXPECT_EQ(game->lifeLossCauseController, players[1]->getPlayerId()) << "the outer cause is put back";
}

TEST_F(CauseGameTest, UndoGivesBackLifeAndTheCount)
{
    startGame();
    onTable(players[0], QStringLiteral("Test Sahirish"));
    cast(players[0], QStringLiteral("Test Drain"));
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 39);
    EXPECT_EQ(game->lifeLossCauseController, -1);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40) << "the count went back, so this is the first resolution again (no draw part)";
}

TEST(T8739TriggerValidCause, SecondaryTriggerSharesItsPrimarysResolvedCount)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                       "T:Mode$ DamageDone | ValidTarget$ You | Execute$ Tp\n"
                       "T:Mode$ LifeLost | ValidPlayer$ You | Execute$ Tp | Secondary$ True\n"
                       "T:Mode$ LifeLost | ValidPlayer$ You | Execute$ Other\n"
                       "SVar:Tp:DB$ GainLife | LifeAmount$ 1\nSVar:Other:DB$ GainLife | LifeAmount$ 1\n"));
    const auto &triggers = script.faces.first().triggers;
    ASSERT_EQ(triggers.size(), 3);
    EXPECT_EQ(rules::TriggerSpec::resolvedCountIndex(triggers, 0), 0);
    EXPECT_EQ(rules::TriggerSpec::resolvedCountIndex(triggers, 1), 0);
    EXPECT_EQ(rules::TriggerSpec::resolvedCountIndex(triggers, 2), 2) << "only a Secondary$ line joins another";
}

rules::TriggerSpec parseTrigger(const QString &params)
{
    return rules::TriggerSpec::parse(rules::ScriptAbility::parse(params));
}

TEST(T8739TriggerValidCause, LifeLostReadsSpellAbilityCause)
{
    const auto you = parseTrigger(QStringLiteral(
        "Mode$ LifeLost | ValidPlayer$ You | ValidCause$ SpellAbility.YouCtrl | LifeAmount$ EQ1 | Execute$ X"));
    EXPECT_TRUE(you.unsupported.isEmpty()) << you.unsupported.join(", ").toStdString();
    EXPECT_TRUE(you.validCauseSpellAbility);
    EXPECT_EQ(you.validCausePlayer, rules::TriggerSpec::PlayerFilter::You);

    const auto opp = parseTrigger(
        QStringLiteral("Mode$ LifeLost | ValidPlayer$ You | ValidCause$ SpellAbility.OppCtrl | Execute$ X"));
    EXPECT_TRUE(opp.unsupported.isEmpty());
    EXPECT_EQ(opp.validCausePlayer, rules::TriggerSpec::PlayerFilter::Opponent);
}

TEST(T8739TriggerValidCause, LifeLostOtherCausesStayManual)
{
    for (const char *cause : {"Card.YouCtrl", "SpellAbility.Foo", "Spell"}) {
        const auto spec = parseTrigger(QStringLiteral("Mode$ LifeLost | ValidPlayer$ You | ValidCause$ %1 | Execute$ X")
                                           .arg(QLatin1String(cause)));
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-param:LifeLost.ValidCause"))) << cause;
    }
}

TEST(T8739TriggerValidCause, LifeLostMatchJudgesTheCauseController)
{
    const auto spec = parseTrigger(
        QStringLiteral("Mode$ LifeLost | ValidPlayer$ You | ValidCause$ SpellAbility.YouCtrl | Execute$ X"));
    const rules::TriggerMode *mode = rules::TriggerModeRegistry::instance().find(QStringLiteral("LifeLost"));
    ASSERT_NE(mode, nullptr);
    rules::TriggerContext context;
    context.subjectIsController = true;
    context.sourceKnown = true;
    context.sourceIsController = true;
    EXPECT_TRUE(mode->events.first().matches(spec, context));
    context.sourceIsController = false; // an opponent's spell made them lose life
    EXPECT_FALSE(mode->events.first().matches(spec, context));
    context.sourceKnown = false; // damage and hand changes name no cause
    context.sourceIsController = true;
    EXPECT_FALSE(mode->events.first().matches(spec, context));
}

TEST(T8739TriggerValidCause, SahirLikeCardIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
        "T:Mode$ LifeLost | ValidPlayer$ You | TriggerZones$ Battlefield | ValidCause$ SpellAbility.YouCtrl | "
        "LifeAmount$ EQ1 | Execute$ Pc\n"
        "SVar:Pc:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(", ").toStdString();
}

} // namespace
