/** @file counter_defined_test.cpp
 *  @brief Tests for PutCounter / RemoveCounter with Defined$ forms, Adapt$, Monstrosity$, a list of counter kinds and a
 *         Choices$ permanent (COUNTERS-DEFINED): the support check, the prompts, refusals and undo. Scripts are
 *         made-up cards in the shapes real scripts use (a few real ones are read when FORGE_CARDSFOLDER is set).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    {"adapter", "Name:Test Adapter\nManaCost:2 G\nTypes:Creature Crab\nPT:4/4\n"
                "A:AB$ PutCounter | Cost$ 0 | Adapt$ 1\n"},
    {"hued", "Name:Test Hued\nManaCost:G W\nTypes:Creature Elf\nPT:2/2\n"
             "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNumPerDefined$ X\n"
             "SVar:X:Count$CardNumColors\n"},
    {"monster", "Name:Test Monster\nManaCost:2 G\nTypes:Creature Hydra\nPT:5/5\n"
                "A:AB$ PutCounter | Cost$ 0 | Monstrosity$ X\n"
                "SVar:X:Count$xPaid\n"
                "A:AB$ PutCounter | Cost$ 0 | Monstrosity$ 3\n"},
    {"chooser", "Name:Test Chooser\nManaCost:W B\nTypes:Sorcery\n"
                "A:SP$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"twokind", "Name:Test Twokind\nManaCost:R\nTypes:Sorcery\n"
                "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1,CHARGE | CounterNum$ 2\n"},
    {"linker", "Name:Test Linker\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | NumDef$ 1 | SubAbility$ DBPut\n"
               "SVar:DBPut:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"remover", "Name:Test Remover\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | NumDef$ 1 | SubAbility$ DBRem\n"
                "SVar:DBRem:DB$ RemoveCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"scales", "Name:Test Scales\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
               "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters | Description$ one more\n"
               "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
                "ValidCounterType$ P1P1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    {"oddity", "Name:Test Oddity\nManaCost:G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl | "
               "ReplaceWith$ Mystery | Description$ something odd\n"
               "SVar:Mystery:DB$ Draw | NumCards$ 1\n"},
    {"poisoner", "Name:Test Poisoner\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                 "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | ValidCounterType$ POISON | "
                 "ReplaceWith$ OnlyOne | Description$ one\n"
                 "SVar:OnlyOne:DB$ ReplaceCounter | ValidCounterType$ POISON | Amount$ 1\n"},
    {"lifehydra", "Name:Test Lifehydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:5/5\n"
                  "A:AB$ PutCounter | Cost$ 0 | Monstrosity$ 3\n"
                  "T:Mode$ BecomeMonstrous | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"energizer", "Name:Test Energizer\nManaCost:G\nTypes:Sorcery\n"
                  "A:SP$ PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ 2\n"},
    {"venom", "Name:Test Venom\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ PutCounter | Defined$ Player.Opponent | CounterType$ POISON | CounterNum$ 3\n"},
    {"kindset",
     "Name:Test Kindset\nManaCost:W\nTypes:Sorcery\n"
     "A:SP$ PutCounter | Choices$ Creature.YouCtrl | ChoiceTitle$ Pick one | CounterTypes$ P1P1,P1P1,Flying\n"},
    {"listpick", "Name:Test Listpick\nManaCost:W\nTypes:Sorcery\n"
                 "A:SP$ PutCounter | Choices$ Creature.YouCtrl | CounterTypes$ P1P1,ChosenFromList | "
                 "TypeList$ Flying,First Strike,Lifelink\n"},
    {"sharer", "Name:Test Sharer\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
               "A:AB$ PutCounter | Cost$ 0 | Choices$ Creature.Other+YouCtrl | CounterType$ EachFromSource | "
               "EachFromSource$ Self\n"},
    {"bequeather", "Name:Test Bequeather\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                   "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                   "Execute$ TrigPass\n"
                   "SVar:TrigPass:DB$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ EachFromSource | "
                   "EachFromSource$ TriggeredCardLKICopy\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolsterer", "Name:Test Bolsterer\nManaCost:1 W\nTypes:Instant\nA:SP$ PutCounter | Bolster$ 2\n"},
    {"rallier", "Name:Test Rallier\nManaCost:1 W\nTypes:Instant\nA:SP$ PutCounter | Bolster$ X\n"
                "SVar:X:Count$Valid Creature.YouCtrl+tapped\n"},
    {"supporter", "Name:Test Supporter\nManaCost:1 W\nTypes:Instant\nA:SP$ PutCounter | Support$ 2\n"},
    {"sweeper", "Name:Test Sweeper\nManaCost:W\nTypes:Sorcery\n"
                "A:SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1 | AllCounters$ True\n"},
    {"scrubber", "Name:Test Scrubber\nManaCost:W\nTypes:Sorcery\n"
                 "A:SP$ RemoveCounterAll | ValidCards$ Creature | AllCounterTypes$ True\n"},
    {"nibbler", "Name:Test Nibbler\nManaCost:W\nTypes:Sorcery\n"
                "A:SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"squire", "Name:Test Squire\nManaCost:W\nTypes:Creature Human\nPT:1/1\n"},
    {"wall", "Name:Test Wall\nManaCost:W\nTypes:Creature Wall\nPT:0/4\n"},
    {"idol", "Name:Test Idol\nManaCost:2\nTypes:Artifact\n"},
    {"alaundo", "Name:Test Alaundo\nManaCost:1 U\nTypes:Sorcery\n"
                "A:SP$ ChooseCard | Defined$ You | Choices$ Card.YouOwn | ChoiceZone$ Exile | RememberChosen$ True | "
                "SubAbility$ Strip\n"
                "SVar:Strip:DB$ RemoveCounterAll | ValidCards$ Card.YouOwn+!IsRemembered | ValidZone$ Exile | "
                "CounterType$ TIME | CounterNum$ 1\n"},
};

std::string makeDeck(const QStringList &extra = {})
{
    DeckList deck;
    for (const QString &name : extra) {
        deck.addCard(name, "main");
    }
    for (const char *name :
         {"Test Adapter", "Test Hued", "Test Monster", "Test Chooser", "Test Chooser", "Test Twokind", "Test Linker",
          "Test Remover", "Test Scales", "Test Doubler", "Test Poisoner", "Test Oddity", "Test Lifehydra",
          "Test Energizer", "Test Energizer", "Test Venom"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name :
         {"Test Bolsterer", "Test Bolsterer", "Test Rallier", "Test Rallier", "Test Supporter", "Test Squire",
          "Test Wall", "Test Idol", "Test Kindset", "Test Listpick", "Test Sharer", "Test Bequeather", "Test Sweeper",
          "Test Sweeper", "Test Scrubber", "Test Scrubber", "Test Nibbler", "Test Nibbler", "Test Alaundo"}) {
        deck.addCard(name, "main");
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

class CounterDefinedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool commanderGame = false;
    QStringList extraCards; ///< real cards read from FORGE_CARDSFOLDER, added to every deck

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
                          .commanderRules = commanderGame,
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
            cmd.set_deck(makeDeck(extraCards));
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
                const QList<Server_Card *> before = stack->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                for (Server_Card *card : stack->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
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



TEST_F(CounterDefinedTest, RemoveCounterAllSupport)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) { return checkAbilityLink(ScriptAbility::parse(line)); };
    EXPECT_EQ(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1 | AllCounters$ True"),
              QStringList{});
    EXPECT_EQ(reasons("SP$ RemoveCounterAll | ValidCards$ Permanent | AllCounterTypes$ True"), QStringList{});
    EXPECT_EQ(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ 2"), QStringList{});
    // Cards in exile are read since #3062; another zone is not.
    EXPECT_EQ(reasons("SP$ RemoveCounterAll | ValidCards$ Card.YouOwn | ValidZone$ Exile | CounterType$ TIME | "
                      "CounterNum$ 1"),
              QStringList{});
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Card.YouOwn | ValidZone$ Graveyard | CounterType$ TIME | "
                         "CounterNum$ 1")
                     .isEmpty());
    // #2235: CounterNum$ defaults to one (Corrosion); an amount below one is still refused.
    EXPECT_EQ(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1"), QStringList{});
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ 0").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ Any | AllCounters$ True").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | CounterType$ P1P1 | AllCounters$ True").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | AllCounterTypes$ True | CounterType$ P1P1").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | AllCounterTypes$ True | CounterNum$ 1").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | AllCounterTypes$ True | AllCounters$ True").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | AllCounters$ False | CounterType$ P1P1").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | AllCounterTypes$ False | CounterType$ P1P1 | CounterNum$ 1").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1,M1M1 | CounterNum$ 1").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ ChosenFromList | AllCounters$ True").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ EachFromSource | AllCounters$ True").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ EachNotOn | AllCounters$ True").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ ENERGY | AllCounters$ True").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1 | AllCounters$ True | CounterNum$ 1").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ 0").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ -1").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ X").isEmpty());
    EXPECT_FALSE(reasons("SP$ RemoveCounterAll | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ All").isEmpty());
}

TEST_F(CounterDefinedTest, RemoveCounterAllResolves)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *phased = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *faceDown = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::TABLE);
    ASSERT_TRUE(a && b && phased && faceDown && idol);
    setCounter(players[0], a, "P1P1", 3);
    setCounter(players[0], a, "CHARGE", 2);
    setCounter(players[1], b, "P1P1", 2);
    setCounter(players[0], phased, "P1P1", 2);
    setCounter(players[1], faceDown, "P1P1", 2);
    setCounter(players[0], idol, "P1P1", 4);
    phased->setPhasedOut(true);
    faceDown->setFaceDown(true);

    Server_Card *nibbler = cast(players[0], "Test Nibbler");
    GameEventStorage nibbleEvents;
    ASSERT_EQ(resolve(players[0], nibbler, nibbleEvents), Response::RespOk);
    EXPECT_EQ(countOf(a, "P1P1"), 2);
    EXPECT_EQ(countOf(b, "P1P1"), 1);
    EXPECT_EQ(countOf(phased, "P1P1"), 2);   // phased-out creature skipped
    EXPECT_EQ(countOf(faceDown, "P1P1"), 1); // face-down 2/2 creature matched
    EXPECT_EQ(countOf(idol, "P1P1"), 4);     // non-creature untouched

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(a, "P1P1"), 3);
    EXPECT_EQ(countOf(b, "P1P1"), 2);
    EXPECT_EQ(countOf(faceDown, "P1P1"), 2);

    Server_Card *sweeper = cast(players[0], "Test Sweeper");
    GameEventStorage sweepEvents;
    ASSERT_EQ(resolve(players[0], sweeper, sweepEvents), Response::RespOk);
    EXPECT_TRUE(refusalOf(sweepEvents).isEmpty());
    EXPECT_EQ(countOf(a, "P1P1"), 0);
    EXPECT_EQ(countOf(b, "P1P1"), 0);
    EXPECT_EQ(countOf(a, "CHARGE"), 2); // only the named kind
    EXPECT_EQ(countOf(phased, "P1P1"), 2);
    EXPECT_EQ(countOf(faceDown, "P1P1"), 0);
    EXPECT_EQ(countOf(idol, "P1P1"), 4);

    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(a, "P1P1"), 3);
    EXPECT_EQ(countOf(b, "P1P1"), 2);
    EXPECT_EQ(countOf(faceDown, "P1P1"), 2);
}

TEST_F(CounterDefinedTest, RemoveCounterAllEveryKindAndMultipleDynamicUndo)
{
    startGame();
    // Clean no-op when nothing on the battlefield holds matching counters.
    Server_Card *emptyScrub = cast(players[0], "Test Scrubber");
    GameEventStorage emptyEvents;
    ASSERT_EQ(resolve(players[0], emptyScrub, emptyEvents), Response::RespOk);
    EXPECT_TRUE(refusalOf(emptyEvents).isEmpty());

    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::TABLE);
    ASSERT_TRUE(a && b && idol);
    setCounter(players[0], a, "P1P1", 2);
    setCounter(players[0], a, "age", 2);
    setCounter(players[0], a, "verse", 5);
    setCounter(players[1], b, "P1P1", 1);
    setCounter(players[0], idol, "age", 3);

    Server_Card *scrubber = cast(players[0], "Test Scrubber");
    GameEventStorage scrubEvents;
    ASSERT_EQ(resolve(players[0], scrubber, scrubEvents), Response::RespOk);
    EXPECT_EQ(countOf(a, "P1P1"), 0);
    EXPECT_EQ(countOf(a, "age"), 0);
    EXPECT_EQ(countOf(a, "verse"), 0);
    EXPECT_EQ(countOf(b, "P1P1"), 0);
    EXPECT_EQ(countOf(idol, "age"), 3); // non-creature untouched

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(a, "P1P1"), 2);
    EXPECT_EQ(countOf(a, "age"), 2);
    EXPECT_EQ(countOf(a, "verse"), 5);
    EXPECT_EQ(countOf(b, "P1P1"), 1);
    EXPECT_EQ(countOf(idol, "age"), 3);
}

TEST_F(CounterDefinedTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ PutCounter | Cost$ 2 G U | Adapt$ 1")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ PutCounter | Cost$ X X G | Monstrosity$ 3")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1,CHARGE | CounterNum$ 2")),
              QStringList{});
    // Defined$ forms on both counter effects, through the Defined resolver.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1"), false,
                               nullptr, {}, true),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ RemoveCounter | Defined$ Enchanted | CounterType$ P1P1 | CounterNum$ 1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Equipped | CounterType$ P1P1")), QStringList{});
    // What stays manual, and why.
    // CHOSEN-STATE made Defined$ ChosenCard readable; #1989 read DelayTriggerRemembered as the remembered set.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ DelayTriggerRemembered | CounterType$ P1P1"))
                     .contains(QStringLiteral("defined:PutCounter.DelayTriggerRemembered")));
    // A Defined$ form the resolver doesn't know still stays manual.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ NoSuchForm | CounterType$ P1P1"))
                    .contains(QStringLiteral("defined:PutCounter.NoSuchForm")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ PutCounter | Adapt$ 1 | CounterType$ P1P1"))
                    .contains(QStringLiteral("param:PutCounter.Adapt-with-CounterType")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ PutCounter | Adapt$ N"))
                    .contains(QStringLiteral("expr:PutCounter.Adapt")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ ExistingCounter"))
                    .contains(QStringLiteral("counter:PutCounter.type")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Choices$ Creature.YouCtrl | Defined$ Self | CounterType$ P1P1"))
                    .contains(QStringLiteral("param:PutCounter.Choices-with-subject")));
    // H8: a ConditionDefined$ with no ConditionPresent$ / ConditionCompare$ / ConditionZone$ gates nothing in Forge,
    // so it no longer refuses the link.
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse(
                         "DB$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | ConditionDefined$ Targeted"))
                     .contains(QStringLiteral("param:PutCounter.ConditionPresent")));
    // A plain PutCounter stays with the built-in effect.
    EXPECT_FALSE(EffectHandlerRegistry::instance().find(QStringLiteral("PutCounter"))->handles(
        ScriptAbility::parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1")));
}

TEST_F(CounterDefinedTest, AdaptPutsCountersOnlyWithNone)
{
    startGame();
    Server_Card *crab = put(players[0], "Test Adapter", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], crab, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(crab, "+1/+1"), 1);
    Server_Card *again = activate(players[0], crab, 0);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], again, second), Response::RespOk) << refusalOf(second).toStdString();
    EXPECT_EQ(countOf(crab, "+1/+1"), 1); // it has one now: Adapt does nothing
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(crab, "+1/+1"), 0);
}

// CounterNumPerDefined$ reads the subject's own facts (Count$CardNumColors needs the source card on the board).
TEST_F(CounterDefinedTest, PerDefinedAmountReadsTheSubjectsColors)
{
    startGame();
    Server_Card *elf = put(players[0], "Test Hued", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], elf, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(elf, "+1/+1"), 2); // green and white
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(elf, "+1/+1"), 0);
}

TEST_F(CounterDefinedTest, MonstrosityPutsCountersOnceAndUndoes)
{
    startGame();
    Server_Card *hydra = put(players[0], "Test Monster", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], hydra, 1); // Monstrosity 3
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(hydra, "+1/+1"), 3);
    EXPECT_TRUE(hydra->isMonstrous());
    Server_Card *again = activate(players[0], hydra, 1);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], again, second), Response::RespOk) << refusalOf(second).toStdString();
    EXPECT_EQ(countOf(hydra, "+1/+1"), 3); // already monstrous
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(hydra->isMonstrous());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(hydra, "+1/+1"), 0);
    EXPECT_FALSE(hydra->isMonstrous());
}

// Through the full command path, which is what offers triggers after the command.
static Response::ResponseCode resolveWithOffers(Server_Player *player, Server_Card *card, GameEventStorage &ges)
{
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
    ResponseContainer rc(0);
    return player->processGameCommand(command, rc, ges);
}

static QList<Server_Card *> offeredTriggers(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            result.append(card);
        }
    }
    return result;
}

TEST_F(CounterDefinedTest, BecomingMonstrousOffersTheTriggerOnlyTheFirstTime)
{
    startGame();
    Server_Card *hydra = put(players[0], "Test Lifehydra", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], hydra, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolveWithOffers(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(hydra->isMonstrous());
    EXPECT_EQ(offeredTriggers(players[0]).size(), 1);
    // Already monstrous: a second Monstrosity does nothing and offers nothing more.
    Server_Card *again = activate(players[0], hydra, 0);
    GameEventStorage second;
    ASSERT_EQ(resolveWithOffers(players[0], again, second), Response::RespOk) << refusalOf(second).toStdString();
    EXPECT_EQ(offeredTriggers(players[0]).size(), 1);
    EXPECT_EQ(countOf(hydra, "+1/+1"), 3);
}

TEST_F(CounterDefinedTest, ChoicesAsksWhichPermanentAndSkipsAskingForOne)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chooser", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(mine, "+1/+1"), 1); // the only creature: nothing to ask
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Test Chooser", ZoneNames::STACK);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], second, asked), Response::RespOk) << refusalOf(asked).toStdString();
    const Event_PromptRequest ask = requestOf(asked);
    EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(ask.prompt().options_size(), 2); // only creatures its controller controls
    EXPECT_EQ(countOf(other, "+1/+1"), 0);     // nothing changes until answered
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(countOf(other, "+1/+1"), 1);
    EXPECT_EQ(countOf(theirs, "+1/+1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(other, "+1/+1"), 0);
    EXPECT_EQ(countOf(mine, "+1/+1"), 1);
}

TEST_F(CounterDefinedTest, KindListAsksWhichKind)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Twokind", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(countOf(bear, "charge"), 2);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "charge"), 0);
}

TEST_F(CounterDefinedTest, DefinedTargetedPutsAndRemovesCountersInTheSameResolve)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *put2 = put(players[0], "Test Linker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], put2, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put2, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
    Server_Card *take = put(players[0], "Test Remover", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], take, bear), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], take, second), Response::RespOk) << refusalOf(second).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
}

// COUNTER-REPLACE: "that many plus one" / doubling lines on battlefield permanents change the counters an automated
// effect puts on the permanents they cover; the numbers recorded for undo are the real ones.
TEST_F(CounterDefinedTest, PlusOneLineAddsOneToCountersOnItsControllersCreatures)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Scales", ZoneNames::TABLE);
    Server_Card *put2 = put(players[0], "Test Linker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], put2, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put2, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
}

TEST_F(CounterDefinedTest, PlusOneLineIgnoresCreaturesItsControllerDoesNotControl)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Scales", ZoneNames::TABLE);
    Server_Card *put2 = put(players[0], "Test Linker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], put2, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put2, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
}

TEST_F(CounterDefinedTest, PlusOneThenDoublingGivesTheLargerCount)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Doubler", ZoneNames::TABLE);
    put(players[1], "Test Scales", ZoneNames::TABLE);
    Server_Card *put2 = put(players[0], "Test Linker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], put2, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put2, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 6); // (2 + 1) * 2
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
}

TEST_F(CounterDefinedTest, AdaptCountsAreReplacedToo)
{
    startGame();
    put(players[0], "Test Scales", ZoneNames::TABLE);
    Server_Card *crab = put(players[0], "Test Adapter", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], crab, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(crab, "+1/+1"), 2);
}

TEST_F(CounterDefinedTest, ALineTheServerCannotReadKeepsTheEffectByHand)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Oddity", ZoneNames::TABLE);
    Server_Card *put2 = put(players[0], "Test Linker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], put2, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], put2, ges), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
}

TEST_F(CounterDefinedTest, AnUnreadLineAboutPoisonLeavesCreaturesAlone)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Poisoner", ZoneNames::TABLE);
    Server_Card *put2 = put(players[0], "Test Linker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], put2, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put2, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
}

static int playerCounter(const Server_Player *p, const QString &name)
{
    for (const Server_Counter *counter : p->getCounters()) {
        if (counter->getName().compare(name, Qt::CaseInsensitive) == 0) {
            return counter->getCount();
        }
    }
    return -1;
}

TEST_F(CounterDefinedTest, PlayerCounterSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ 1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Player.Opponent | CounterType$ POISON | CounterNum$ 1")),
              QStringList{});
    // A kind the server doesn't put on players, and a player form it can't name, stay manual.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ You | CounterType$ P1P1 | CounterNum$ 1"))
                    .contains(QStringLiteral("defined:PutCounter.You")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Imaginary | CounterType$ ENERGY | CounterNum$ 1"))
                    .contains(QStringLiteral("defined:PutCounter.Imaginary")));
    EXPECT_TRUE(EffectHandlerRegistry::instance().find(QStringLiteral("PutCounter"))->handles(
        ScriptAbility::parse("DB$ PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ 1")));
}

TEST_F(CounterDefinedTest, EnergyGoesOnTheCasterCreatedOnFirstUseAndUndoes)
{
    startGame();
    EXPECT_EQ(playerCounter(players[0], "energy"), -1);
    Server_Card *spell = cast(players[0], "Test Energizer");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounter(players[0], "energy"), 2);
    EXPECT_EQ(playerCounter(players[1], "energy"), -1);
    Server_Card *second = cast(players[0], "Test Energizer");
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], second, again), Response::RespOk) << refusalOf(again).toStdString();
    EXPECT_EQ(playerCounter(players[0], "energy"), 4); // the same counter, not a second one
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(playerCounter(players[0], "energy"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(playerCounter(players[0], "energy"), 0);
}

TEST_F(CounterDefinedTest, PoisonGoesOnEachOpponentAndUndoes)
{
    commanderGame = true; // the poison counter is a commander-rules counter
    startGame();
    Server_Card *spell = cast(players[0], "Test Venom");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounter(players[0], "poison"), 0);
    EXPECT_EQ(playerCounter(players[1], "poison"), 3);
    EXPECT_EQ(playerCounter(players[2], "poison"), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(playerCounter(players[1], "poison"), 0);
    EXPECT_EQ(playerCounter(players[2], "poison"), 0);
}

TEST_F(CounterDefinedTest, RealEnergyScriptsAreSupportedWhenTheCardsFolderIsSet)
{
    const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const char *path : {"a/aether_hub.txt", "a/aethersphere_harvester.txt"}) {
        QFile file(QString::fromLocal8Bit(folder) + QLatin1Char('/') + QLatin1String(path));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        server.library.addScript(QString::fromLatin1(path), QString::fromUtf8(file.readAll()));
    }
    for (const char *name : {"Aether Hub", "Aethersphere Harvester"}) {
        const auto card = server.library.find(QString::fromLatin1(name)).script;
        ASSERT_NE(card, nullptr) << name;
        const QString link = card->faces.first().svars.value(QStringLiteral("TrigEnergy"));
        ASSERT_FALSE(link.isEmpty()) << name;
        EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(link), false, nullptr, {}, false),
                  QStringList{});
    }
}

TEST_F(CounterDefinedTest, RealScriptsAreSupportedWhenTheCardsFolderIsSet)
{
    const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const char *path : {"s/sharktocrab.txt", "p/polukranos_world_eater.txt", "p/primal_empathy.txt"}) {
        QFile file(QString::fromLocal8Bit(folder) + QLatin1Char('/') + QLatin1String(path));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        server.library.addScript(QString::fromLatin1(path), QString::fromUtf8(file.readAll()));
    }
    // Adapt: the activated ability is supported (the counter-added trigger is another slice's mode).
    const auto shark = server.library.find(QStringLiteral("Sharktocrab")).script;
    ASSERT_NE(shark, nullptr);
    const rules::FaceSupport sharkSupport = rules::checkSupport(shark->faces.first());
    ASSERT_FALSE(sharkSupport.abilities.isEmpty());
    for (const rules::AbilitySupport &ab : sharkSupport.abilities) {
        if (ab.source.startsWith(QLatin1String("A:"))) {
            EXPECT_TRUE(ab.supported) << ab.source.toStdString() << ": " << ab.reasons.join(", ").toStdString();
        }
    }
    // Choices$: the PutCounter link of the upkeep branch.
    const auto empathy = server.library.find(QStringLiteral("Primal Empathy")).script;
    ASSERT_NE(empathy, nullptr);
    const QString link = empathy->faces.first().svars.value(QStringLiteral("PutCounter"));
    ASSERT_FALSE(link.isEmpty());
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(link)), QStringList{});
    // Monstrosity's own ability is supported; the "becomes monstrous" trigger is its own mode (BecomeMonstrous).
    const auto polukranos = server.library.find(QStringLiteral("Polukranos, World Eater")).script;
    ASSERT_NE(polukranos, nullptr);
    const rules::FaceSupport support = rules::checkSupport(polukranos->faces.first());
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities.first().supported) << support.abilities.first().reasons.join(", ").toStdString();
}

TEST_F(CounterDefinedTest, BolsterSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PutCounter | Bolster$ 2")), QStringList{});
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.YouCtrl+tapped"}};
    EXPECT_EQ(rules::checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Bolster$ X"), false, &svars),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ PutCounter | Bolster$ 2 | ValidTgts$ Creature"))
                    .contains(QStringLiteral("param:PutCounter.Bolster-with-subject")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ PutCounter | Bolster$ 2 | CounterType$ P1P1"))
                    .contains(QStringLiteral("param:PutCounter.Bolster-with-CounterType")));
}

TEST_F(CounterDefinedTest, BolsterPicksTheLeastToughnessCreatureItsControllerControls)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *wall = put(players[0], "Test Wall", ZoneNames::TABLE); // least power, not least toughness
    Server_Card *squire = put(players[0], "Test Squire", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Squire", ZoneNames::TABLE); // not the caster's
    Server_Card *spell = put(players[0], "Test Bolsterer", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(pendingId(), 0u) << "one creature has the least toughness: nothing to ask";
    EXPECT_EQ(countOf(squire, "+1/+1"), 2);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
    EXPECT_EQ(countOf(wall, "+1/+1"), 0);
    EXPECT_EQ(countOf(theirs, "+1/+1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(squire, "+1/+1"), 0);
}

TEST_F(CounterDefinedTest, BolsterWithNoCreatureDoesNothing)
{
    startGame();
    put(players[1], "Test Squire", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bolsterer", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(pendingId(), 0u);
}

TEST_F(CounterDefinedTest, BolsterXOfZeroDoesNothingAndCountsAtResolution)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *squire = put(players[0], "Test Squire", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Rallier", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << "bolster 0 is not a refusal: " << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(squire, "+1/+1"), 0);
    bear->setTapped(true);
    squire->setTapped(true);
    Server_Card *second = put(players[0], "Test Rallier", ZoneNames::STACK);
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], second, again), Response::RespOk) << refusalOf(again).toStdString();
    EXPECT_EQ(countOf(squire, "+1/+1"), 2); // two tapped creatures
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
}

TEST_F(CounterDefinedTest, BolsterRefusesWhenAStaticTheServerCantWorkOutTouchesACandidate)
{
    startGame();
    Server_Card *squire = put(players[0], "Test Squire", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    game->getSbaState().ptUncertain.insert(bear);
    Server_Card *spell = put(players[0], "Test Bolsterer", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(countOf(squire, "+1/+1"), 0);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
}

/// Real cards: Dromoka's Gift (bolster 4) and Honor's Reward (gain 4 life, bolster 2) with Sandsteppe Scavenger and
/// Abzan Skycaptain (both 2/2, a tie the caster settles) and Dragonscale General (2/3).
TEST_F(CounterDefinedTest, RealBolsterCardsAskOnATieAndCountTheNewToughness)
{
    const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const char *path : {"d/dromokas_gift.txt", "h/honors_reward.txt", "s/sandsteppe_scavenger.txt",
                             "a/abzan_skycaptain.txt", "d/dragonscale_general.txt"}) {
        QFile file(QString::fromLocal8Bit(folder) + QLatin1Char('/') + QLatin1String(path));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        server.library.addScript(QString::fromLatin1(path), QString::fromUtf8(file.readAll()));
    }
    // Dragonscale General's "bolster X, the number of tapped creatures you control" link is supported too.
    const auto general = server.library.find(QStringLiteral("Dragonscale General")).script;
    ASSERT_NE(general, nullptr);
    const rules::CardFace &generalFace = general->faces.first();
    EXPECT_EQ(
        rules::checkAbilityLink(rules::ScriptAbility::parse(generalFace.svars.value(QStringLiteral("TrigPutCounter"))),
                                false, &generalFace.svars),
        QStringList{});

    extraCards = {"Dromoka's Gift", "Honor's Reward", "Sandsteppe Scavenger", "Abzan Skycaptain",
                  "Dragonscale General"};
    startGame();
    Server_Card *generalCard = put(players[0], "Dragonscale General", ZoneNames::TABLE);
    Server_Card *scavenger = put(players[0], "Sandsteppe Scavenger", ZoneNames::TABLE);
    Server_Card *skycaptain = put(players[0], "Abzan Skycaptain", ZoneNames::TABLE);
    put(players[1], "Test Squire", ZoneNames::TABLE); // the opponent's 1/1 is never a choice

    Server_Card *gift = put(players[0], "Dromoka's Gift", ZoneNames::STACK);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], gift, asked), Response::RespOk) << refusalOf(asked).toStdString();
    const Event_PromptRequest ask = requestOf(asked);
    EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(ask.prompt().options_size(), 2); // the two 2/2s, not the 2/3 or the opponent's 1/1
    EXPECT_EQ(countOf(scavenger, "+1/+1") + countOf(skycaptain, "+1/+1"), 0); // nothing until answered
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1}, done), Response::RespOk);
    Server_Card *picked = countOf(scavenger, "+1/+1") == 4 ? scavenger : skycaptain;
    Server_Card *other = picked == scavenger ? skycaptain : scavenger;
    EXPECT_EQ(countOf(picked, "+1/+1"), 4);
    EXPECT_EQ(countOf(other, "+1/+1"), 0);
    EXPECT_EQ(countOf(generalCard, "+1/+1"), 0);

    // The picked creature is 6/6 now, so Honor's Reward's bolster 2 goes on the other 2/2 without asking.
    Server_Card *reward = put(players[0], "Honor's Reward", ZoneNames::STACK);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], reward, second), Response::RespOk) << refusalOf(second).toStdString();
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(countOf(other, "+1/+1"), 2);
    EXPECT_EQ(countOf(picked, "+1/+1"), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(other, "+1/+1"), 0);
    EXPECT_EQ(countOf(picked, "+1/+1"), 4);
}

} // namespace

// SUPPORT-N: "support 2" is up to two target creatures, a +1/+1 counter on each; the permanent form excludes itself.
TEST_F(CounterDefinedTest, SupportCheckAndExpansion)
{
    using rules::ScriptAbility;
    const ScriptAbility spell = ScriptAbility::parse("SP$ PutCounter | Support$ 2");
    EXPECT_EQ(rules::checkAbilityLink(spell), QStringList{});
    EXPECT_EQ(spell.param(QStringLiteral("TargetMax")), QStringLiteral("2"));
    EXPECT_EQ(spell.param(QStringLiteral("TargetMin")), QStringLiteral("0"));
    EXPECT_EQ(spell.param(QStringLiteral("ValidTgts")), QStringLiteral("Creature"));
    const ScriptAbility trigger = ScriptAbility::parse("DB$ PutCounter | Support$ 3");
    EXPECT_EQ(trigger.param(QStringLiteral("ValidTgts")), QStringLiteral("Creature.Other"));
    EXPECT_EQ(trigger.param(QStringLiteral("TargetMax")), QStringLiteral("3"));
    // A count that is not a plain number (Support$ X) stays manual.
    EXPECT_FALSE(rules::checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Support$ X")).isEmpty());
}

TEST_F(CounterDefinedTest, SupportPutsACounterOnEachTargetAndUndoes)
{    startGame();
    Server_Card *first = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *untouched = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Supporter", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, first), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, second), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(first, "+1/+1"), 1);
    EXPECT_EQ(countOf(second, "+1/+1"), 1);
    EXPECT_EQ(countOf(untouched, "+1/+1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(first, "+1/+1"), 0);
    EXPECT_EQ(countOf(second, "+1/+1"), 0);
}

// TargetMin$ 0 (support is "up to N"): resolving with no target chosen does nothing instead of refusing.
TEST_F(CounterDefinedTest, SupportWithNoTargetDoesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Supporter", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(pendingId(), 0u);
}

TEST_F(CounterDefinedTest, RealSupportCardsAreSupportedWhenTheCardsFolderIsSet)
{
    const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    QFile file(QString::fromLocal8Bit(folder) + QStringLiteral("/a/aerie_auxiliary.txt"));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    server.library.addScript(QStringLiteral("a/aerie_auxiliary.txt"), QString::fromUtf8(file.readAll()));
    const auto aerie = server.library.find(QStringLiteral("Aerie Auxiliary")).script;
    ASSERT_NE(aerie, nullptr);
    const rules::CardFace &face = aerie->faces.first();
    const rules::ScriptAbility link = rules::ScriptAbility::parse(face.svars.value(QStringLiteral("TrigPut")));
    EXPECT_EQ(rules::checkAbilityLink(link, false, &face.svars), QStringList{});
}

TEST_F(CounterDefinedTest, SupportCheckKindSetsAndEachFromSource)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Self | CounterTypes$ P1P1,Trample")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ EachFromSource | EachFromSource$ Self")),
              QStringList{});
    // ChosenFromList needs a plain TypeList; either without the other is refused.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Self | CounterTypes$ P1P1,ChosenFromList"))
                    .contains(QStringLiteral("counter:PutCounter.type")));
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ PutCounter | Defined$ Self | CounterTypes$ P1P1,ChosenFromList | TypeList$ Flying,Lifelink")),
              QStringList{});
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Self | CounterTypes$ P1P1,ChosenFromList | "
                                              "TypeList$ Flying,Any"))
            .contains(QStringLiteral("counter:PutCounter.type")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Self | CounterTypes$ P1P1,Flying | "
                                                      "TypeList$ Flying,Lifelink"))
                    .contains(QStringLiteral("param:PutCounter.TypeList")));
    // No triggering card outside a trigger that hands one over.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Self | CounterType$ EachFromSource | "
                                                      "EachFromSource$ TriggeredCardLKICopy"))
                    .contains(QStringLiteral("param:PutCounter.EachFromSource")));
}

TEST_F(CounterDefinedTest, CounterTypesPutsEveryKindAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = cast(players[0], "Test Kindset");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countOf(bear, "P1P1"), 2);
    EXPECT_EQ(countOf(bear, "Flying"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
    EXPECT_EQ(countOf(bear, "Flying"), 0);
}

TEST_F(CounterDefinedTest, ChosenFromListPutsTheFixedKindAndThePickedOneAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = cast(players[0], "Test Listpick");
    ASSERT_NE(spell, nullptr);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << refusalOf(asked).toStdString();
    const Event_PromptRequest ask = requestOf(asked);
    EXPECT_EQ(ask.prompt().options_size(), 3);
    EXPECT_EQ(countOf(bear, "P1P1"), 0); // nothing until answered
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {2}, done), Response::RespOk);
    EXPECT_EQ(countOf(bear, "P1P1"), 1);
    EXPECT_EQ(countOf(bear, "Lifelink"), 1);
    EXPECT_EQ(countOf(bear, "Flying"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
    EXPECT_EQ(countOf(bear, "Lifelink"), 0);
}

TEST_F(CounterDefinedTest, EachFromSourceCopiesTheSourcesCounters)
{
    startGame();
    Server_Card *sharer = put(players[0], "Test Sharer", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], sharer, "P1P1", 3);
    setCounter(players[0], sharer, "charge", 2);
    Server_Card *ability = activate(players[0], sharer, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_EQ(countOf(bear, "P1P1"), 3);
    EXPECT_EQ(countOf(bear, "charge"), 2);
    EXPECT_EQ(countOf(sharer, "P1P1"), 3);
}

TEST_F(CounterDefinedTest, RemoveCounterAllRespectsIsRemembered)
{
    startGame();
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *stripped = put(players[0], "Test Bear", ZoneNames::EXILE);
    kept->setCounter(kept->counterIdForType("TIME"), 2);
    stripped->setCounter(stripped->counterIdForType("TIME"), 3);
    Server_Card *spell = cast(players[0], "Test Alaundo");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // ChooseCard prompts for which exiled card to remember; pick the first one (kept).
    if (game->getPendingResolve() != nullptr) {
        Command_PromptResponse ans;
        ans.set_prompt_id(game->getPendingResolve()->promptId);
        ans.add_option(0);
        ResponseContainer rc(0);
        GameEventStorage ansGes;
        ASSERT_EQ(players[0]->cmdPromptResponse(ans, rc, ansGes), Response::RespOk) << refusalOf(ansGes).toStdString();
    }
    EXPECT_EQ(countOf(kept, "TIME") + countOf(stripped, "TIME"), 4)
        << "kept=" << countOf(kept, "TIME") << " stripped=" << countOf(stripped, "TIME");
    EXPECT_NE(countOf(kept, "TIME"), countOf(stripped, "TIME") - 1);
}

TEST_F(CounterDefinedTest, RemoveCounterAllYouOwnIgnoresAnOpponentsExile)
{
    startGame();
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *stripped = put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::EXILE);
    kept->setCounter(kept->counterIdForType("TIME"), 2);
    stripped->setCounter(stripped->counterIdForType("TIME"), 3);
    theirs->setCounter(theirs->counterIdForType("TIME"), 5);
    Server_Card *spell = cast(players[0], "Test Alaundo");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    if (game->getPendingResolve() != nullptr) {
        Command_PromptResponse ans;
        ans.set_prompt_id(game->getPendingResolve()->promptId);
        ans.add_option(0);
        ResponseContainer rc(0);
        GameEventStorage ansGes;
        ASSERT_EQ(players[0]->cmdPromptResponse(ans, rc, ansGes), Response::RespOk) << refusalOf(ansGes).toStdString();
    }
    EXPECT_EQ(countOf(theirs, "TIME"), 5) << "an opponent's exiled card is not YouOwn";
    EXPECT_EQ(countOf(kept, "TIME") + countOf(stripped, "TIME"), 4)
        << "kept=" << countOf(kept, "TIME") << " stripped=" << countOf(stripped, "TIME");
}

TEST_F(CounterDefinedTest, EachFromSourceReadsTheLastKnownCountersOfADeadCreature)
{
    startGame();
    Server_Card *dying = put(players[0], "Test Bequeather", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], dying, "P1P1", 2);
    setCounter(players[0], dying, "charge", 1);
    // Through the full command path, which is what offers triggers after the command.
    GameCommand command;
    Command_MoveCard *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(dying->getId());
    move->set_target_player_id(players[0]->getPlayerId());
    move->set_target_zone(ZoneNames::GRAVE);
    ResponseContainer rc(0);
    GameEventStorage moved;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, moved), Response::RespOk);
    ASSERT_EQ(offeredTriggers(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offeredTriggers(players[0]).first(), ges), Response::RespOk);
    EXPECT_EQ(countOf(bear, "P1P1"), 2) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "charge"), 1);
}
