/** @file tgtzone_stack_test.cpp
 *  @brief Tests for ChangeZone with `Origin$ Stack` / `TgtZone$ Stack` (I-009): a spell leaves a stack without
 *         resolving or being countered, alone or mixed with a battlefield target, with undo. Reprieve and Sink into
 *         Stupor are the Forge scripts' own text; the rest are made-up cards.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>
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

const char *kScripts[][2] = {
    // The Forge scripts' own text (Sink into Stupor is its front face).
    {"reprieve", "Name:Test Instant Alpha\nManaCost:1 W\nTypes:Instant\n"
                 "A:SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Stack | Destination$ Hand "
                 "| SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Draw\n"},
    {"sink", "Name:Test Instant Bravo\nManaCost:1 U U\nTypes:Instant\n"
             "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand+OppCtrl,Card.inZoneStack+OppCtrl | TgtZone$ "
             "Stack,Battlefield | Origin$ Battlefield,Stack | Destination$ Hand\n"},
    // Made-up shapes for the other destinations.
    {"banish", "Name:Test Banish\nManaCost:U\nTypes:Instant\n"
               "A:SP$ ChangeZone | TargetType$ Spell | ValidTgts$ Card | TgtZone$ Stack | Origin$ Stack | Destination$ "
               "Exile | RememberChanged$ True\n"},
    {"tuck", "Name:Test Tuck\nManaCost:U\nTypes:Instant\n"
             "A:SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Stack | Destination$ Library | "
             "LibraryPosition$ -1\n"},
    {"topdeck", "Name:Test Topdeck\nManaCost:U\nTypes:Instant\n"
                "A:SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Stack | Destination$ "
                "Library | LibraryPosition$ 0\n"},
    {"second", "Name:Test Second\nManaCost:U\nTypes:Instant\n"
               "A:SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Stack | Destination$ Library "
               "| LibraryPosition$ 1\n"},
    // L6c: TgtZone$ outside ChangeZone, on the counter families and Counter (made-up cards).
    {"gravecounter",
     "Name:Test Grave Counter\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ PutCounter | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"exilecounter", "Name:Test Exile Counter\nManaCost:B\nTypes:Sorcery\n"
                     "A:SP$ PutCounter | ValidTgts$ Card | TgtZone$ Exile | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"bothcounter",
     "Name:Test Both Counter\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ PutCounter | ValidTgts$ Creature | TgtZone$ Battlefield,Graveyard | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"removegrave",
     "Name:Test Remove Counter\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ RemoveCounter | ValidTgts$ Creature | TgtZone$ Graveyard | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"addremove",
     "Name:Test Add Remove\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ AddOrRemoveCounter | ValidTgts$ Creature | TgtZone$ Graveyard | CounterType$ P1P1 | CounterNum$ 1\n"},
    // S1a1: TargetOnly with TgtZone$ Stack / Exile (made-up cards).
    {"pickspell",
     "Name:Test Pick Spell\nManaCost:U\nTypes:Instant\n"
     "A:SP$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack | RememberObjects$ Targeted | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"pickexile", "Name:Test Pick Exile\nManaCost:U\nTypes:Instant\n"
                  "A:SP$ TargetOnly | ValidTgts$ Card | TgtZone$ Exile | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 2\n"},
    {"flasher", "Name:Test Flasher\nManaCost:1 R\nTypes:Instant\nK:Flashback:1 R\nA:SP$ Draw | NumCards$ 1\n"},
    {"decay", "Name:Test Decay\nManaCost:B G\nTypes:Instant\nK:CantBeCountered\nA:SP$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"waste", "Name:Test Waste\nTypes:Land\n"},
    // Q7c: TgtZone$ on a copy effect (Shifting Woodland's shape, without its Delirium gate, and a Feldon-like token
    // copy). The target is a permanent card in a graveyard.
    {"shifting", "Name:Test Shifting\nManaCost:no cost\nTypes:Land\n"
                 "A:AB$ Clone | Cost$ 2 G G | TgtZone$ Graveyard | TgtPrompt$ Select target permanent card in your "
                 "graveyard | ValidTgts$ Permanent.YouOwn | Duration$ UntilEndOfTurn\n"},
    {"reanimator", "Name:Test Reanimator\nManaCost:2 R\nTypes:Artifact\n"
                   "A:AB$ CopyPermanent | Cost$ 2 R T | TgtZone$ Graveyard | ValidTgts$ Creature.YouOwn | AddTypes$ "
                   "Artifact | PumpKeywords$ Haste | AtEOT$ Sacrifice\n"},
    {"dread", "Name:Test Dread\nManaCost:4 B B\nTypes:Sorcery\n"
              "A:SP$ ChooseCard | ValidTgts$ Creature | TgtZone$ Graveyard | TargetMin$ 0 | TargetMax$ 2 | "
              "SubAbility$ DBReturn\n"
              "SVar:DBReturn:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Graveyard | Destination$ Battlefield\n"},
    // Builder's Bane (#2548), without its {X}{X} cost.
    {"bane", "Name:Test Bane\nManaCost:R\nTypes:Sorcery\n"
             "A:SP$ Destroy | ValidTgts$ Artifact | TargetMin$ 0 | TargetMax$ MaxTgt | RememberTargets$ True | "
             "SubAbility$ DBRepeat\n"
             "SVar:MaxTgt:Count$Valid Artifact\n"
             "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDmg | SubAbility$ DBCleanup | "
             "DamageMap$ True\n"
             "SVar:DBDmg:DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ Y\n"
             "SVar:Y:Count$ValidGraveyard Artifact.IsRemembered+RememberedPlayerCtrl\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Instant Alpha",  "Test Instant Bravo", "Test Banish",        "Test Tuck",          "Test Topdeck",
          "Test Second",         "Test Insight",       "Test Insight",       "Test Flasher",       "Test Decay",
          "Test Waste",          "Test Instant Bravo", "Test Grave Counter", "Test Exile Counter", "Test Both Counter",
          "Test Remove Counter", "Test Add Remove",    "Test Pick Spell",    "Test Pick Exile",    "Test Shifting",
          "Test Reanimator",     "Test Dread",         "Test Bane"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 60; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

QString refusalOf(const GameEventStorage &ges)
{
    const auto refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
    return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
}

/// The reason an undo was refused, from the notice it sent (empty when it was not refused).
QString undoRefusalOf(const GameEventStorage &ges)
{
    const auto refused = noticesOf(ges, Event_GameLogNotice::UNDO_RESOLVE_FAILED);
    return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
}

class TgtZoneStackTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static int count(Server_Player *player, const char *zoneName, const QString &cardName = {})
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += cardName.isEmpty() || card->getName() == cardName ? 1 : 0;
        }
        return n;
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                Server_Card *card = cards[i];
                if (card->getName() == name) {
                    // Leaving a hidden zone gives the card a new id, so find it by what's new.
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    // A hidden zone (the library) addresses cards by position.
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : card->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                    ADD_FAILURE() << name.toStdString() << " did not arrive";
                    return nullptr;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Moves the first card called @p name from @p from to @p to and returns it there (a cast from the graveyard
    /// when from is the graveyard and to the stack).
    static Server_Card *putFrom(Server_Player *player, const QString &name, const char *from, const char *to)
    {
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
        ADD_FAILURE() << "no " << name.toStdString() << " in " << from;
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Activates ability @p index of @p permanent (the costs are advisory: nothing is paid).
    static Response::ResponseCode
    activate(Server_Player *player, Server_Card *permanent, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(permanent->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    /// The ability token an activation just put on top of @p player's stack.
    static Server_Card *lastAbility(Server_Player *player)
    {
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    static Response::ResponseCode query(Server_Player *player, const Server_Card *card, Response_ValidTargets &out)
    {
        Command_QueryValidTargets cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = player->cmdQueryValidTargets(cmd, rc, ges);
        if (code == Response::RespOk) {
            const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
            EXPECT_NE(re, nullptr);
            if (re) {
                out = *re;
            }
        }
        return code;
    }

    static bool hasCard(const google::protobuf::RepeatedPtrField<Response_ValidTargets::CardRef> &refs,
                        const Server_Player *owner,
                        const Server_Card *card)
    {
        for (const auto &ref : refs) {
            if (ref.player_id() == owner->getPlayerId() && ref.card_id() == card->getId()) {
                return true;
            }
        }
        return false;
    }
};

TEST_F(TgtZoneStackTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *automated : {
             "SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Stack | Destination$ Hand | "
             "SubAbility$ DBDraw",
             "DB$ ChangeZone | ValidTgts$ Card.YouDontCtrl | TargetType$ Spell | TgtZone$ Stack | Origin$ Stack | "
             "Destination$ Hand",
             "DB$ ChangeZone | TargetType$ Spell | ValidTgts$ Card | TgtZone$ Stack | Origin$ Stack | Destination$ "
             "Exile | RememberChanged$ True",
             "SP$ ChangeZone | ValidTgts$ Permanent.nonLand+OppCtrl,Card.inZoneStack+OppCtrl | TgtZone$ "
             "Stack,Battlefield | Origin$ Battlefield,Stack | Destination$ Hand",
             "SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Stack | Destination$ Library | "
             "LibraryPosition$ -1",
         }) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(automated)), QStringList{}) << automated;
    }
    for (const char *manual : {
             // abilities, other destinations, library position N, unmatched zone lists and several targets stay manual
             "SP$ ChangeZone | TargetType$ Spell,Activated | ValidTgts$ Card | TgtZone$ Stack | Origin$ Stack | "
             "Destination$ Hand",
             "SP$ ChangeZone | TargetType$ Spell | ValidTgts$ Card | TgtZone$ Battlefield | Origin$ Battlefield | "
             "Destination$ Hand",
             "SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Stack | Destination$ Graveyard",
             "SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Stack | Destination$ Library | "
             "LibraryPosition$ 1",
             "SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Battlefield | Destination$ Hand",
             "SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Stack,Graveyard | Destination$ "
             "Hand",
             "SP$ ChangeZone | ValidTgts$ Card.inZoneStack | TgtZone$ Stack | Origin$ Stack | Destination$ Hand | "
             "TargetMax$ MaxTgts",
         }) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual;
    }
}

TEST_F(TgtZoneStackTest, ReprieveReturnsAnUncounterableSpellToItsOwnersHandThenDraws)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Decay", ZoneNames::STACK); // can't be countered; it still moves
    Server_Card *reprieve = put(players[0], "Test Instant Alpha", ZoneNames::STACK);
    const int handBefore = count(players[0], ZoneNames::HAND);
    const int victimSlot = game->globalStackIndexOf(1, victim->getId());
    ASSERT_EQ(arrow(players[0], reprieve, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], reprieve, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::STACK), 0);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Decay"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Instant Alpha"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1) << "the Draw link ran";
    const auto left = noticesOf(ges, Event_GameLogNotice::SPELL_LEFT_STACK);
    ASSERT_EQ(left.size(), 1);
    EXPECT_EQ(left.first().card_name(), "Test Decay");
    EXPECT_EQ(left.first().zone_name(), ZoneNames::HAND);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::SPELL_COUNTERED).isEmpty()) << "not a counter";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Decay"), 0);
    ASSERT_EQ(count(players[1], ZoneNames::STACK, "Test Decay"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Instant Alpha"), 1);
    const Server_Card *restored = zone(players[1], ZoneNames::STACK)->getCards().first();
    EXPECT_EQ(game->globalStackIndexOf(1, restored->getId()), victimSlot);
}

TEST_F(TgtZoneStackTest, ReprieveRefusesABattlefieldPermanent)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *reprieve = put(players[0], "Test Instant Alpha", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], reprieve, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], reprieve, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Instant Alpha"), 1);
}

TEST_F(TgtZoneStackTest, ExileRemembersAndUndoRestores)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *banish = put(players[0], "Test Banish", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], banish, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], banish, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Insight"), 1);
    ASSERT_EQ(noticesOf(ges, Event_GameLogNotice::SPELL_LEFT_STACK).size(), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::SPELL_LEFT_STACK).first().zone_name(), ZoneNames::EXILE);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Insight"), 1);
}

TEST_F(TgtZoneStackTest, ReprieveExilesAFlashbackSpellInsteadOfReturningIt)
{
    startGame();
    put(players[1], "Test Flasher", ZoneNames::GRAVE);
    Server_Card *victim = putFrom(players[1], "Test Flasher", ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(victim, nullptr);
    ASSERT_EQ(victim->getCastFromZone(), QString(ZoneNames::GRAVE));
    Server_Card *reprieve = put(players[0], "Test Instant Alpha", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], reprieve, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], reprieve, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Flasher"), 1) << "flashback exiles it instead";
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Flasher"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    Server_Card *back = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::STACK)->getCards()) {
        if (card->getName() == "Test Flasher") {
            back = card;
        }
    }
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->getCastFromZone(), QString(ZoneNames::GRAVE)) << "LKI: it was cast from the graveyard";
}

TEST_F(TgtZoneStackTest, ReprieveReturnsAnEscapedSpellToHand)
{
    // Cast from the graveyard without Flashback (Escape): nothing exiles it.
    startGame();
    put(players[1], "Test Insight", ZoneNames::GRAVE);
    Server_Card *victim = putFrom(players[1], "Test Insight", ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(victim, nullptr);
    ASSERT_EQ(victim->getCastFromZone(), QString(ZoneNames::GRAVE));
    Server_Card *reprieve = put(players[0], "Test Instant Alpha", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], reprieve, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], reprieve, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Insight"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Insight"), 0);
}

TEST_F(TgtZoneStackTest, BanishMovesAFaceDownSpellWithoutRevealingIt)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(victim, nullptr);
    victim->setFaceDown(true);
    Server_Card *banish = put(players[0], "Test Banish", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], banish, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], banish, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const QList<Server_Card *> exiled = zone(players[1], ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), 1);
    EXPECT_TRUE(exiled.first()->getFaceDown()) << "it moves without revealing its face";
    GameEventStorage undo;
    const Response::ResponseCode undone = undoResolve(players[0], undo);
    ASSERT_EQ(undone, Response::RespOk) << undoRefusalOf(undo).toStdString();
    Server_Card *back = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::STACK)->getCards()) {
        if (card->getName() == "Test Insight") {
            back = card;
        }
    }
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->getFaceDown());
}

TEST_F(TgtZoneStackTest, LibraryTopAndBottomAndUndo)
{
    startGame();
    for (const char *tucker : {"Test Tuck", "Test Topdeck"}) {
        const bool bottom = QString(tucker) == QLatin1String("Test Tuck");
        Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
        Server_Card *spell = put(players[0], tucker, ZoneNames::STACK);
        const int librarySize = count(players[1], ZoneNames::DECK);
        ASSERT_EQ(arrow(players[0], spell, victim), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_EQ(count(players[1], ZoneNames::DECK), librarySize + 1);
        const QList<Server_Card *> deck = zone(players[1], ZoneNames::DECK)->getCards();
        EXPECT_EQ(deck.at(bottom ? deck.size() - 1 : 0)->getName(), "Test Insight") << tucker;
        GameEventStorage undo;
        ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << tucker;
        EXPECT_EQ(count(players[1], ZoneNames::DECK), librarySize);
        ASSERT_EQ(count(players[1], ZoneNames::STACK, "Test Insight"), 1) << tucker;
        // clear the stack for the next round
        CardToMove move;
        move.set_card_id(zone(players[1], ZoneNames::STACK)->getCards().first()->getId());
        GameEventStorage clear;
        players[1]->moveCard(clear, zone(players[1], ZoneNames::STACK), {&move}, zone(players[1], ZoneNames::GRAVE), 0,
                             0);
        move.set_card_id(zone(players[0], ZoneNames::STACK)->getCards().first()->getId());
        players[0]->moveCard(clear, zone(players[0], ZoneNames::STACK), {&move}, zone(players[0], ZoneNames::GRAVE), 0,
                             0);
    }
}

TEST_F(TgtZoneStackTest, LibraryPositionNStaysManual)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *spell = put(players[0], "Test Second", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, victim), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Insight"), 1);
}

TEST_F(TgtZoneStackTest, SinkIntoStuporListsOpponentSpellsAndNonlandPermanentsOnly)
{
    startGame();
    Server_Card *oppSpell = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *ownSpell = put(players[0], "Test Decay", ZoneNames::STACK);
    Server_Card *oppBear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oppLand = put(players[1], "Test Waste", ZoneNames::TABLE);
    Server_Card *ownBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *sink = put(players[0], "Test Instant Bravo", ZoneNames::STACK);
    Response_ValidTargets all;
    ASSERT_EQ(query(players[0], sink, all), Response::RespOk);
    EXPECT_EQ(all.status(), Response_ValidTargets::OK);
    EXPECT_TRUE(hasCard(all.legal_cards(), players[1], oppSpell));
    EXPECT_TRUE(hasCard(all.legal_cards(), players[1], oppBear));
    EXPECT_FALSE(hasCard(all.legal_cards(), players[1], oppLand)) << "a land";
    EXPECT_FALSE(hasCard(all.legal_cards(), players[0], ownSpell)) << "my own spell";
    EXPECT_FALSE(hasCard(all.legal_cards(), players[0], ownBear)) << "my own permanent";
    EXPECT_FALSE(hasCard(all.legal_cards(), players[0], sink)) << "not itself";
    for (const auto &ref : all.legal_cards()) {
        if (ref.card_id() == oppSpell->getId() && ref.player_id() == players[1]->getPlayerId()) {
            EXPECT_EQ(ref.zone(), "stack");
        }
    }
    // the spell target goes to the hand, then the permanent target does the same
    ASSERT_EQ(arrow(players[0], sink, oppSpell), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sink, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Insight"), 1);
    Server_Card *sink2 = put(players[0], "Test Instant Bravo", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], sink2, oppBear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], sink2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
}

TEST_F(TgtZoneStackTest, SinkIntoStuporRefusesALandAndAnOwnSpell)
{
    startGame();
    Server_Card *oppLand = put(players[1], "Test Waste", ZoneNames::TABLE);
    Server_Card *ownSpell = put(players[0], "Test Decay", ZoneNames::STACK);
    Server_Card *sink = put(players[0], "Test Instant Bravo", ZoneNames::STACK);
    for (Server_Card *target : {oppLand, ownSpell}) {
        ASSERT_EQ(arrow(players[0], sink, target), Response::RespOk);
        GameEventStorage ges;
        resolve(players[0], sink, ges);
        EXPECT_FALSE(refusalOf(ges).isEmpty()) << target->getName().toStdString();
        EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Instant Bravo"), 1);
        EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Decay"), 1);
    }
}

TEST_F(TgtZoneStackTest, NothingResolvesWhenTheGameDoesNotAutomate)
{
    startGame(false);
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *reprieve = put(players[0], "Test Instant Alpha", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], reprieve, victim), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], reprieve, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Insight"), 1);
    // by hand it still works: drag the spell from the stack to its owner's hand
    CardToMove move;
    move.set_card_id(victim->getId());
    GameEventStorage manual;
    EXPECT_EQ(players[1]->moveCard(manual, zone(players[1], ZoneNames::STACK), {&move},
                                   zone(players[1], ZoneNames::HAND), 0, 0),
              Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Insight"), 1);
}
// ---- L6c: TgtZone$ outside ChangeZone ----

TEST_F(TgtZoneStackTest, SharedReaderParsesTheZoneList)
{
    using rules::ScriptAbility;
    using rules::TargetZones;
    const TargetZones both = TargetZones::parse(
        ScriptAbility::parse("SP$ PutCounter | ValidTgts$ Creature | TgtZone$ Battlefield, Graveyard"));
    EXPECT_TRUE(both.written);
    EXPECT_EQ(both.zones, (QStringList{"Battlefield", "Graveyard"}));
    EXPECT_TRUE(both.unsupported.isEmpty());
    // No ValidTgts$: the parameter names no target.
    EXPECT_FALSE(
        TargetZones::parse(ScriptAbility::parse("DB$ PutCounter | Defined$ Remembered | TgtZone$ Exile")).written);
    EXPECT_EQ(TargetZones::parse(ScriptAbility::parse("SP$ PutCounter | ValidTgts$ Card | TgtZone$ Hand")).unsupported,
              QStringList{"Hand"});
}

TEST_F(TgtZoneStackTest, CounterFamiliesSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *automated : {
             "SP$ PutCounter | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | CounterType$ P1P1 | CounterNum$ 2",
             "SP$ PutCounter | ValidTgts$ Card | TgtZone$ Exile | CounterType$ P1P1",
             "SP$ PutCounter | ValidTgts$ Creature | TgtZone$ Battlefield,Graveyard | CounterType$ P1P1",
             "SP$ RemoveCounter | ValidTgts$ Creature | TgtZone$ Graveyard | CounterType$ P1P1 | CounterNum$ 1",
             "SP$ AddOrRemoveCounter | ValidTgts$ Creature | TgtZone$ Graveyard | CounterType$ P1P1 | CounterNum$ 1",
             // TgtZone$ with no ValidTgts$ names no target
             "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | TgtZone$ Exile",
             "SP$ Counter | TargetType$ Spell | TgtZone$ Stack | ValidTgts$ Card",
         }) {
        const QStringList reasons = checkAbilityLink(ScriptAbility::parse(automated));
        EXPECT_FALSE(reasons.join(',').contains("TgtZone")) << automated << " -> " << reasons.join(',').toStdString();
    }
    for (const char *manual : {
             "SP$ PutCounter | ValidTgts$ Creature | TgtZone$ Hand | CounterType$ P1P1",
             "SP$ PutCounter | ValidTgts$ Card | TgtZone$ Stack | CounterType$ P1P1",
             "SP$ RemoveCounter | ValidTgts$ Creature | TgtZone$ Library | CounterType$ P1P1",
             "SP$ Counter | ValidTgts$ Card | TgtZone$ Graveyard | TargetType$ Spell",
             "SP$ Counter | ValidTgts$ Card | TgtZone$ Stack",
         }) {
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(manual)).join(',').contains("TgtZone")) << manual;
    }
}

TEST_F(TgtZoneStackTest, PutCounterOnAGraveyardCardAndUndo)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Grave Counter", ZoneNames::STACK);
    Response_ValidTargets listed;
    ASSERT_EQ(query(players[0], spell, listed), Response::RespOk);
    EXPECT_TRUE(hasCard(listed.legal_cards(), players[0], dead));
    ASSERT_EQ(arrow(players[0], spell, dead), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const int id = dead->counterIdForType(QStringLiteral("P1P1"));
    ASSERT_GE(id, 0);
    EXPECT_EQ(dead->getCounter(id), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(dead->getCounter(id), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Grave Counter"), 1);
}

TEST_F(TgtZoneStackTest, PutCounterGraveyardLinkDoesNotListBattlefield)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Grave Counter", ZoneNames::STACK);
    Response_ValidTargets listed;
    ASSERT_EQ(query(players[0], spell, listed), Response::RespOk);
    EXPECT_TRUE(hasCard(listed.legal_cards(), players[0], dead));
    EXPECT_FALSE(hasCard(listed.legal_cards(), players[0], bear)) << "a graveyard link picks in graveyards only";
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(bear->getCounters().size(), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Grave Counter"), 1);
}

TEST_F(TgtZoneStackTest, PutCounterOnAnExiledCard)
{
    startGame();
    Server_Card *exiled = put(players[1], "Test Insight", ZoneNames::EXILE);
    Server_Card *spell = put(players[0], "Test Exile Counter", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, exiled), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const int id = exiled->counterIdForType(QStringLiteral("P1P1"));
    ASSERT_GE(id, 0);
    EXPECT_EQ(exiled->getCounter(id), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(exiled->getCounter(id), 0);
}

TEST_F(TgtZoneStackTest, PutCounterOnBattlefieldOrGraveyardTakesBoth)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Both Counter", ZoneNames::STACK);
    Response_ValidTargets listed;
    ASSERT_EQ(query(players[0], spell, listed), Response::RespOk);
    EXPECT_TRUE(hasCard(listed.legal_cards(), players[0], bear));
    EXPECT_TRUE(hasCard(listed.legal_cards(), players[0], dead));
}

TEST_F(TgtZoneStackTest, RemoveCounterFromAGraveyardCardAndUndo)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    const int id = dead->counterIdForType(QStringLiteral("P1P1"));
    ASSERT_GE(id, 0);
    ASSERT_TRUE(dead->setCounter(id, 3));
    Server_Card *spell = put(players[0], "Test Remove Counter", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, dead), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(dead->getCounter(id), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(dead->getCounter(id), 3);
}

TEST_F(TgtZoneStackTest, AddOrRemoveCounterOnAGraveyardCard)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Response_ValidTargets listed;
    Server_Card *spell = put(players[0], "Test Add Remove", ZoneNames::STACK);
    ASSERT_EQ(query(players[0], spell, listed), Response::RespOk);
    EXPECT_TRUE(hasCard(listed.legal_cards(), players[0], dead));
}

// ---- S1a1: TargetOnly with TgtZone$ Stack / Exile ----

TEST_F(TgtZoneStackTest, TargetOnlyPicksAnotherSpellOnTheStack)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pick Spell", ZoneNames::STACK);
    Response_ValidTargets listed;
    ASSERT_EQ(query(players[0], spell, listed), Response::RespOk);
    EXPECT_TRUE(hasCard(listed.legal_cards(), players[1], victim));
    EXPECT_FALSE(hasCard(listed.legal_cards(), players[0], spell)) << "a spell never targets itself";
    EXPECT_FALSE(hasCard(listed.legal_cards(), players[0], bear)) << "a Stack link does not take the battlefield";
    const int handBefore = count(players[0], ZoneNames::HAND);
    ASSERT_EQ(arrow(players[0], spell, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1) << "the next link ran";
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Insight"), 1) << "TargetOnly moves nothing";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Pick Spell"), 1);
}

TEST_F(TgtZoneStackTest, TargetOnlyStackTargetThatLeftIsIllegal)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *spell = put(players[0], "Test Pick Spell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, victim), Response::RespOk);
    // CR 608.2b: the target spell leaves the stack before this one resolves.
    CardToMove move;
    move.set_card_id(victim->getId());
    GameEventStorage manual;
    ASSERT_EQ(players[1]->moveCard(manual, zone(players[1], ZoneNames::STACK), {&move},
                                   zone(players[1], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    const int handBefore = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    // The only target is illegal, so the spell fizzles: none of its links run and it goes to the graveyard.
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Pick Spell"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Pick Spell"), 1);
}

TEST_F(TgtZoneStackTest, TargetOnlyExileTargetIsListedAndChosen)
{
    startGame();
    Server_Card *exiled = put(players[1], "Test Insight", ZoneNames::EXILE);
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *spell = put(players[0], "Test Pick Exile", ZoneNames::STACK);
    Response_ValidTargets listed;
    ASSERT_EQ(query(players[0], spell, listed), Response::RespOk);
    EXPECT_TRUE(hasCard(listed.legal_cards(), players[1], exiled));
    EXPECT_FALSE(hasCard(listed.legal_cards(), players[1], victim)) << "an Exile link does not take the stack";
    ASSERT_EQ(arrow(players[0], spell, exiled), Response::RespOk);
    const int handBefore = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Insight"), 1);
}

// ---- Q7c: TgtZone$ on copy effects (Shifting Woodland) ----

TEST_F(TgtZoneStackTest, CloneAndCopyPermanentTgtZoneSupport)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // Shifting Woodland's own line: a permanent card in a graveyard is the copy's source.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "AB$ Clone | Cost$ 2 G G | TgtZone$ Graveyard | TgtPrompt$ Select target permanent card in your "
                  "graveyard | ValidTgts$ Permanent.YouOwn | Duration$ UntilEndOfTurn")),
              QStringList{});
    // Feldon of the Third Path: a token copy of a creature card in a graveyard.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "AB$ CopyPermanent | Cost$ 2 R T | TgtZone$ Graveyard | ValidTgts$ Creature.YouOwn | AddTypes$ "
                  "Artifact | PumpKeywords$ Haste | AtEOT$ Sacrifice")),
              QStringList{});
    // A stack target is a spell, not a permanent to copy; an unknown zone stays manual.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("AB$ Clone | TgtZone$ Stack | ValidTgts$ Card")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("AB$ Clone | TgtZone$ Hand | ValidTgts$ Creature")).isEmpty());
}

TEST_F(TgtZoneStackTest, CloneTgtZoneGraveyardCopiesACardInAGraveyardAndUndoes)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *live = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *shifting = put(players[0], "Test Shifting", ZoneNames::TABLE);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], shifting, 0, act), Response::RespOk) << refusalOf(act).toStdString();
    Server_Card *ability = lastAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    Response_ValidTargets listed;
    ASSERT_EQ(query(players[0], ability, listed), Response::RespOk);
    EXPECT_TRUE(hasCard(listed.legal_cards(), players[0], dead)) << "the graveyard card is a legal target";
    EXPECT_FALSE(hasCard(listed.legal_cards(), players[0], live)) << "a Graveyard link does not take the battlefield";
    ASSERT_EQ(arrow(players[0], ability, dead), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(shifting->getCopyOf(), "Test Bear");
    EXPECT_TRUE(shifting->getAnnotation().contains("Copy of: Test Bear"));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(shifting->getCopyOf().isEmpty());
}

TEST(TgtZoneStackTargetsTest, AGraveyardLinkDoesNotListABattlefieldCard)
{
    // The support side alone: the shared reader knows the zone list, and a Stack target is refused for a copy.
    using rules::ScriptAbility;
    using rules::TargetZones;
    const TargetZones read =
        TargetZones::parse(ScriptAbility::parse("AB$ Clone | TgtZone$ Graveyard | ValidTgts$ Permanent.YouOwn"));
    EXPECT_TRUE(read.written);
    EXPECT_EQ(read.zones, QStringList{"Graveyard"});
    EXPECT_TRUE(read.has("Graveyard"));
    EXPECT_FALSE(read.has("Battlefield"));
}

TEST_F(TgtZoneStackTest, CopyPermanentTgtZoneGraveyardMakesATokenCopyAndUndoes)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *reanimator = put(players[0], "Test Reanimator", ZoneNames::TABLE);
    const int tableBefore = count(players[0], ZoneNames::TABLE);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], reanimator, 0, act), Response::RespOk) << refusalOf(act).toStdString();
    Server_Card *ability = lastAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(players[0], ability, dead), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE), tableBefore + 1);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card != reanimator) {
            token = card;
        }
    }
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getCopyOf(), "Test Bear");
    EXPECT_EQ(token->getName(), "Test Bear");
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), tableBefore);
}

} // namespace

TEST_F(TgtZoneStackTest, ChooseCardTakesEachGraveyardTargetAndUndoes)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE); // never targeted: it stays
    Server_Card *dread = put(players[0], "Test Dread", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], dread, mine), Response::RespOk);
    ASSERT_EQ(arrow(players[0], dread, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], dread, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear") + count(players[1], ZoneNames::TABLE, "Test Bear"), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 2);
}

TEST_F(TgtZoneStackTest, EachPlayerIsDamagedForTheirOwnDestroyedArtifacts)
{
    startGame();
    const auto life = [](Server_Player *player) {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String("life")) {
                return counter->getCount();
            }
        }
        return -1;
    };
    Server_Card *theirs = put(players[1], "Test Reanimator", ZoneNames::TABLE);
    Server_Card *bane = put(players[0], "Test Bane", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bane, theirs), Response::RespOk);
    const int mineBefore = life(players[0]);
    const int theirsBefore = life(players[1]);
    ASSERT_GT(theirsBefore, 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bane, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Reanimator"), 1);
    EXPECT_EQ(life(players[0]), mineBefore) << "none of mine was destroyed";
    EXPECT_EQ(life(players[1]), theirsBefore - 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[1]), theirsBefore);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Reanimator"), 1);
}

TEST_F(TgtZoneStackTest, OtherApisKeepTheirOwnAnswers)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // Already worked before L6c: a Flashback grant on a graveyard card, Counter on a spell and Assimilate.
    for (const char *works : {
             "SP$ Pump | ValidTgts$ Instant.YouCtrl | TgtZone$ Graveyard | PumpZone$ Graveyard | KW$ Flashback",
             "SP$ Counter | TargetType$ Spell | TgtZone$ Stack | ValidTgts$ Card | UnlessCost$ 2",
             "SP$ Assimilate | TgtZone$ Graveyard | ValidTgts$ Creature.OppOwn",
         }) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(works)), QStringList{}) << works;
    }
    // #2552: a ChooseCard takes its graveyard targets as the choice, however many were drawn.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChooseCard | ValidTgts$ Creature | TgtZone$ Graveyard | "
                                                    "TargetMin$ 0 | TargetMax$ 2")),
              QStringList{});
    // Still manual: a granted Eternalize (Embalm and Encore are read since #3758), a MakeCard that copies a target's
    // name, a ChooseCard from a zone its handler does not read, and a TgtZone the shared reader does not know.
    for (const char *manual : {
             "AB$ Pump | Cost$ T | TgtZone$ Graveyard | ValidTgts$ Creature.YouOwn | PumpZone$ Graveyard | "
             "KW$ Eternalize:CardManaCost",
             "DB$ MakeCard | Conjure$ True | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | DefinedName$ Targeted "
             "| Zone$ Graveyard",
             "SP$ ChooseCard | ValidTgts$ Creature | TgtZone$ Hand | TargetMin$ 0 | TargetMax$ 2",
             "SP$ PutCounter | ValidTgts$ Creature | TgtZone$ Hand | CounterType$ P1P1 | CounterNum$ 1",
         }) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual;
    }
}
