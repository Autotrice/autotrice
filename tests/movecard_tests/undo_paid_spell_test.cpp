/** @file undo_paid_spell_test.cpp
 *  @brief #3746: the undo of a cast takes its payment back too, or changes nothing. Made-up cards.
 */

#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/remembered_object.h"
#include "game/rewind_vote.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/undo_entries.h"
#include "game_state_dump.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

const std::pair<const char *, const char *> kScripts[] = {
    {"grove", "Name:Test Grove\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"coast", "Name:Test Coast\nTypes:Land\nA:AB$ Mana | Cost$ T PayLife<1> | Produced$ G\n"},
    {"isle", "Name:Test Isle\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ U\n"},
    {"den", "Name:Test Den\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature\n"},
    {"miller", "Name:Test Miller\nTypes:Land\nA:AB$ Mana | Cost$ T Mill<1> | Produced$ G\n"},
    {"sprout", "Name:Test Sprout\nManaCost:G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"bloom", "Name:Test Bloom\nManaCost:X G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ X\nSVar:X:Count$xPaid\n"},
    {"growth", "Name:Test Growth\nManaCost:1 G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"reducer", "Name:Test Reducer\nManaCost:1\nTypes:Artifact\n"
                "S:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"gem", "Name:Test Gem\nTypes:Artifact Treasure\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ G\n"},
    {"engine", "Name:Test Engine\nManaCost:2\nTypes:Artifact\nA:AB$ GainLife | Cost$ G | LifeAmount$ 1\n"},
    {"leader", "Name:Test Leader\nManaCost:G\nTypes:Legendary Creature Human\nPT:2/2\n"},
    {"doom", "Name:Test Doom\nManaCost:G\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
};

std::string makeDeck(bool commander)
{
    DeckList deck;
    if (commander) {
        deck.setBannerCard(CardRef{"Test Leader"});
    }
    for (const char *name : {"Test Sprout", "Test Bloom", "Test Growth", "Test Reducer", "Test Gem", "Test Engine",
                             "Test Leader", "Test Doom", "Test Den", "Test Miller", "Test Coast", "Test Isle"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 60; ++i) {
        deck.addCard("Test Grove", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UndoPaidSpellTest : public ::testing::Test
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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
            cmd.set_deck(makeDeck(commander));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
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

    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode
    cast(Server_Player *player, const Server_Card *card, const char *from = ZoneNames::HAND)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(from);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->set_intent(Command_MoveCard::INTENT_CAST);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return run(player, command);
    }

    static Response::ResponseCode tap(Server_Player *player, const Server_Card *land)
    {
        GameCommand command;
        auto *tapped = command.MutableExtension(Command_TapForMana::ext);
        tapped->set_card_id(land->getId());
        tapped->set_ability_index(0);
        return run(player, command);
    }

    static Response::ResponseCode
    pay(Server_Player *player, const Server_Card *spell, const QList<const Server_Card *> &sources = {}, int x = -1)
    {
        GameCommand command;
        auto *payment = command.MutableExtension(Command_PayCost::ext);
        payment->set_card_id(spell->getId());
        for (const Server_Card *source : sources) {
            payment->add_sources()->set_card_id(source->getId());
        }
        if (x >= 0) {
            payment->set_x(x);
        }
        return run(player, command);
    }

    static Response::ResponseCode activate(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *activated = command.MutableExtension(Command_ActivateAbility::ext);
        activated->set_card_id(card->getId());
        activated->set_ability_index(0);
        activated->set_pay_cost(true);
        return run(player, command);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return run(player, command);
    }

    static Response::ResponseCode undo(Server_Player *player, int toId = -1)
    {
        GameCommand command;
        auto *undone = command.MutableExtension(Command_UndoResolve::ext);
        if (toId >= 0) {
            undone->set_to_record_id(toId);
        }
        return run(player, command);
    }

    static Response::ResponseCode undoMana(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return run(player, command);
    }

    static Server_Counter *counterOf(const Server_Player *player, const char *name)
    {
        for (Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String(name)) {
                return counter;
            }
        }
        return nullptr;
    }

    /// Changed by hand.
    static Response::ResponseCode changeCounter(Server_Player *player, const char *name, int delta)
    {
        GameCommand command;
        auto *change = command.MutableExtension(Command_IncCounter::ext);
        change->set_counter_id(counterOf(player, name)->getId());
        change->set_delta(delta);
        return run(player, command);
    }

    static int green(const Server_Player *player)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String("g")) {
                return counter->getCount();
            }
        }
        return -1;
    }

    /// Undoes without the end of a command, which sends the notices off; returns the ones @p player gets. The others
    /// get a copy of their own when a name is hidden from them.
    static QList<Event_GameLogNotice>
    undoNotices(Server_Player *player, Response::ResponseCode &response, int toId = -1)
    {
        Command_UndoResolve command;
        if (toId >= 0) {
            command.set_to_record_id(toId);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        response = player->cmdUndoResolve(command, rc, ges);
        QList<Event_GameLogNotice> notices;
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToPrivate)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
        return notices;
    }

    static int countOf(const QList<Event_GameLogNotice> &notices, Event_GameLogNotice::NoticeType type)
    {
        return int(std::count_if(notices.cbegin(), notices.cend(),
                                 [type](const Event_GameLogNotice &notice) { return notice.notice_type() == type; }));
    }

    QList<int> historyIds() const
    {
        QList<int> ids;
        for (int i = 0; i < game->resolveRecordCount(); ++i) {
            ids.append(game->resolveRecordAt(i).id);
        }
        return ids;
    }

    /// The card leaves the battlefield outside any command, so no entry knows of it.
    static void bury(Server_Player *player, const Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    static bool isIn(Server_Player *player, const char *name, Server_Card *card)
    {
        return zone(player, name)->getCards().contains(card);
    }

    QStringList dump() const
    {
        return gamedump::dumpState(game);
    }

    void expectSame(const QStringList &want) const
    {
        EXPECT_TRUE(dump() == want) << gamedump::firstDifference(want, dump()).toStdString();
    }

    Server_Player *active() const
    {
        return players[game->getActivePlayer()];
    }
};

/// The undo of an action that made no mana leaves the mana alone, also while some was floating before it.
TEST_F(UndoPaidSpellTest, ManaMadeAfterACastCanStillBeTakenBackOnceTheCastIsUndone)
{
    startGame();
    Server_Player *p = active();
    Server_Card *first = put(p, "Test Grove");
    Server_Card *second = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    ASSERT_EQ(tap(p, first), Response::RespOk);
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(tap(p, second), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    ASSERT_TRUE(isIn(p, ZoneNames::HAND, sprout));
    ASSERT_EQ(green(p), 2);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_FALSE(second->getTapped());
    EXPECT_TRUE(first->getTapped());
    EXPECT_EQ(green(p), 1);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_FALSE(first->getTapped());
    EXPECT_EQ(green(p), 0);
}

/// The undo of a life change puts back the life alone, not the mana pool of that moment.
TEST_F(UndoPaidSpellTest, TheUndoOfALifeChangeKeepsTheManaMadeSince)
{
    startGame();
    Server_Player *p = active();
    ASSERT_NE(counterOf(p, "life"), nullptr);
    const int before = counterOf(p, "life")->getCount();
    Server_Card *grove = put(p, "Test Grove");
    ASSERT_EQ(changeCounter(p, "life", -3), Response::RespOk);
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(counterOf(p, "life")->getCount(), before);
    EXPECT_EQ(green(p), 1) << "the mana made since";
    EXPECT_EQ(undoMana(p), Response::RespOk);
    EXPECT_FALSE(grove->getTapped());
    EXPECT_EQ(green(p), 0);
}

TEST_F(UndoPaidSpellTest, TheUndoOfALifeChangeKeepsAllFloatingMana)
{
    startGame();
    Server_Player *p = active();
    ASSERT_NE(counterOf(p, "life"), nullptr);
    const int before = counterOf(p, "life")->getCount();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *first = put(p, "Test Grove");
    ASSERT_EQ(tap(p, first), Response::RespOk);
    ASSERT_EQ(changeCounter(p, "life", -3), Response::RespOk);
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(counterOf(p, "life")->getCount(), before);
    EXPECT_EQ(green(p), 2) << "the mana made since";
    EXPECT_EQ(undoMana(p), Response::RespOk);
    EXPECT_FALSE(grove->getTapped());
    EXPECT_EQ(undoMana(p), Response::RespOk);
    EXPECT_FALSE(first->getTapped());
    EXPECT_EQ(green(p), 0);
}

/// A mana ability makes no entry, so the life paid for it since stays paid, until Undo mana.
TEST_F(UndoPaidSpellTest, TheUndoOfALifeChangeKeepsTheLifePaidForMana)
{
    startGame();
    Server_Player *p = active();
    Server_Card *coast = put(p, "Test Coast");
    const int before = counterOf(p, "life")->getCount();
    ASSERT_EQ(changeCounter(p, "life", -3), Response::RespOk);
    ASSERT_EQ(tap(p, coast), Response::RespOk);
    ASSERT_EQ(counterOf(p, "life")->getCount(), before - 4);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(counterOf(p, "life")->getCount(), before - 1);
    EXPECT_EQ(green(p), 1);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_EQ(counterOf(p, "life")->getCount(), before);
    EXPECT_FALSE(coast->getTapped());
}

/// A later life change has an entry of its own: the newest goes first, and each takes back its own part.
TEST_F(UndoPaidSpellTest, TwoLifeChangesAreUndoneOneByOne)
{
    startGame();
    Server_Player *p = active();
    const int before = counterOf(p, "life")->getCount();
    ASSERT_EQ(changeCounter(p, "life", -3), Response::RespOk);
    ASSERT_EQ(changeCounter(p, "life", -5), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(counterOf(p, "life")->getCount(), before - 3);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(counterOf(p, "life")->getCount(), before);
}

/// Another player's action since is the newest entry: undoing it is asked of that player, and nothing changes.
TEST_F(UndoPaidSpellTest, ALifeChangeIsNotUndonePastAnotherPlayersAction)
{
    startGame();
    Server_Player *p = active();
    Server_Player *other = players[1 - game->getActivePlayer()];
    const int mine = counterOf(p, "life")->getCount();
    const int theirs = counterOf(other, "life")->getCount();
    ASSERT_EQ(changeCounter(p, "life", -3), Response::RespOk);
    const int target = game->lastUndoEntry().id;
    ASSERT_EQ(changeCounter(other, "life", -2), Response::RespOk);
    undo(p, target);
    EXPECT_EQ(counterOf(p, "life")->getCount(), mine - 3);
    EXPECT_EQ(counterOf(other, "life")->getCount(), theirs - 2);
}

/// The undo of an action that emptied the pool puts its own mana history back, keeping mana made since.
TEST_F(UndoPaidSpellTest, TheUndoOfAnEmptiedPoolKeepsNewerManaInItsHistory)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *isle = put(p, "Test Isle");
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    GameCommand command;
    command.MutableExtension(Command_SetActivePhase::ext)->set_phase(4);
    ASSERT_EQ(run(p, command), Response::RespOk);
    ASSERT_EQ(green(p), 0);
    ASSERT_TRUE(game->hasUndoEntries());
    ASSERT_EQ(tap(p, isle), Response::RespOk);
    ASSERT_EQ(counterOf(p, "u")->getCount(), 1);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(green(p), 1);
    EXPECT_EQ(counterOf(p, "u")->getCount(), 1) << "the newer tap is kept";
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_EQ(counterOf(p, "u")->getCount(), 0);
    EXPECT_EQ(green(p), 1);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_EQ(green(p), 0);
    EXPECT_FALSE(grove->getTapped());
}

/// The limit case: the pool itself changed by hand, then a land tapped for the same colour.
TEST_F(UndoPaidSpellTest, TheUndoOfAManaCounterChangeKeepsTheManaMadeSince)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    ASSERT_EQ(changeCounter(p, "g", 2), Response::RespOk);
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    ASSERT_EQ(green(p), 3);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(green(p), 1);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_EQ(green(p), 0);
    EXPECT_FALSE(grove->getTapped());
}

/// Floating mana (free and restricted), counters and effects: two captures are equal until one of them changes.
TEST_F(UndoPaidSpellTest, TwoCapturesOfAnUnchangedGameAreTheSame)
{
    using gamestate::GameStateDelta;
    using gamestate::GameStateSnapshot;
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *den = put(p, "Test Den");
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    ASSERT_EQ(tap(p, den), Response::RespOk);
    ASSERT_EQ(green(p), 2);
    ASSERT_TRUE(grove->setCounter(1, 2));
    EffectStatic effect;
    effect.controllerId = p->getPlayerId();
    effect.sourcePlayerId = p->getPlayerId();
    effect.sourceCardId = grove->getId();
    effect.statics << "StaticsA";
    game->addEffectStatic(effect);
    EndOfTurnBuff buff;
    buff.targetPlayerId = p->getPlayerId();
    buff.targetCardId = den->getId();
    buff.addPower = 1;
    game->addEotBuffs({buff});

    const GameStateSnapshot before = GameStateSnapshot::capture(game);
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
    EXPECT_TRUE(GameStateDelta::diff(before, GameStateSnapshot::capture(game)).isEmpty());

    ASSERT_TRUE(grove->setCounter(1, 3));
    EXPECT_FALSE(before.sameAs(GameStateSnapshot::capture(game)));
    ASSERT_TRUE(grove->setCounter(1, 2));
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_FALSE(before.sameAs(GameStateSnapshot::capture(game)));
}

/// #3746: the mana was tapped before the cast, so it is back in the pool, and Undo mana goes on from there.
TEST_F(UndoPaidSpellTest, UndoOfACastGivesTheManaBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout), Response::RespOk);
    ASSERT_EQ(green(p), 0);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, sprout));
    EXPECT_EQ(green(p), 1);
    expectSame(tapped);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    expectSame(start);
}

/// The payment tapped the lands itself.
TEST_F(UndoPaidSpellTest, UndoOfACastUntapsTheSourcesOfItsPayment)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    ASSERT_TRUE(grove->getTapped());

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_FALSE(grove->getTapped());
    expectSame(start);
}

/// Paid by hand: the change of the pool is an action with an entry of its own.
TEST_F(UndoPaidSpellTest, ManaTakenOutOfThePoolByHandComesBackWithItsOwnUndo)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    int id = -1;
    for (const Server_Counter *counter : p->getCounters()) {
        id = counter->getName() == QLatin1String("g") ? counter->getId() : id;
    }
    GameCommand command;
    command.MutableExtension(Command_IncCounter::ext)->set_counter_id(id);
    command.MutableExtension(Command_IncCounter::ext)->set_delta(-1);
    ASSERT_EQ(run(p, command), Response::RespOk);
    ASSERT_EQ(green(p), 0);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(green(p), 1);
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(tapped);
}

TEST_F(UndoPaidSpellTest, UndoOfACastWithXGivesAllOfItsManaBack)
{
    startGame();
    Server_Player *p = active();
    const QList<const Server_Card *> groves{put(p, "Test Grove"), put(p, "Test Grove"), put(p, "Test Grove")};
    Server_Card *bloom = put(p, "Test Bloom", ZoneNames::HAND);
    for (const Server_Card *grove : groves) {
        ASSERT_EQ(tap(p, grove), Response::RespOk);
    }
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, bloom), Response::RespOk);
    ASSERT_EQ(pay(p, bloom, {}, 2), Response::RespOk);
    ASSERT_EQ(green(p), 0);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(green(p), 3);
    expectSame(tapped);
}

/// Only what was paid comes back, not the printed cost.
TEST_F(UndoPaidSpellTest, UndoOfACastWithAReducedCostGivesBackWhatWasPaid)
{
    startGame();
    Server_Player *p = active();
    put(p, "Test Reducer");
    const QList<const Server_Card *> groves{put(p, "Test Grove"), put(p, "Test Grove")};
    Server_Card *growth = put(p, "Test Growth", ZoneNames::HAND);
    for (const Server_Card *grove : groves) {
        ASSERT_EQ(tap(p, grove), Response::RespOk);
    }
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, growth), Response::RespOk);
    ASSERT_EQ(pay(p, growth), Response::RespOk);
    ASSERT_EQ(green(p), 1);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(green(p), 2);
    expectSame(tapped);
}

TEST_F(UndoPaidSpellTest, UndoOfACastPaidWithATreasureGivesTheTreasureBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *first = put(p, "Test Gem");
    Server_Card *second = put(p, "Test Gem");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    // Sacrificed before the cast: the mana comes back, then Undo mana brings the Treasure back.
    ASSERT_EQ(tap(p, first), Response::RespOk);
    ASSERT_TRUE(isIn(p, ZoneNames::GRAVE, first));
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(green(p), 1);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::TABLE, first));
    EXPECT_EQ(green(p), 0);

    // Sacrificed after the cast, so the entry of the cast is older than the sacrifice.
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(tap(p, second), Response::RespOk);
    ASSERT_EQ(pay(p, sprout), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, sprout));
    EXPECT_EQ(green(p), 1);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::TABLE, second));
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(start.size(), dump().size());
}

TEST_F(UndoPaidSpellTest, UndoOfACommanderCastGivesTheTaxBack)
{
    startGame(true);
    Server_Player *p = active();
    const QList<const Server_Card *> groves{put(p, "Test Grove"), put(p, "Test Grove"), put(p, "Test Grove")};
    Server_Card *leader = zone(p, ZoneNames::COMMAND)->getCards().first();
    const QStringList start = dump();
    // The first cast costs G, the second G and two more.
    ASSERT_EQ(cast(p, leader, ZoneNames::COMMAND), Response::RespOk);
    ASSERT_EQ(pay(p, leader, {groves[0]}), Response::RespOk);
    const QStringList firstPaid = dump();
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(start);

    ASSERT_EQ(cast(p, leader, ZoneNames::COMMAND), Response::RespOk);
    EXPECT_EQ(leader->getCastTaxOwed(), 0) << "the undone cast doesn't count";
    ASSERT_EQ(pay(p, leader, {groves[0]}), Response::RespOk);
    EXPECT_EQ(firstPaid.size(), dump().size());
    CardToMove back;
    back.set_card_id(leader->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::STACK), {&back}, zone(p, ZoneNames::COMMAND), 0, 0),
              Response::RespOk);
    const_cast<Server_Card *>(groves[0])->setTapped(false);
    const QStringList again = dump();
    ASSERT_EQ(cast(p, leader, ZoneNames::COMMAND), Response::RespOk);
    ASSERT_EQ(leader->getCastTaxOwed(), 2);
    ASSERT_EQ(pay(p, leader, groves), Response::RespOk);
    ASSERT_TRUE(groves[2]->getTapped());
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(again);
}

/// Mana made after the payment comes first; the refusal changes nothing.
TEST_F(UndoPaidSpellTest, UndoOfACastIsRefusedWhileNewerManaIsInTheWay)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *other = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    ASSERT_EQ(tap(p, other), Response::RespOk);
    const QStringList now = dump();

    EXPECT_NE(undo(p), Response::RespOk);
    expectSame(now);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(start);
}

/// A payment of another spell is never taken: the undone one was not paid for.
TEST_F(UndoPaidSpellTest, UndoOfAnUnpaidCastLeavesThePaymentOfAnotherSpell)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *first = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *second = put(p, "Test Growth", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(cast(p, first), Response::RespOk);
    ASSERT_EQ(cast(p, second), Response::RespOk);
    ASSERT_EQ(pay(p, first, {grove}), Response::RespOk);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, second));
    EXPECT_TRUE(grove->getTapped()) << "the first spell is still paid for";
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(start);
}

/// The entry is refused after the payment was taken back: the payment has to be there again.
TEST_F(UndoPaidSpellTest, ARefusedUndoPutsThePaymentBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *bystander = put(p, "Test Growth", ZoneNames::HAND);
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    // A card the cast left in hand leaves it outside any command: the entry names it and cannot put it back.
    CardToMove away;
    away.set_card_id(bystander->getId());
    GameEventStorage awayGes;
    ASSERT_EQ(p->moveCard(awayGes, zone(p, ZoneNames::HAND), {&away}, zone(p, ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    const QStringList now = dump();

    EXPECT_NE(undo(p), Response::RespOk);
    expectSame(now);
    EXPECT_TRUE(grove->getTapped());
    EXPECT_EQ(undoMana(p), Response::RespOk) << "the payment is still in the history";
    EXPECT_FALSE(grove->getTapped());
}

/// Another player's undo has to be approved first, and touches the payment only then.
TEST_F(UndoPaidSpellTest, AnotherPlayersUndoTakesThePaymentBackOnceApproved)
{
    startGame();
    Server_Player *p = active();
    Server_Player *other = players[1 - game->getActivePlayer()];
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    const QStringList paid = dump();

    ASSERT_EQ(undo(other), Response::RespOk);
    ASSERT_TRUE(rewindvote::isPending(game));
    expectSame(paid);
    GameCommand refuse;
    refuse.MutableExtension(Command_RewindVote::ext)->set_vote(Command_RewindVote::DENY);
    ASSERT_EQ(run(p, refuse), Response::RespOk);
    expectSame(paid);

    ASSERT_EQ(undo(other), Response::RespOk);
    GameCommand approve;
    approve.MutableExtension(Command_RewindVote::ext)->set_vote(Command_RewindVote::APPROVE);
    ASSERT_EQ(run(p, approve), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    expectSame(start);
}

/// Two paid spells that have resolved, and a paid ability that has: the rewind takes back all three payments.
TEST_F(UndoPaidSpellTest, ARewindPastResolvedSpellsAndAbilitiesGivesTheirManaBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *engine = put(p, "Test Engine");
    const QList<const Server_Card *> groves{put(p, "Test Grove"), put(p, "Test Grove"), put(p, "Test Grove")};
    Server_Card *first = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *second = put(p, "Test Sprout", ZoneNames::HAND);
    for (const Server_Card *grove : groves) {
        ASSERT_EQ(tap(p, grove), Response::RespOk);
    }
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, first), Response::RespOk);
    const int target = game->lastUndoEntry().id;
    ASSERT_EQ(pay(p, first), Response::RespOk);
    ASSERT_EQ(activate(p, engine), Response::RespOk);
    ASSERT_EQ(green(p), 1);
    ASSERT_EQ(resolve(p, zone(p, ZoneNames::STACK)->getCards().last()), Response::RespOk);
    ASSERT_EQ(resolve(p, first), Response::RespOk);
    ASSERT_EQ(cast(p, second), Response::RespOk);
    ASSERT_EQ(pay(p, second), Response::RespOk);
    ASSERT_EQ(resolve(p, second), Response::RespOk);
    ASSERT_EQ(green(p), 0);
    ASSERT_TRUE(zone(p, ZoneNames::STACK)->getCards().isEmpty());

    ASSERT_EQ(undo(p, target), Response::RespOk);
    EXPECT_EQ(green(p), 3);
    expectSame(tapped);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(undoMana(p), Response::RespOk);
    }
    EXPECT_FALSE(groves[0]->getTapped());
}

/// The same one undo at a time.
TEST_F(UndoPaidSpellTest, UndoOfAResolvedSpellAndThenOfItsCastGivesTheManaBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    const QStringList paid = dump();
    ASSERT_EQ(resolve(p, sprout), Response::RespOk);

    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(paid);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_FALSE(grove->getTapped());
    expectSame(start);
}

/// Tap, cast, pay, tap, cast, pay: the second land was tapped after the first payment, so it goes back as well.
TEST_F(UndoPaidSpellTest, ARewindOverTwoSpellsTakesTheManaMadeBetweenThemBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *other = put(p, "Test Grove");
    Server_Card *first = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *second = put(p, "Test Sprout", ZoneNames::HAND);
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, first), Response::RespOk);
    const int target = game->lastUndoEntry().id;
    ASSERT_EQ(pay(p, first), Response::RespOk);
    ASSERT_EQ(tap(p, other), Response::RespOk);
    ASSERT_EQ(cast(p, second), Response::RespOk);
    ASSERT_EQ(pay(p, second), Response::RespOk);
    undoentries::clearKeyframes(game); // so that the entries go one by one

    ASSERT_EQ(undo(p, target), Response::RespOk);
    EXPECT_FALSE(other->getTapped());
    EXPECT_EQ(green(p), 1);
    expectSame(tapped);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_FALSE(grove->getTapped());
    EXPECT_NE(undoMana(p), Response::RespOk) << "nothing is left behind";
}

TEST_F(UndoPaidSpellTest, ARewindOverTwoResolvedSpellsTakesTheManaMadeBetweenThemBack)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *other = put(p, "Test Grove");
    Server_Card *first = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *second = put(p, "Test Sprout", ZoneNames::HAND);
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    const QStringList tapped = dump();
    ASSERT_EQ(cast(p, first), Response::RespOk);
    const int target = game->lastUndoEntry().id;
    ASSERT_EQ(pay(p, first), Response::RespOk);
    ASSERT_EQ(tap(p, other), Response::RespOk);
    ASSERT_EQ(cast(p, second), Response::RespOk);
    ASSERT_EQ(pay(p, second), Response::RespOk);
    ASSERT_EQ(resolve(p, second), Response::RespOk);
    ASSERT_EQ(resolve(p, first), Response::RespOk);

    ASSERT_EQ(undo(p, target), Response::RespOk);
    EXPECT_FALSE(other->getTapped());
    expectSame(tapped);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_NE(undoMana(p), Response::RespOk) << "nothing is left behind";
}

/// The older of two casts can't be undone: the newer one, its payment and the history are put back.
TEST_F(UndoPaidSpellTest, ARewindThatIsRefusedHalfwayChangesNothing)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *other = put(p, "Test Grove");
    Server_Card *first = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *second = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *bystander = put(p, "Test Growth", ZoneNames::HAND);
    ASSERT_EQ(cast(p, first), Response::RespOk);
    const int target = game->lastUndoEntry().id;
    ASSERT_EQ(pay(p, first, {grove}), Response::RespOk);
    CardToMove away;
    away.set_card_id(bystander->getId());
    GameEventStorage awayGes;
    ASSERT_EQ(p->moveCard(awayGes, zone(p, ZoneNames::HAND), {&away}, zone(p, ZoneNames::GRAVE), 0, 0),
              Response::RespOk); // outside any command: the entry of the first cast names it in hand
    ASSERT_EQ(cast(p, second), Response::RespOk);
    ASSERT_EQ(pay(p, second, {other}), Response::RespOk);
    ASSERT_EQ(resolve(p, second), Response::RespOk);
    const QStringList now = dump();
    const QList<int> ids = historyIds();

    Response::ResponseCode response = Response::RespOk;
    const auto notices = undoNotices(p, response, target);
    EXPECT_NE(response, Response::RespOk);
    expectSame(now);
    EXPECT_EQ(historyIds(), ids);
    EXPECT_EQ(countOf(notices, Event_GameLogNotice::UNDO_RESOLVE_FAILED), 1);
    EXPECT_EQ(countOf(notices, Event_GameLogNotice::RESOLVE_UNDONE), 0) << "nobody is told of what was put back";
    EXPECT_EQ(countOf(notices, Event_GameLogNotice::MANA_UNDONE), 0);
    // The entries that were put back still work.
    ASSERT_EQ(undo(p), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, second));
    EXPECT_FALSE(other->getTapped());
    EXPECT_TRUE(grove->getTapped());
}

/// Undo mana can't clear the way either, so a refusal would block both for good: the undo goes on without the mana.
TEST_F(UndoPaidSpellTest, UndoOfACastGoesOnWithoutTheManaWhenUndoManaIsStuck)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *other = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    ASSERT_EQ(tap(p, other), Response::RespOk);
    bury(p, other);
    ASSERT_NE(undoMana(p), Response::RespOk);

    Response::ResponseCode response = Response::RespContextError;
    const auto notices = undoNotices(p, response);
    EXPECT_EQ(response, Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, sprout));
    EXPECT_TRUE(grove->getTapped());
    EXPECT_EQ(countOf(notices, Event_GameLogNotice::RESOLVE_UNDONE), 1);
    EXPECT_EQ(countOf(notices, Event_GameLogNotice::MANA_UNDONE), 0);
    ASSERT_EQ(countOf(notices, Event_GameLogNotice::UNDO_MANA_FAILED), 1);
    for (const Event_GameLogNotice &notice : notices) {
        if (notice.notice_type() == Event_GameLogNotice::UNDO_MANA_FAILED) {
            EXPECT_NE(notice.reason().find("could not be returned"), std::string::npos) << notice.reason();
        }
    }
}

/// Undo mana still works at first, so the rewind is refused whole; one undo at a time then gets all the way.
TEST_F(UndoPaidSpellTest, ARewindRefusedOverLostManaStillGoesOneUndoAtATime)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *lost = put(p, "Test Grove");
    Server_Card *third = put(p, "Test Grove");
    Server_Card *first = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *second = put(p, "Test Sprout", ZoneNames::HAND);
    ASSERT_EQ(cast(p, first), Response::RespOk);
    const int target = game->lastUndoEntry().id;
    ASSERT_EQ(pay(p, first, {grove}), Response::RespOk);
    ASSERT_EQ(tap(p, lost), Response::RespOk);
    bury(p, lost);
    ASSERT_EQ(cast(p, second), Response::RespOk);
    ASSERT_EQ(pay(p, second, {third}), Response::RespOk);
    undoentries::clearKeyframes(game);
    const QStringList now = dump();
    const QList<int> ids = historyIds();

    EXPECT_NE(undo(p, target), Response::RespOk);
    expectSame(now);
    EXPECT_EQ(historyIds(), ids);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, second));
    EXPECT_FALSE(third->getTapped());
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, first));
    EXPECT_TRUE(zone(p, ZoneNames::STACK)->getCards().isEmpty());
}

/// A refused rewind made a sacrificed token again and took it away once more. What an older entry says of that token,
/// and what the game noted of its return, is as before, so the entry finds the token once it is really back.
TEST_F(UndoPaidSpellTest, ARefusedRewindKeepsWhatOlderEntriesSayOfASacrificedToken)
{
    startGame();
    Server_Player *p = active();
    Server_Card *reducer = put(p, "Test Reducer");
    Server_Card *leader = put(p, "Test Leader");
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *second = put(p, "Test Sprout", ZoneNames::HAND);
    Server_Card *blocker = put(p, "Test Growth", ZoneNames::HAND);
    GameCommand command;
    auto *made = command.MutableExtension(Command_CreateToken::ext);
    made->set_zone(ZoneNames::TABLE);
    made->set_card_name("Test Gem");
    made->set_destroy_on_zone_change(true);
    made->set_x(0);
    made->set_y(0);
    ASSERT_EQ(run(p, command), Response::RespOk);
    const auto gemOnTable = [p]() -> Server_Card * {
        for (Server_Card *card : zone(p, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == QLatin1String("Test Gem")) {
                return card;
            }
        }
        return nullptr;
    };
    Server_Card *gem = gemOnTable();
    ASSERT_NE(gem, nullptr);
    // An effect that lasts while the Leader is there, and names the token.
    EffectStatic effect;
    effect.controllerId = p->getPlayerId();
    effect.sourcePlayerId = p->getPlayerId();
    effect.sourceCardId = reducer->getId();
    effect.sourceCard = reducer;
    effect.remembers = true;
    effect.remembered = {recordObject(leader)};
    effect.imprinted = {recordObject(gem)};
    effect.exileOnMoved = true;
    game->addEffectStatic(effect);
    Server_Card *doom = put(p, "Test Doom", ZoneNames::STACK);
    GameCommand aim;
    auto *arrow = aim.MutableExtension(Command_CreateArrow::ext);
    arrow->set_start_player_id(p->getPlayerId());
    arrow->set_start_zone(ZoneNames::STACK);
    arrow->set_start_card_id(doom->getId());
    arrow->set_target_player_id(p->getPlayerId());
    arrow->set_target_zone(ZoneNames::TABLE);
    arrow->set_target_card_id(leader->getId());
    ASSERT_EQ(run(p, aim), Response::RespOk);
    ASSERT_EQ(resolve(p, doom), Response::RespOk);
    ASSERT_TRUE(isIn(p, ZoneNames::GRAVE, leader));
    ASSERT_TRUE(game->getEffectStatics().isEmpty());

    // Mana made after the payment, so the rewind takes the sacrifice back before it finds that the cast can't be
    // undone.
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    const int target = game->lastUndoEntry().id;
    ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
    ASSERT_EQ(tap(p, gem), Response::RespOk);
    ASSERT_EQ(gemOnTable(), nullptr);
    {
        CardToMove away;
        away.set_card_id(blocker->getId());
        GameEventStorage awayGes;
        ASSERT_EQ(p->moveCard(awayGes, zone(p, ZoneNames::HAND), {&away}, zone(p, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk); // outside any command: the first cast's entry names it in hand
    }
    Server_Card *drawn = put(p, "Test Growth", ZoneNames::HAND); // outside any command: the entry doesn't know of it
    ASSERT_EQ(cast(p, second), Response::RespOk);
    undoentries::clearKeyframes(game);
    const QStringList now = dump();
    const auto returns = game->returnedAs.size();
    ASSERT_NE(undo(p, target), Response::RespOk);
    expectSame(now);
    EXPECT_EQ(game->returnedAs.size(), returns);

    ASSERT_EQ(undo(p), Response::RespOk) << "the second cast";
    CardToMove move;
    move.set_card_id(drawn->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::HAND), {&move}, zone(p, ZoneNames::DECK), 0, 0), Response::RespOk);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    ASSERT_NE(gemOnTable(), nullptr);
    {
        CardToMove back;
        back.set_card_id(blocker->getId());
        GameEventStorage backGes;
        ASSERT_EQ(p->moveCard(backGes, zone(p, ZoneNames::GRAVE), {&back}, zone(p, ZoneNames::HAND), 0, 0),
                  Response::RespOk);
    }
    ASSERT_EQ(undo(p), Response::RespOk) << "the first cast";
    EXPECT_FALSE(grove->getTapped());
    ASSERT_EQ(undo(p), Response::RespOk) << "the spell that killed the Leader";
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const QList<RememberedObject> &imprinted = game->getEffectStatics().first().imprinted;
    ASSERT_EQ(imprinted.size(), 1);
    EXPECT_EQ(serverrules::rememberedCard(game, imprinted.first()), gemOnTable());
}

/// #3695 comment: a rewind past a resolved paid ability takes its payment back too, so the older mana can be undone.
TEST_F(UndoPaidSpellTest, RewindPastAResolvedPaidAbilityLeavesOlderManaUndoable)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *engine = put(p, "Test Engine");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    ASSERT_EQ(green(p), 1);
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    const int target = game->lastUndoEntry().id;
    ASSERT_EQ(activate(p, engine), Response::RespOk);
    ASSERT_EQ(green(p), 0);
    Server_Card *ability = nullptr;
    for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
        if (card != sprout) {
            ability = card;
        }
    }
    ASSERT_NE(ability, nullptr);
    const int life = counterOf(p, "life")->getCount();
    ASSERT_EQ(resolve(p, ability), Response::RespOk);
    ASSERT_EQ(counterOf(p, "life")->getCount(), life + 1);

    ASSERT_EQ(undo(p, target), Response::RespOk) << "the rewind";
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, sprout));
    EXPECT_EQ(green(p), 1);
    EXPECT_EQ(counterOf(p, "life")->getCount(), life);
    EXPECT_EQ(undoMana(p), Response::RespOk) << "the older tap";
    EXPECT_FALSE(grove->getTapped());
    EXPECT_EQ(green(p), 0);
}

/// Undoing a resolved paid ability keeps its payment usable (or takes it back), never stuck behind a missing token.
TEST_F(UndoPaidSpellTest, UndoOfAResolvedPaidAbilityLeavesItsPaymentUndoable)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *engine = put(p, "Test Engine");
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    ASSERT_EQ(activate(p, engine), Response::RespOk);
    ASSERT_EQ(green(p), 0);
    Server_Card *ability = nullptr;
    for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
        ability = card;
    }
    ASSERT_NE(ability, nullptr);
    const int life = counterOf(p, "life")->getCount();
    ASSERT_EQ(resolve(p, ability), Response::RespOk);
    ASSERT_EQ(counterOf(p, "life")->getCount(), life + 1);

    ASSERT_EQ(undo(p), Response::RespOk) << "the resolved ability";
    EXPECT_EQ(counterOf(p, "life")->getCount(), life);
    ASSERT_EQ(undoMana(p), Response::RespOk) << "the ability's payment";
    EXPECT_EQ(green(p), 1);
    EXPECT_TRUE(grove->getTapped());
    ASSERT_EQ(undoMana(p), Response::RespOk) << "the older tap is not blocked";
    EXPECT_FALSE(grove->getTapped());
    EXPECT_EQ(green(p), 0);
}

/// #3695 case 6 rider: the "can Undo mana?" check runs the rider's undo in check-only mode too.
TEST_F(UndoPaidSpellTest, CanUndoManaRunsTheRidersCheckOnly)
{
    startGame();
    Server_Player *p = active();
    Server_Card *miller = put(p, "Test Miller");
    ASSERT_EQ(tap(p, miller), Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);
    Server_Card *milled = zone(p, ZoneNames::GRAVE)->getCards().first();
    CardToMove move;
    move.set_card_id(milled->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::GRAVE), {&move}, zone(p, ZoneNames::EXILE), 0, 0), Response::RespOk);
    EXPECT_FALSE(p->canUndoManaSince(0)) << "the rider's check refuses, so Undo mana would too";
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::EXILE), {&move}, zone(p, ZoneNames::GRAVE), 0, 0), Response::RespOk);
    EXPECT_TRUE(p->canUndoManaSince(0));
}

/// Undoing a single unpaid cast keeps a newer stuck paid ability on the same stack without emitting UNDO_MANA_FAILED
/// naming that newer ability.
TEST_F(UndoPaidSpellTest, UndoOfACastDoesNotEmitManaFailedNoticeForKeptNewerPaidAbility)
{
    startGame();
    Server_Player *p = active();
    Server_Card *grove = put(p, "Test Grove");
    Server_Card *other = put(p, "Test Grove");
    Server_Card *engine = put(p, "Test Engine");
    Server_Card *sprout = put(p, "Test Sprout", ZoneNames::HAND);
    ASSERT_EQ(tap(p, grove), Response::RespOk);
    ASSERT_EQ(cast(p, sprout), Response::RespOk);
    ASSERT_EQ(activate(p, engine), Response::RespOk);
    Server_Card *ability = nullptr;
    for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
        if (card != sprout) {
            ability = card;
        }
    }
    ASSERT_NE(ability, nullptr);
    // Make Undo mana stuck so undoEntryWithPayments would otherwise report UNDO_MANA_FAILED for a kept paid ability.
    ASSERT_EQ(tap(p, other), Response::RespOk);
    bury(p, other);
    ASSERT_NE(undoMana(p), Response::RespOk);

    Response::ResponseCode response = Response::RespContextError;
    const auto notices = undoNotices(p, response);
    EXPECT_EQ(response, Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, sprout));
    EXPECT_TRUE(zone(p, ZoneNames::STACK)->getCards().contains(ability));
    EXPECT_EQ(countOf(notices, Event_GameLogNotice::UNDO_MANA_FAILED), 0);
}

/// #3695 case 6 rider: Undo mana is stuck over a milled card that has moved since; its check sees that from the
/// start, so the cast's undo goes on without the payment.
class RefusedUndoManaTest : public UndoPaidSpellTest
{
protected:
    Server_Player *p = nullptr;
    Server_Player *other = nullptr;
    Server_Card *grove = nullptr;
    Server_Card *sprout = nullptr;
    Server_Card *milled = nullptr;
    Server_Card *second = nullptr; ///< in the hand all along, to cast later
    Server_Card *third = nullptr;
    int castEntry = -1;

    void moveMilled(const char *from, const char *to)
    {
        CardToMove move;
        move.set_card_id(milled->getId());
        GameEventStorage ges;
        ASSERT_EQ(p->moveCard(ges, zone(p, from), {&move}, zone(p, to), 0, 0), Response::RespOk);
    }

    /// Casts and pays, then taps for mana that can't be taken back.
    void payAndBlock()
    {
        startGame();
        p = active();
        other = players[1 - game->getActivePlayer()];
        grove = put(p, "Test Grove");
        Server_Card *miller = put(p, "Test Miller");
        sprout = put(p, "Test Sprout", ZoneNames::HAND);
        second = put(p, "Test Growth", ZoneNames::HAND);
        third = put(p, "Test Growth", ZoneNames::HAND);
        ASSERT_EQ(cast(p, sprout), Response::RespOk);
        castEntry = game->lastUndoEntry().id;
        ASSERT_EQ(pay(p, sprout, {grove}), Response::RespOk);
        ASSERT_EQ(tap(p, miller), Response::RespOk);
        ASSERT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);
        milled = zone(p, ZoneNames::GRAVE)->getCards().first();
        moveMilled(ZoneNames::GRAVE, ZoneNames::EXILE);
    }

    /// The undo is refused and changes nothing, so no mana is given up.
    void expectUndoRefused()
    {
        const QStringList now = dump();
        EXPECT_NE(undo(p), Response::RespOk);
        expectSame(now);
    }

    void expectUndoGoesOn()
    {
        ASSERT_EQ(undo(p), Response::RespOk);
        EXPECT_TRUE(isIn(p, ZoneNames::HAND, sprout));
        EXPECT_TRUE(grove->getTapped()) << "its mana could not be returned";
    }
};

TEST_F(RefusedUndoManaTest, TheUndoOfTheCastGoesOnWithUndoManaStuck)
{
    ASSERT_NO_FATAL_FAILURE(payAndBlock());
    ASSERT_FALSE(p->canUndoManaSince(0)) << "the rider's check already knows Undo mana refuses";
    const QStringList now = dump();
    ASSERT_NE(undoMana(p), Response::RespOk);
    expectSame(now);
    expectUndoGoesOn();
}

/// The cast's undo goes on without the payment while Undo mana stays stuck.
TEST_F(RefusedUndoManaTest, ARewindOverTheCastGoesOnWithUndoManaStuck)
{
    ASSERT_NO_FATAL_FAILURE(payAndBlock());
    ASSERT_EQ(cast(p, second), Response::RespOk);
    ASSERT_NE(undoMana(p), Response::RespOk);
    undoentries::clearKeyframes(game); // so that it goes entry by entry
    ASSERT_EQ(undo(p, castEntry), Response::RespOk);
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, second));
    EXPECT_TRUE(isIn(p, ZoneNames::HAND, sprout));
    EXPECT_TRUE(grove->getTapped());
}

TEST_F(RefusedUndoManaTest, AnotherPlayersActionDoesNotUnstickUndoMana)
{
    ASSERT_NO_FATAL_FAILURE(payAndBlock());
    Server_Card *othersGrove = put(other, "Test Grove");
    ASSERT_NE(undoMana(p), Response::RespOk);
    ASSERT_EQ(tap(other, othersGrove), Response::RespOk);
    ASSERT_NE(undoMana(p), Response::RespOk);
    expectUndoGoesOn();
}

/// Outside any command, as a timer would change it: Undo mana works again and nothing is lost.
TEST_F(RefusedUndoManaTest, AChangeOutsideACommandEndsTheRefusal)
{
    ASSERT_NO_FATAL_FAILURE(payAndBlock());
    ASSERT_NE(undoMana(p), Response::RespOk);
    moveMilled(ZoneNames::EXILE, ZoneNames::GRAVE);
    expectUndoRefused();
    ASSERT_EQ(undoMana(p), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_FALSE(grove->getTapped());
}

TEST_F(RefusedUndoManaTest, AnUndoLeavesUndoManaStuck)
{
    ASSERT_NO_FATAL_FAILURE(payAndBlock());
    ASSERT_EQ(cast(p, second), Response::RespOk);
    ASSERT_NE(undoMana(p), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk) << "the unpaid second cast";
    ASSERT_TRUE(isIn(p, ZoneNames::HAND, second));
    const QStringList now = dump();
    ASSERT_NE(undoMana(p), Response::RespOk);
    expectSame(now);
    expectUndoGoesOn();
}

TEST_F(RefusedUndoManaTest, ARewindLeavesUndoManaStuck)
{
    ASSERT_NO_FATAL_FAILURE(payAndBlock());
    ASSERT_EQ(cast(p, second), Response::RespOk);
    const int target = game->lastUndoEntry().id;
    ASSERT_EQ(cast(p, third), Response::RespOk);
    ASSERT_NE(undoMana(p), Response::RespOk);
    ASSERT_EQ(undo(p, target), Response::RespOk);
    ASSERT_TRUE(isIn(p, ZoneNames::HAND, second));
    ASSERT_NE(undoMana(p), Response::RespOk);
    expectUndoGoesOn();
}

TEST_F(RefusedUndoManaTest, ARestoredSnapshotEndsTheRefusal)
{
    ASSERT_NO_FATAL_FAILURE(payAndBlock());
    moveMilled(ZoneNames::EXILE, ZoneNames::GRAVE);
    undoentries::KeptGame kept(game);
    moveMilled(ZoneNames::GRAVE, ZoneNames::EXILE);
    ASSERT_NE(undoMana(p), Response::RespOk);
    ASSERT_TRUE(kept.putBack());
    expectUndoRefused();
    EXPECT_EQ(undoMana(p), Response::RespOk);
}

/// The others see the refusal itself, and nothing of what the server keeps of it.
TEST_F(RefusedUndoManaTest, TheRefusalIsNotInWhatPlayersAreSent)
{
    ASSERT_NO_FATAL_FAILURE(payAndBlock());
    const auto sent = [this]() {
        QList<std::string> infos;
        for (Server_Player *player : players) {
            for (Server_Player *recipient : players) {
                ServerInfo_Player info;
                player->getInfo(&info, recipient, false, false);
                infos.append(info.SerializeAsString());
            }
        }
        return infos;
    };
    const QList<std::string> before = sent();
    ASSERT_NE(undoMana(p), Response::RespOk);
    EXPECT_EQ(sent(), before);
    expectUndoGoesOn();
}

} // namespace
