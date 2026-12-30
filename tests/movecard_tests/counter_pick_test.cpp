/** @file counter_pick_test.cpp
 *  @brief Tests for RemoveCounter (CounterType$ Any) and MoveCounter (CNT-S5): the support check, the counter-kind
 *         pick prompt, removing what is there when fewer counters are present, stale answers and undo. Scripts are
 *         made-up cards, apart from Lavabrink Floodgates' and Thrull Parasite's real ones.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <QProcessEnvironment>

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


// The global `RNG_Abstract *rng` is defined once in movecard_rng.cpp (movecard_rng_obj), not here.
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
    {"strip", "Name:Test Strip\nManaCost:U\nTypes:Sorcery\n"
              "A:SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 2\n"},
    {"stripone", "Name:Test Strip One\nManaCost:U\nTypes:Sorcery\n"
                 "A:SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 1\n"},
    {"eachtoggle", "Name:Test Each Toggle\nManaCost:1\nTypes:Sorcery\n"
                   "A:SP$ AddOrRemoveCounter | ValidTgts$ Creature | EachExistingCounter$ True | CounterNum$ 1\n"},
    {"mover",
     "Name:Test Mover\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
     "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature.Other | CounterType$ Any | CounterNum$ 1\n"
     "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature.Other | CounterType$ OIL | CounterNum$ 1\n"},
    {"keeper", "Name:Test Keeper\nManaCost:1 U\nTypes:Creature Nymph\nPT:1/3\n"
               "A:AB$ MoveCounter | Cost$ T | Defined$ Self | ValidTgts$ Permanent.YouCtrl+Other | CounterNum$ 1 | "
               "CounterType$ EachNotOn\n"
               "A:AB$ MoveCounter | Cost$ U T | Source$ Self | ValidTgts$ Permanent.YouCtrl+Other | RememberPut$ True "
               "| CounterNum$ Any | CounterType$ Any | NonZero$ True | SubAbility$ DBDraw\n"
               "A:AB$ MoveCounter | Cost$ T | Defined$ Self | ValidTgts$ Permanent.YouCtrl+Other | CounterNum$ All | "
               "CounterType$ EachNotOn\n"
               "SVar:DBDraw:DB$ Draw | ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
               "SVar:X:Remembered$Amount\n"},
    {"shifter",
     "Name:Test Shifter\nManaCost:1 G\nTypes:Creature Cat\nPT:2/2\n"
     "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature.Other | CounterType$ P1P1 | CounterNum$ Any\n"},
    {"toggle", "Name:Test Toggle\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ AddOrRemoveCounter | ValidTgts$ Creature | CounterType$ OIL | CounterNum$ 1\n"},
    {"toggletrig", "Name:Test Toggle Trig\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Opponent | TriggerZones$ Battlefield | "
                   "Execute$ TrigToggle\n"
                   "SVar:TrigToggle:DB$ AddOrRemoveCounter | Defined$ Self | DefinedPlayer$ TriggeredPlayer | "
                   "CounterType$ OIL | CounterNum$ 1 | Optional$ True | SubAbility$ DBMark\n"
                   "SVar:DBMark:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"toggleplus", "Name:Test Toggle Plus\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ AddOrRemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"toggletwo", "Name:Test Toggle Two\nManaCost:1 U\nTypes:Sorcery\n"
                  "A:SP$ AddOrRemoveCounter | ValidTgts$ Creature | CounterType$ OIL | CounterNum$ 2\n"},
    {"togglepick", "Name:Test Toggle Pick\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ AddOrRemoveCounter | ValidTgts$ Creature | CounterNum$ 1\n"},
    {"doubler", "Name:Test Counter Doubler\nManaCost:2 G\nTypes:Enchantment\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
                "ValidCounterType$ P1P1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Lavabrink Floodgates' Forge script, verbatim apart from the AI/deck hints.
    {"floodgates",
     "Name:Lavabrink Floodgates\nManaCost:3 R\nTypes:Artifact\n"
     "A:AB$ Mana | Cost$ T | Produced$ R R | SpellDescription$ Add {R}{R}.\n"
     "T:Mode$ Phase | Phase$ Upkeep | TriggerZones$ Battlefield | Execute$ TrigDoom | TriggerDescription$ At the "
     "beginning of each player's upkeep, that player may put a doom counter on CARDNAME or remove a doom counter from "
     "it. Then if it has three or more doom counters on it, sacrifice CARDNAME. When you do, it deals 6 damage to each "
     "creature.\n"
     "SVar:TrigDoom:DB$ AddOrRemoveCounter | Defined$ Self | DefinedPlayer$ TriggeredPlayer | CounterType$ DOOM | "
     "CounterNum$ 1 | Optional$ True | SubAbility$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | ConditionPresent$ Card.Self+counters_GE3_DOOM | RememberSacrificed$ "
     "True | SubAbility$ DBTrigger\n"
     "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ TrigDamage | RememberObjects$ RememberedCard | ConditionDefined$ "
     "Remembered | ConditionPresent$ Card | SubAbility$ DBCleanup | TriggerDescription$ When you do, it deals 6 damage "
     "to each creature.\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:TrigDamage:DB$ DamageAll | ValidCards$ Creature | NumDmg$ 6\n"},
};

/// Real Forge script (FORGE_CARDSFOLDER); the tests that need it skip when it is unset.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Strip", "Test Strip", "Test Strip One", "Test Mover", "Test Keeper", "Test Shifter", "Test Toggle",
          "Test Toggle", "Test Toggle Trig", "Test Toggle Plus", "Test Toggle Two", "Test Toggle Pick",
          "Test Toggle Pick", "Test Each Toggle", "Test Counter Doubler", "Lavabrink Floodgates"}) {
        deck.addCard(name, "main");
    }
    if (!realScript("t/thrull_parasite.txt").isEmpty()) {
        deck.addCard("Thrull Parasite", "main");
    }
    for (int i = 0; i < 40; ++i) {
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

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class CounterPickTest : public ::testing::Test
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
        if (const QString text = realScript("t/thrull_parasite.txt"); !text.isEmpty()) {
            server.library.addScript("t/thrull_parasite.txt", text);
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
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    Server_Card *offerToggleTrigger();

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
        return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
    }

    /// Activates ability @p index of @p card; the ability token is the new top of the caster's stack.
    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode answerAmounts(Server_Player *player,
                                                unsigned promptId,
                                                std::initializer_list<int> amounts,
                                                GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int amount : amounts) {
            cmd.add_amount(amount);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};


TEST_F(CounterPickTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 2")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ RemoveCounter | Defined$ Self | CounterType$ Any | CounterNum$ 1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | Defined$ Self | ValidTgts$ Creature | CounterType$ Any")),
              QStringList{});
    // A fixed-kind RemoveCounter is still the built-in one.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1")),
              QStringList{});
    // MoveCounter: EachNotOn, CounterNum$ Any, NonZero, and RememberPut are supported.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ Any")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ MoveCounter | Cost$ T | Defined$ Self | ValidTgts$ Permanent.YouCtrl+Other | CounterNum$ 1 | CounterType$ EachNotOn")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ MoveCounter | Cost$ U T | Source$ Self | ValidTgts$ Permanent.YouCtrl+Other | RememberPut$ True | CounterNum$ Any | CounterType$ Any | NonZero$ True")),
              QStringList{});
    // Full face support check for the two-ability keeper (including ConditionCheckSVar$ X + Remembered$Amount).
    const auto keeperScript = server.library.find(QStringLiteral("Test Keeper")).script;
    ASSERT_NE(keeperScript, nullptr);
    const rules::FaceSupport keeperSupport = rules::checkSupport(keeperScript->faces.first());
    EXPECT_FALSE(keeperSupport.vetoed);
    for (const rules::AbilitySupport &ab : keeperSupport.abilities) {
        EXPECT_TRUE(ab.supported) << ab.source.toStdString() << ": " << ab.reasons.join(", ").toStdString();
    }
    // What stays manual, and why.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ All"))
                    .contains(QStringLiteral("counter:MoveCounter.type")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ EachNotOn | CounterNum$ Any"))
                    .contains(QStringLiteral("counter:MoveCounter.type")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | NonZero$ True"))
                    .contains(QStringLiteral("param:MoveCounter.NonZero")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | ValidTgts$ Creature | CounterType$ P1P1"))
                    .contains(QStringLiteral("targets:MoveCounter")));
    // Source$ ParentTarget with a target of its own is automated (move_counter_forms_test); without one it is not.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature | CounterType$ P1P1")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | Source$ ParentTarget | CounterType$ P1P1"))
                    .contains(QStringLiteral("defined:MoveCounter.Source.ParentTarget")));
    // UpTo$ True with a fixed number is automated now (counter_remove_up_to_test); a computed one stays manual.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse(
                             "SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ X | UpTo$ True"))
            .contains(QStringLiteral("param:RemoveCounter.UpTo")));
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("MoveCounter")), nullptr);
    EXPECT_FALSE(EffectHandlerRegistry::instance().find(QStringLiteral("RemoveCounter"))->handles(
        ScriptAbility::parse("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ P1P1")));
}

TEST_F(CounterPickTest, AddOrRemoveSupportAndHandler)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ OIL | CounterNum$ 1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ Any | CounterNum$ 1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterNum$ 1")),
              QStringList{});
    // automated by #1898: Defined$ names the one permanent (Self is the effect's own); an unread form stays manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ AddOrRemoveCounter | Defined$ Self | CounterType$ OIL | CounterNum$ 2")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ AddOrRemoveCounter | Defined$ Convoked | CounterType$ OIL | CounterNum$ 2"))
                     .isEmpty());
    EXPECT_TRUE(checkAbilityLink(
                    ScriptAbility::parse(
                        "DB$ AddOrRemoveCounter | ValidTgts$ Permanent | EachExistingCounter$ True | CounterNum$ 1"))
                    .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ AddOrRemoveCounter | ValidTgts$ Permanent | "
                                                       "EachExistingCounter$ True | CounterType$ OIL | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse(
                         "DB$ AddOrRemoveCounter | ValidTgts$ Permanent | EachExistingCounter$ False | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ AddOrRemoveCounter | ValidTgts$ Permanent | "
                                                       "RemoveConditionSVar$ X | CounterType$ OIL | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ AddOrRemoveCounter | CounterType$ OIL | CounterNum$ 1")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ All | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ EachNotOn | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ P1P1,M1M1 | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ ExistingCounter | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ ChosenFromList | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ EachFromSource | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ ENERGY | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | TargetMax$ 2 | CounterType$ OIL | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Player | CounterType$ OIL | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ OIL | CounterNum$ All"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddOrRemoveCounter | ValidTgts$ Permanent | CounterType$ OIL | CounterNum$ Any"))
                     .isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("AddOrRemoveCounter")), nullptr);
}

TEST_F(CounterPickTest, AddOrRemoveFixedKindAsksAddOrRemoveAndRemoveUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "oil", 2);
    Server_Card *spell = put(players[0], "Test Toggle", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(countOf(bear, "oil"), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(countOf(bear, "oil"), 3); // put one on
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "oil"), 2);

    // Resolve again and choose Remove ({1}), then undo back to 2.
    Server_Card *bear2 = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear2, "oil", 1);
    Server_Card *spell2 = put(players[0], "Test Toggle", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell2, bear2), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    const Event_PromptRequest ask2 = requestOf(ges2);
    ASSERT_EQ(ask2.prompt().options_size(), 2);
    GameEventStorage done2;
    ASSERT_EQ(answer(players[0], ask2.prompt().prompt_id(), {1}, done2), Response::RespOk);
    EXPECT_EQ(countOf(bear2, "oil"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear2, "oil"), 1);
}

TEST_F(CounterPickTest, AddOrRemoveEachExistingCounterAsksOncePerKindAndUndoesAsOne)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "oil", 2);
    setCounter(players[1], bear, "p1p1", 1);
    Server_Card *spell = put(players[0], "Test Each Toggle", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_EQ(first.prompt().options_size(), 2);
    GameEventStorage mid;
    ASSERT_EQ(answer(players[0], first.prompt().prompt_id(), {0}, mid), Response::RespOk); // first kind: put on
    const Event_PromptRequest second = requestOf(mid);
    ASSERT_EQ(second.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], second.prompt().prompt_id(), {1}, done), Response::RespOk); // second kind: remove
    EXPECT_EQ(countOf(bear, "oil") + countOf(bear, "p1p1"), 3); // one kind gained, the other lost one
    EXPECT_NE(countOf(bear, "oil"), 2);
    EXPECT_NE(countOf(bear, "p1p1"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "oil"), 2);
    EXPECT_EQ(countOf(bear, "p1p1"), 1);
}

/// Player 0's Test Toggle Trig with two oil counters, its upkeep trigger (for player 1's upkeep) on player 0's stack.
Server_Card *CounterPickTest::offerToggleTrigger()
{
    Server_Card *gate = put(players[0], "Test Toggle Trig", ZoneNames::TABLE);
    setCounter(players[0], gate, "oil", 2);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    EXPECT_EQ(stack.size(), 1);
    return stack.isEmpty() ? nullptr : stack.first();
}

TEST_F(CounterPickTest, OptionalAddOrRemoveConfirmGoesToTheDefinedTriggeredPlayer)
{
    startGame();
    Server_Card *trigger = offerToggleTrigger();
    ASSERT_NE(trigger, nullptr);
    Server_Card *gate = zone(players[0], ZoneNames::TABLE)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    // The question names the counter and the card, not the bare API word.
    EXPECT_EQ(ask.prompt().text(), "Do you want to put an oil counter on Test Toggle Trig or remove one from it?");
    // The triggered player's "may" is theirs to answer, not the controller's.
    GameEventStorage wrong;
    EXPECT_NE(answer(players[0], ask.prompt().prompt_id(), {0}, wrong), Response::RespOk);
    EXPECT_EQ(countOf(gate, "oil"), 2);
    GameEventStorage right;
    ASSERT_EQ(answer(players[1], ask.prompt().prompt_id(), {0}, right), Response::RespOk);
    // The add-or-remove question goes to the same player; only their answer changes the counters.
    const Event_PromptRequest modeAsk = requestOf(right);
    ASSERT_EQ(modeAsk.prompt().options_size(), 2);
    GameEventStorage wrongMode;
    EXPECT_NE(answer(players[0], modeAsk.prompt().prompt_id(), {1}, wrongMode), Response::RespOk);
    EXPECT_EQ(countOf(gate, "oil"), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], modeAsk.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(countOf(gate, "oil"), 1);
    EXPECT_EQ(countOf(gate, "+1/+1"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(gate, "oil"), 2);
    EXPECT_EQ(countOf(gate, "+1/+1"), 0);
}

TEST_F(CounterPickTest, OptionalAddOrRemoveDeclinedByTheDefinedTriggeredPlayerStillRunsTheRest)
{
    startGame();
    Server_Card *trigger = offerToggleTrigger();
    ASSERT_NE(trigger, nullptr);
    Server_Card *gate = zone(players[0], ZoneNames::TABLE)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage no;
    ASSERT_EQ(answer(players[1], ask.prompt().prompt_id(), {1}, no), Response::RespOk);
    EXPECT_EQ(requestOf(no).prompt().prompt_id(), 0u);
    EXPECT_EQ(countOf(gate, "oil"), 2);
    EXPECT_EQ(countOf(gate, "+1/+1"), 1);
}

TEST_F(CounterPickTest, OptionalAddOrRemoveSkipsWhenTheTriggeredPlayerHasLeftButRunsTheRest)
{
    startGame();
    Server_Card *trigger = offerToggleTrigger();
    ASSERT_NE(trigger, nullptr);
    Server_Card *gate = zone(players[0], ZoneNames::TABLE)->getCards().last();
    players[1]->setConceded(true);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u);
    EXPECT_EQ(countOf(gate, "oil"), 2);
    EXPECT_EQ(countOf(gate, "+1/+1"), 1);
}

// Lavabrink Floodgates (real script): on an opponent's upkeep that player puts the third doom counter on, the
// Floodgates is sacrificed, and the "when you do" trigger deals 6 damage to each creature.
TEST_F(CounterPickTest, LavabrinkFloodgatesThirdDoomCounterSacrificesAndDealsSixToEachCreature)
{
    startGame();
    Server_Card *gates = put(players[0], "Lavabrink Floodgates", ZoneNames::TABLE);
    ASSERT_NE(gates, nullptr);
    const int gatesId = gates->getId();
    setCounter(players[0], gates, "doom", 2);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    auto bearsOnTable = [&](Server_Player *who) {
        int n = 0;
        for (const Server_Card *c : zone(who, ZoneNames::TABLE)->getCards()) {
            n += c->getName() == QLatin1String("Test Bear") ? 1 : 0;
        }
        return n;
    };
    ASSERT_EQ(bearsOnTable(players[0]), 1);
    ASSERT_EQ(bearsOnTable(players[1]), 1);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack.first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    EXPECT_NE(
        QString::fromStdString(ask.prompt().text()).indexOf(QLatin1String("doom counter on Lavabrink Floodgates")), -1)
        << ask.prompt().text();
    GameEventStorage notMine;
    EXPECT_NE(answer(players[0], ask.prompt().prompt_id(), {0}, notMine), Response::RespOk);
    GameEventStorage yes;
    ASSERT_EQ(answer(players[1], ask.prompt().prompt_id(), {0}, yes), Response::RespOk);
    const Event_PromptRequest modeAsk = requestOf(yes);
    ASSERT_EQ(modeAsk.prompt().options_size(), 2);
    GameEventStorage put3;
    ASSERT_EQ(answer(players[1], modeAsk.prompt().prompt_id(), {0}, put3), Response::RespOk)
        << refusalOf(put3).toStdString();

    // Three doom counters: the Floodgates is sacrificed, and the reflexive trigger waits on its controller's stack.
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(gatesId), nullptr);
    Server_Card *reflexive = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            reflexive = c;
        }
    }
    ASSERT_NE(reflexive, nullptr);
    GameEventStorage damage;
    ASSERT_EQ(resolve(players[0], reflexive, damage), Response::RespOk) << refusalOf(damage).toStdString();
    EXPECT_EQ(bearsOnTable(players[0]), 0);
    EXPECT_EQ(bearsOnTable(players[1]), 0);
}

// Lavabrink Floodgates: removing a doom counter leaves it below three, so nothing is sacrificed and no damage follows.
TEST_F(CounterPickTest, LavabrinkFloodgatesRemovingADoomCounterKeepsIt)
{
    startGame();
    Server_Card *gates = put(players[0], "Lavabrink Floodgates", ZoneNames::TABLE);
    ASSERT_NE(gates, nullptr);
    setCounter(players[0], gates, "doom", 2);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack.first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage yes;
    ASSERT_EQ(answer(players[1], requestOf(ges).prompt().prompt_id(), {0}, yes), Response::RespOk);
    GameEventStorage removed;
    ASSERT_EQ(answer(players[1], requestOf(yes).prompt().prompt_id(), {1}, removed), Response::RespOk);
    EXPECT_EQ(countOf(gates, "doom"), 1);
    EXPECT_EQ(gates->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(CounterPickTest, AddOrRemoveRemovesTheChosenKindAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 2);
    setCounter(players[1], bear, "oil", 1);
    Server_Card *spell = put(players[0], "Test Toggle Pick", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest kindAsk = requestOf(ges);
    ASSERT_EQ(kindAsk.prompt().options_size(), 2);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], kindAsk.prompt().prompt_id(), {1}, second), Response::RespOk);
    const Event_PromptRequest modeAsk = requestOf(second);
    ASSERT_EQ(modeAsk.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], modeAsk.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(countOf(bear, "oil"), 0);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "oil"), 1);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
}

TEST_F(CounterPickTest, AddOrRemoveEdgeCasesAndNegativePromptAndReplacement)
{
    startGame();
    // 1. Fixed kind with fewer counters than CounterNum$ adds without prompting.
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "oil", 1);
    Server_Card *addTwo = put(players[0], "Test Toggle Two", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], addTwo, bear), Response::RespOk);
    GameEventStorage gesTwo;
    ASSERT_EQ(resolve(players[0], addTwo, gesTwo), Response::RespOk) << refusalOf(gesTwo).toStdString();
    EXPECT_EQ(requestOf(gesTwo).prompt().prompt_id(), 0u);
    EXPECT_EQ(countOf(bear, "oil"), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "oil"), 1);

    // 2. Unfixed CounterType$ on a permanent with zero counters resolves as a clean no-op without prompting.
    Server_Card *blankBear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *pickBlank = put(players[0], "Test Toggle Pick", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], pickBlank, blankBear), Response::RespOk);
    GameEventStorage gesBlank;
    ASSERT_EQ(resolve(players[0], pickBlank, gesBlank), Response::RespOk) << refusalOf(gesBlank).toStdString();
    EXPECT_EQ(requestOf(gesBlank).prompt().prompt_id(), 0u);
    EXPECT_EQ(countOf(blankBear, "oil"), 0);
    EXPECT_EQ(countOf(blankBear, "+1/+1"), 0);

    // 3. Unfixed CounterType$ on a permanent with one kind skips kind prompt, asks add/remove, and rejects invalid option.
    Server_Card *oneKindBear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], oneKindBear, "+1/+1", 1);
    Server_Card *pickOne = put(players[0], "Test Toggle Pick", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], pickOne, oneKindBear), Response::RespOk);
    GameEventStorage gesOne;
    ASSERT_EQ(resolve(players[0], pickOne, gesOne), Response::RespOk) << refusalOf(gesOne).toStdString();
    const Event_PromptRequest modeOnly = requestOf(gesOne);
    EXPECT_NE(modeOnly.prompt().prompt_id(), 0u);
    EXPECT_EQ(modeOnly.prompt().options_size(), 2);
    GameEventStorage badAns;
    EXPECT_EQ(answer(players[0], modeOnly.prompt().prompt_id(), {9}, badAns), Response::RespContextError);
    EXPECT_EQ(countOf(oneKindBear, "+1/+1"), 1);

    // 4. Add path passes through the AddCounter replacement layer and undoes cleanly.
    Server_Card *repBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Counter Doubler", ZoneNames::TABLE);
    Server_Card *plusSpell = put(players[0], "Test Toggle Plus", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], plusSpell, repBear), Response::RespOk);
    GameEventStorage gesPlus;
    ASSERT_EQ(resolve(players[0], plusSpell, gesPlus), Response::RespOk) << refusalOf(gesPlus).toStdString();
    EXPECT_EQ(requestOf(gesPlus).prompt().prompt_id(), 0u);
    EXPECT_EQ(countOf(repBear, "+1/+1"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(repBear, "+1/+1"), 0);
}

TEST_F(CounterPickTest, RemoveAnyAsksForTheKindAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 2);
    setCounter(players[1], bear, "oil", 1);
    Server_Card *spell = put(players[0], "Test Strip One", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2); // nothing changes until answered
    // Options are the kinds on the card, in name order: "+1/+1" then "oil".
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(countOf(bear, "oil"), 0);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "oil"), 1);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
}

TEST_F(CounterPickTest, RemoveTwoPicksOneAtATimeAndTakesAllWithoutAsking)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 2);
    setCounter(players[1], bear, "oil", 1);
    Server_Card *spell = put(players[0], "Test Strip", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, second), Response::RespOk); // a +1/+1
    const Event_PromptRequest again = requestOf(second);
    EXPECT_EQ(again.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    EXPECT_EQ(again.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], again.prompt().prompt_id(), {0}, done), Response::RespOk); // another +1/+1
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
    EXPECT_EQ(countOf(bear, "oil"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);

    // Two counters, two on the card: both go, nothing is asked.
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], other, "oil", 1);
    setCounter(players[1], other, "charge", 1);
    Server_Card *spell2 = put(players[0], "Test Strip", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell2, other), Response::RespOk);
    GameEventStorage all;
    ASSERT_EQ(resolve(players[0], spell2, all), Response::RespOk) << refusalOf(all).toStdString();
    EXPECT_EQ(requestOf(all).prompt().options_size(), 0);
    EXPECT_EQ(countOf(other, "oil") + countOf(other, "charge"), 0);
}

TEST_F(CounterPickTest, RemovesWhatIsThereWhenTheCardLacksTheCountersAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "oil", 1);
    Server_Card *spell = put(players[0], "Test Strip", ZoneNames::STACK); // needs two
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_FALSE(refusalOf(ges).contains("of a named kind"));
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(countOf(bear, "oil"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "oil"), 1);
}

TEST_F(CounterPickTest, RemoveAnyWithNoCountersResolvesAsANoOp)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Strip One", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_FALSE(refusalOf(ges).contains("of a named kind"));
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
    EXPECT_EQ(countOf(bear, "oil"), 0);
}

TEST_F(CounterPickTest, RemoveAnyStillRefusesAnUnnamedCounterKind)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounter(0, 1)); // a plain coloured counter: no kind the server can name
    Server_Card *spell = put(players[0], "Test Strip One", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(refusalOf(ges).contains("unnamed kind")) << refusalOf(ges).toStdString();
    EXPECT_FALSE(refusalOf(ges).contains("of a named kind"));
    EXPECT_EQ(bear->getCounters().value(0), 1);
}

TEST_F(CounterPickTest, ThrullParasiteRemovesAnyKindOfCounterAndNeverRefusesFewer)
{
    if (realScript("t/thrull_parasite.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *parasite = put(players[0], "Thrull Parasite", ZoneNames::TABLE);
    ASSERT_NE(parasite, nullptr);
    parasite->setSummoningSick(false);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);

    // A legal target with no counters: resolves, removes nothing, never refuses.
    Server_Card *ability = activate(players[0], parasite, 0);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage empty;
    ASSERT_EQ(resolve(players[0], ability, empty), Response::RespOk) << refusalOf(empty).toStdString();
    EXPECT_EQ(refusalOf(empty), QString());
    EXPECT_EQ(pendingId(), 0u);

    // A +1/+1 counter is removed and undo puts it back.
    setCounter(players[1], bear, "+1/+1", 1);
    parasite->setTapped(false);
    Server_Card *second = activate(players[0], parasite, 0);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(arrow(players[0], second, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], second, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 1);
}

TEST_F(CounterPickTest, AStaleAnswerIsRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 1);
    setCounter(players[1], bear, "oil", 1);
    setCounter(players[1], bear, "zeal", 1);
    Server_Card *spell = put(players[0], "Test Strip One", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const unsigned id = requestOf(ges).prompt().prompt_id();
    setCounter(players[1], bear, "oil", 0); // the kind picked from is gone
    GameEventStorage done;
    answer(players[0], id, {1}, done); // option 1 was "oil" when asked
    EXPECT_EQ(countOf(bear, "+1/+1"), 1);
    EXPECT_EQ(countOf(bear, "zeal"), 1);
    EXPECT_TRUE(refusalOf(done).contains("no longer")) << refusalOf(done).toStdString();
}

TEST_F(CounterPickTest, MoveAnyPicksTheKindAndMovesOneUndoUnit)
{
    startGame();
    Server_Card *mover = put(players[0], "Test Mover", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], mover, "+1/+1", 1);
    setCounter(players[0], mover, "oil", 1);
    Server_Card *token = activate(players[0], mover, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(countOf(mover, "oil"), 0);
    EXPECT_EQ(countOf(bear, "oil"), 1);
    EXPECT_EQ(countOf(mover, "+1/+1"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(mover, "oil"), 1);
    EXPECT_EQ(countOf(bear, "oil"), 0);
}

TEST_F(CounterPickTest, MoveFixedKindTakesWhatIsThereAndUndoes)
{
    startGame();
    Server_Card *mover = put(players[0], "Test Mover", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], mover, "+1/+1", 1);
    Server_Card *move = activate(players[0], mover, 1); // OIL: the source has none
    ASSERT_EQ(arrow(players[0], move, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], move, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(countOf(bear, "oil"), 0);
    setCounter(players[0], mover, "oil", 1);
    Server_Card *second = activate(players[0], mover, 1);
    ASSERT_EQ(arrow(players[0], second, bear), Response::RespOk);
    GameEventStorage ok;
    ASSERT_EQ(resolve(players[0], second, ok), Response::RespOk) << refusalOf(ok).toStdString();
    EXPECT_EQ(countOf(bear, "oil"), 1);
    EXPECT_EQ(countOf(mover, "oil"), 0);
    EXPECT_EQ(countOf(mover, "+1/+1"), 1);
}

TEST_F(CounterPickTest, RemoveAnyIgnoresAnUnnamedMarkerWhenNamedCountersCoverTheAmount)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 1);
    ASSERT_TRUE(bear->setCounter(0, 1)); // a plain coloured marker counter
    Server_Card *spell = put(players[0], "Test Strip One", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
    EXPECT_EQ(bear->getCounters().value(0), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 1);
}

TEST_F(CounterPickTest, MoveEachNotOnMovesOnlyMissingKindsAndUndoes)
{
    startGame();
    Server_Card *keeper = put(players[0], "Test Keeper", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    // Keeper already has +1/+1; bear has +1/+1, oil (2), and shield (1).
    setCounter(players[0], keeper, "+1/+1", 1);
    setCounter(players[0], bear, "+1/+1", 2);
    setCounter(players[0], bear, "oil", 2);
    setCounter(players[0], bear, "shield", 1);

    Server_Card *token = activate(players[0], keeper, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(pendingId(), 0u); // no prompt needed

    // +1/+1 skipped (already on keeper); 1 oil and 1 shield moved.
    EXPECT_EQ(countOf(keeper, "+1/+1"), 1);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
    EXPECT_EQ(countOf(keeper, "oil"), 1);
    EXPECT_EQ(countOf(bear, "oil"), 1);
    EXPECT_EQ(countOf(keeper, "shield"), 1);
    EXPECT_EQ(countOf(bear, "shield"), 0);

    // Atomic undo restores both permanents.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(keeper, "oil"), 0);
    EXPECT_EQ(countOf(bear, "oil"), 2);
    EXPECT_EQ(countOf(keeper, "shield"), 0);
    EXPECT_EQ(countOf(bear, "shield"), 1);
}

// CounterNum$ All with EachNotOn moves every counter of each kind the destination doesn't have yet.
TEST_F(CounterPickTest, MoveEachNotOnAllMovesEveryCounterOfMissingKinds)
{
    startGame();
    Server_Card *keeper = put(players[0], "Test Keeper", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], keeper, "+1/+1", 1); // the destination already has that kind
    setCounter(players[0], bear, "+1/+1", 2);
    setCounter(players[0], bear, "oil", 3);

    Server_Card *token = activate(players[0], keeper, 2);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 2); // skipped: the destination has that kind
    EXPECT_EQ(countOf(bear, "oil"), 0);   // all of the missing kind moved
    EXPECT_EQ(countOf(keeper, "oil"), 3);
}

TEST_F(CounterPickTest, MoveAnyPromptsCountsPerKindRemembersAndDrawsAndUndoes)
{
    startGame();
    Server_Card *keeper = put(players[0], "Test Keeper", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], keeper, "+1/+1", 3);
    setCounter(players[0], keeper, "oil", 2);
    const qsizetype handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();

    Server_Card *token = activate(players[0], keeper, 1);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_AMOUNTS);
    EXPECT_EQ(ask.prompt().min(), 1u);
    EXPECT_EQ(ask.prompt().max(), 5u);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    // QMap order: "+1/+1" (max 3), "oil" (max 2)
    EXPECT_EQ(ask.prompt().options(0).label(), "+1/+1");
    EXPECT_EQ(ask.prompt().options(0).max(), 3u);
    EXPECT_EQ(ask.prompt().options(1).label(), "oil");
    EXPECT_EQ(ask.prompt().options(1).max(), 2u);

    // Invalid answers are rejected without changing the board.
    GameEventStorage bad;
    EXPECT_EQ(answerAmounts(players[0], ask.prompt().prompt_id(), {0, 0}, bad), Response::RespContextError);
    EXPECT_EQ(answerAmounts(players[0], ask.prompt().prompt_id(), {4, 0}, bad), Response::RespContextError);
    EXPECT_EQ(answerAmounts(players[0], ask.prompt().prompt_id(), {-1, 2}, bad), Response::RespContextError);

    // Choose 2 +1/+1 and 1 oil -> moves those counters and draws 1 card (Remembered$Amount = 3 >= 1).
    GameEventStorage done;
    ASSERT_EQ(answerAmounts(players[0], ask.prompt().prompt_id(), {2, 1}, done), Response::RespOk)
        << refusalOf(done).toStdString();
    EXPECT_EQ(countOf(keeper, "+1/+1"), 1);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
    EXPECT_EQ(countOf(keeper, "oil"), 1);
    EXPECT_EQ(countOf(bear, "oil"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);

    // Atomic undo reverses both the counter move and the conditional draw.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(keeper, "+1/+1"), 3);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
    EXPECT_EQ(countOf(keeper, "oil"), 2);
    EXPECT_EQ(countOf(bear, "oil"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(CounterPickTest, MoveAnyWithNoCountersMovesNothingAndSkipsConditionalDraw)
{
    startGame();
    Server_Card *keeper = put(players[0], "Test Keeper", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    const qsizetype handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();

    Server_Card *token = activate(players[0], keeper, 1);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(CounterPickTest, MoveAnySpecificCounterAllowsZeroWhenNotNonZero)
{
    startGame();
    Server_Card *shifter = put(players[0], "Test Shifter", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], shifter, "+1/+1", 3);

    Server_Card *token = activate(players[0], shifter, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_AMOUNTS);
    EXPECT_EQ(ask.prompt().min(), 0u);
    EXPECT_EQ(ask.prompt().max(), 3u);
    ASSERT_EQ(ask.prompt().options_size(), 1);
    EXPECT_EQ(ask.prompt().options(0).max(), 3u);

    GameEventStorage done;
    ASSERT_EQ(answerAmounts(players[0], ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(countOf(shifter, "+1/+1"), 3);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
}

} // namespace
