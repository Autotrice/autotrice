/** @file trigger_filters_test.cpp
 *  @brief F2: SpellCast ValidSA and trigger Static, IsPresent, CheckSVar: F2: SpellCast ValidSA and trigger Static,
 * IsPresent, CheckSVar Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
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
    {"watch_life", "Name:Test Watch Life\nManaCost:1\nTypes:Artifact\n"
                   "T:Mode$ LifeGained | ValidPlayer$ You | TriggerZones$ Battlefield | FirstTime$ True | "
                   "Execute$ TrigDraw\n"
                   "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"watch_creature", "Name:Test Watch Creature\nManaCost:1\nTypes:Artifact\n"
                       "T:Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.Creature | ValidActivatingPlayer$ You | "
                       "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                       "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"watch_gate", "Name:Test Watch Gate\nManaCost:1\nTypes:Artifact\n"
                   "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | IsPresent$ Creature.YouCtrl | "
                   "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                   "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"watch_spent", "Name:Test Watch Spent\nManaCost:1\nTypes:Artifact\n"
                    "T:Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.ManaSpent GE2 | ValidActivatingPlayer$ You | "
                    "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                    "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"watch_kicked", "Name:Test Watch Kicked\nManaCost:1\nTypes:Artifact\n"
                     "T:Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.Kicked | ValidActivatingPlayer$ You | "
                     "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                     "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"big_bolt", "Name:Test Big Bolt\nManaCost:1 R\nTypes:Instant\n"},
    {"kick_bolt", "Name:Test Kick Bolt\nManaCost:R\nTypes:Instant\nK:Kicker:1\n"},
    {"watch_static", "Name:Test Watch Static\nManaCost:1\nTypes:Artifact\n"
                     "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | Static$ True | "
                     "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                     "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Watch Life", "Test Watch Creature", "Test Watch Gate", "Test Watch Static",
                             "Test Bolt", "Test Watch Spent", "Test Watch Kicked", "Test Big Bolt", "Test Kick Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 22; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerFiltersTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    static Server_Card *
    put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE, bool deckOnly = false)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            if (deckOnly && qstrcmp(from, ZoneNames::DECK) != 0) {
                continue;
            }
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    if (qstrcmp(from, to) == 0) {
                        return cards[i]; // already there
                    }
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

    ResponseContainer rc{0};

    static Server_Card *place(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        return put(player, name, to);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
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

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *found = nullptr;
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                found = c;
            }
        }
        ASSERT_NE(found, nullptr);
        ASSERT_TRUE(found->setCount(value) || found->getCount() == value);
    }

    /// Command_PayCost for @p spell paying @p red red mana from the pool (`kicks` < 0 sends none).
    Response::ResponseCode payCmd(Server_Player *player, Server_Card *spell, int red, int kicks = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PayCost::ext);
        cmd->set_card_id(spell->getId());
        if (kicks >= 0) {
            cmd->set_kicks(kicks);
        }
        cmd->mutable_payment()->set_r(red);
        return send(player, command);
    }

    Response::ResponseCode undoManaCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return send(player, command);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

TEST_F(TriggerFiltersTest, ValidSaSpellCreatureOffersOnlyForACreatureSpell)
{
    startGame();
    place(players[0], "Test Watch Creature");
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    ASSERT_NE(bear, nullptr);

    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an instant is not Spell.Creature";

    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Watch Creature");

    const int hand = handSize(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << "one undo unit";
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerFiltersTest, ValidSaTriggerStaysManualWithoutAutomation)
{
    startGame(false, false);
    place(players[0], "Test Watch Creature");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerFiltersTest, IsPresentGateOnSpellCastIsJudgedWhenTheOfferIsMade)
{
    startGame();
    place(players[0], "Test Watch Gate");
    QList<Server_Card *> bears;
    for (int i = 0; i < 3; ++i) {
        bears.append(put(players[0], "Test Bear", ZoneNames::HAND, true));
        ASSERT_NE(bears.last(), nullptr);
    }
    ASSERT_GE(bears.size(), 3);
    Server_Card *first = bears[0];
    Server_Card *second = bears[1];
    Server_Card *onTable = bears[2];
    ASSERT_EQ(moveCmd(players[0], first, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "you control no creature yet";
    ASSERT_EQ(moveCmd(players[0], onTable, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], second, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerFiltersTest, StaticTrueTriggerWithANonCleanupChainIsNeverOffered)
{
    startGame();
    place(players[0], "Test Watch Static");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "Static$ True resolves without the stack: it stays manual";
}

rules::TriggerSpec specOf(const QString &params)
{
    return rules::TriggerSpec::parse(rules::ScriptAbility::parse(params));
}

TEST(TriggerFiltersParse, LifeGainedFirstTimeIsJudgedAndOtherValuesStayManual)
{
    const rules::TriggerSpec first =
        specOf("Mode$ LifeGained | ValidPlayer$ You | FirstTime$ True | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(first.unsupported.isEmpty());
    EXPECT_TRUE(first.firstTime);
    const rules::TriggerSpec bogus = specOf("Mode$ LifeGained | ValidPlayer$ You | FirstTime$ False | Execute$ X");
    EXPECT_TRUE(bogus.unsupported.contains("trigger-param:LifeGained.FirstTime"));
    EXPECT_FALSE(specOf("Mode$ LifeGained | ValidPlayer$ You | Execute$ X").firstTime);
}

TEST(TriggerFiltersParse, LifeGainedFirstTimeMatchesOnlyWhenNothingWasGainedBefore)
{
    const rules::TriggerSpec spec = specOf("Mode$ LifeGained | ValidPlayer$ You | FirstTime$ True | Execute$ X");
    const rules::TriggerEventRule *rule = rules::TriggerModeRegistry::instance().ruleFor(spec.event);
    ASSERT_NE(rule, nullptr);
    rules::TriggerContext context;
    context.subjectIsController = true;
    EXPECT_FALSE(rule->matches(spec, context)) << "unknown history never matches";
    context.priorLifeGained = 0;
    EXPECT_TRUE(rule->matches(spec, context));
    context.priorLifeGained = 3;
    EXPECT_FALSE(rule->matches(spec, context));
    context.priorLifeGained = 0;
    context.subjectIsController = false;
    EXPECT_FALSE(rule->matches(spec, context)) << "ValidPlayer$ You still applies";
}

TEST(TriggerFiltersParse, BecomesTargetFirstTimeIsAOncePerTurnLimit)
{
    const rules::TriggerSpec spec =
        specOf("Mode$ BecomesTarget | ValidTarget$ Card.Self | FirstTime$ True | TriggerZones$ Battlefield | "
               "Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_EQ(spec.activationLimit, 1);
    const rules::TriggerSpec bogus =
        specOf("Mode$ BecomesTarget | ValidTarget$ Card.Self | FirstTime$ No | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_FALSE(bogus.unsupported.isEmpty());
}

TEST(TriggerFiltersParse, AbilityCastControllerPropsNarrowTheActivator)
{
    const rules::TriggerSpec mine =
        specOf("Mode$ AbilityCast | ValidSA$ Activated.Loyalty+YouCtrl | ValidCard$ Card | Execute$ X");
    EXPECT_TRUE(mine.unsupported.isEmpty());
    EXPECT_EQ(mine.activationKind, "Loyalty");
    EXPECT_EQ(mine.player, rules::TriggerSpec::PlayerFilter::You);
    const rules::TriggerSpec theirs = specOf(
        "Mode$ AbilityCast | ValidSA$ Activated.!ManaAbility+OppCtrl | ValidCard$ Card.inZoneBattlefield | Execute$ X");
    EXPECT_TRUE(theirs.unsupported.isEmpty());
    EXPECT_EQ(theirs.player, rules::TriggerSpec::PlayerFilter::Opponent);
    const rules::TriggerSpec same = specOf("Mode$ AbilityCast | ValidSA$ Activated.Loyalty+OppCtrl | "
                                           "ValidActivatingPlayer$ Opponent | ValidCard$ Card | Execute$ X");
    EXPECT_TRUE(same.unsupported.isEmpty());
    const rules::TriggerSpec clash = specOf("Mode$ AbilityCast | ValidSA$ Activated.Loyalty+OppCtrl | "
                                            "ValidActivatingPlayer$ You | ValidCard$ Card | Execute$ X");
    EXPECT_TRUE(clash.unsupported.contains("trigger-param:AbilityCast.ValidSA"));
}

TEST(TriggerFiltersParse, AbilityCastWithoutAKindOrManaExclusionStaysManual)
{
    // #2172 reads the bare forms: `Activated[.OppCtrl]` is any activated ability, mana abilities included (as with no
    // ValidSA$), and `SpellAbility` never names a mana ability.
    for (const char *sa : {"Activated.OppCtrl", "Activated", "SpellAbility"}) {
        const rules::TriggerSpec spec =
            specOf(QStringLiteral("Mode$ AbilityCast | ValidSA$ %1 | ValidCard$ Card | Execute$ X").arg(sa));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << sa;
        EXPECT_EQ(spec.activationIncludesMana, QString(sa).startsWith("Activated")) << sa;
    }
    for (const char *sa : {"Activated.Outlast", "Spell.OppCtrl", "Activated.Loyalty+Bogus", "SpellAbility.Loyalty"}) {
        const rules::TriggerSpec spec =
            specOf(QStringLiteral("Mode$ AbilityCast | ValidSA$ %1 | ValidCard$ Card | Execute$ X").arg(sa));
        EXPECT_TRUE(spec.unsupported.contains("trigger-param:AbilityCast.ValidSA")) << sa;
    }
}

TEST_F(TriggerFiltersTest, LifeGainedFirstTimeOffersOnlyTheFirstGainOfTheTurn)
{
    startGame();
    place(players[0], "Test Watch Life");
    auto gain = [&](int delta) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(Server_Player::LIFE_COUNTER_ID);
        cmd->set_delta(delta);
        return send(players[0], command);
    };
    ASSERT_EQ(gain(-2), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "losing life is not gaining it";
    ASSERT_EQ(gain(2), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int hand = handSize(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand + 1);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(gain(1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a second gain the same turn is not the first time";
    // #2131 made a manual life change its own undo entry: the first undo takes back the second gain.
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_EQ(handSize(players[0]), hand + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand) << "one undo unit";
}

TEST_F(TriggerFiltersTest, ManaSpentValidSaIsOfferedOncePaidAndOnlyAtTheThreshold)
{
    startGame();
    place(players[0], "Test Watch Spent");
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *big = put(players[0], "Test Big Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    ASSERT_NE(big, nullptr);

    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    setPool(players[0], "r", 1);
    ASSERT_EQ(payCmd(players[0], bolt, 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "one mana is below GE2";

    ASSERT_EQ(moveCmd(players[0], big, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "nothing is known to be spent when the spell is cast";
    setPool(players[0], "r", 2);
    ASSERT_EQ(payCmd(players[0], big, 2), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Watch Spent");

    ASSERT_EQ(undoManaCmd(players[0]), Response::RespOk) << "paying is one undo unit";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the offer goes with the payment";
}

TEST_F(TriggerFiltersTest, KickedValidSaIsOfferedForAKickedSpell)
{
    startGame();
    place(players[0], "Test Watch Kicked");
    Server_Card *spell = put(players[0], "Test Kick Bolt", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], spell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    setPool(players[0], "r", 2);
    ASSERT_EQ(payCmd(players[0], spell, 2, 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Watch Kicked");
}

TEST_F(TriggerFiltersTest, KickedValidSaIsNotOfferedWhenTheKickerIsSkipped)
{
    startGame();
    place(players[0], "Test Watch Kicked");
    Server_Card *spell = put(players[0], "Test Kick Bolt", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], spell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    setPool(players[0], "r", 1);
    ASSERT_EQ(payCmd(players[0], spell, 1, 0), Response::RespOk);
    EXPECT_EQ(spell->getManaSpent().value(3), 1) << "the spell was paid";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "paid without the kicker";
}

TEST(TriggerFiltersParse, PhasePresentZoneFormsAlreadyParseAndTheRestStayRefused)
{
    // Hand, graveyard, library, command/exile (including exiled counters) are supported; Stack stays manual.
    for (const char *form :
         {"IsPresent$ Card.YouCtrl | PresentZone$ Hand | PresentCompare$ EQ0",
          "IsPresent$ Creature.YouOwn | PresentZone$ Graveyard | PresentCompare$ GE3",
          "IsPresent$ Card.Self | PresentZone$ Command", "IsPresent$ Card.Self | PresentZone$ Exile",
          "IsPresent$ Card.Self+counters_GE1_TIME | PresentZone$ Exile"}) {
        const rules::TriggerSpec spec =
            specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | %1 | Execute$ X").arg(form));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << form;
    }
    EXPECT_FALSE(
        specOf("Mode$ Phase | Phase$ Upkeep | IsPresent$ Card.Self | PresentZone$ Stack | Execute$ X")
            .unsupported.isEmpty());
}

TEST(TriggerFiltersParse, CostPropsWaitForThePaidEvent)
{
    for (const char *sa :
         {"Spell.ManaSpent GE4", "Spell.ManaSpent GT3", "Spell.Kicked", "Spell.Kicked+ManaSpent GE2"}) {
        const rules::TriggerSpec spec =
            specOf(QStringLiteral("Mode$ SpellCast | ValidCard$ Card | ValidSA$ %1 | Execute$ X").arg(sa));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << sa;
        EXPECT_TRUE(spec.needsCostFacts) << sa;
    }
    EXPECT_FALSE(specOf("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.Creature | Execute$ X").needsCostFacts);
    // CS3: a compare that 0 satisfies is a free cast, which Play / cascade / discover now report with zero spent.
    for (const char *sa : {"Spell.ManaSpent EQ0", "Spell.ManaSpent LE2", "Spell.ManaSpent GE0", "Spell.ManaSpent NE1",
                           "Spell.ManaSpent LT3", "Spell.Kicked+ManaSpent GE0", "Spell.ManaSpent GTX"}) {
        const rules::TriggerSpec spec =
            specOf(QStringLiteral("Mode$ SpellCast | ValidCard$ Card | ValidSA$ %1 | Execute$ X").arg(sa));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << sa;
        EXPECT_TRUE(spec.needsCostFacts) << sa;
    }
    for (const char *sa : {"Spell.ManaSpent", "Spell.ManaFromSomething", "Spell.Modal"}) {
        const rules::TriggerSpec spec =
            specOf(QStringLiteral("Mode$ SpellCast | ValidCard$ Card | ValidSA$ %1 | Execute$ X").arg(sa));
        EXPECT_TRUE(spec.unsupported.contains("trigger-param:SpellCast.ValidSA")) << sa;
    }
    // CS8: where the mana came from is judged on the paid event, like the amount spent.
    for (const char *sa : {"Spell.ManaFromTreasure", "Spell.ManaFromArtifact", "Spell.ManaFromCreature_2",
                           "Spell.ManaFromCard.StrictlySelf", "Spell.ManaFromTreasure+ManaSpent GE2"}) {
        const rules::TriggerSpec spec =
            specOf(QStringLiteral("Mode$ SpellCast | ValidCard$ Card | ValidSA$ %1 | Execute$ X").arg(sa));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << sa;
        EXPECT_TRUE(spec.needsCostFacts) << sa;
    }
    const rules::TriggerSpec targeted =
        specOf("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.Kicked | TargetsValid$ Creature | Execute$ X");
    EXPECT_TRUE(targeted.unsupported.contains("trigger-param:SpellCast.ValidSA"));
}

TEST(TriggerFiltersParse, CostPropsAreJudgedOnlyOnThePaidEvent)
{
    const rules::TriggerSpec spec =
        specOf("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.ManaSpent GE4 | Execute$ X");
    const rules::TriggerEventRule *rule =
        rules::TriggerModeRegistry::instance().ruleFor(rules::TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    rules::TriggerContext context;
    context.casterIsController = true;
    context.spell.card.typesKnown = true;
    context.spell.paidKnown = true;
    context.spell.manaSpent = 4;
    EXPECT_FALSE(rule->matches(spec, context)) << "the cast event never carries the cost";
    context.spellPaidEvent = true;
    EXPECT_TRUE(rule->matches(spec, context));
    context.spell.manaSpent = 3;
    EXPECT_FALSE(rule->matches(spec, context));
    context.spell.manaSpent = 4;
    context.spell.paidKnown = false;
    EXPECT_FALSE(rule->matches(spec, context)) << "an unknown cost never matches";
}

} // namespace
