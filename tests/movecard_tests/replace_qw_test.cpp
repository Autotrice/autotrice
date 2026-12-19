/** @file replace_qw_test.cpp
 *  @brief REPLACE-QW real-card scenarios: Game Trail (reveal or enter tapped), Hardened Scales and Pir (one more
 *         counter, every kind), with undo.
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
    // Real Forge scripts (abilities verbatim).
    {"gametrail",
     "Name:Game Trail\nManaCost:no cost\nTypes:Land\n"
     "A:AB$ Mana | Cost$ T | Produced$ Combo R G | SpellDescription$ Add {R} or {G}.\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | "
     "ReplacementResult$ Updated | Description$ As CARDNAME enters, you may reveal a Mountain or Forest card "
     "from your hand. If you don't, CARDNAME enters tapped.\n"
     "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ Reveal<1/Mountain;Forest/Mountain or Forest> "
     "| UnlessPayer$ You | StackDescription$ enters tapped.\n"},
    {"hardenedscales",
     "Name:Hardened Scales\nManaCost:G\nTypes:Enchantment\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
     "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters | Description$ If one or more +1/+1 counters "
     "would be put on a creature you control, that many plus one +1/+1 counters are put on it instead.\n"
     "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
     "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"pir",
     "Name:Pir, Imaginative Rascal\nManaCost:2 G\nTypes:Legendary Creature Human\nPT:1/1\n"
     "K:Partner with:Toothy, Imaginary Friend:Toothy\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YourTeamCtrl+inZoneBattlefield | "
     "ReplaceWith$ AddOneMoreCounters | Description$ If one or more counters would be put on a permanent your team "
     "controls, that many plus one of each of those kinds of counters are put on that permanent instead.\n"
     "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X\n"
     "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"docsamson",
     "Name:Doc Samson, Super Psychiatrist\nManaCost:4 G\nTypes:Legendary Creature Gamma Doctor Hero\nPT:3/6\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | ValidObject$ "
     "Permanent.YouCtrl+inZoneBattlefield | ReplaceWith$ AddOneMoreCounters | Description$ If you would put one or "
     "more counters on a permanent you control, put that many plus one of each of those kinds of counters on that "
     "permanent instead.\n"
     "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X\n"
     "A:AB$ Mana | Cost$ T | Produced$ Any | Amount$ Y | SpellDescription$ Add X mana of any one color, where X is "
     "NICKNAME's power.\n"
     "SVar:X:ReplaceCount$CounterNum/Plus.1\nSVar:Y:Count$CardPower\n"},
    {"windingconstrictor",
     "Name:Winding Constrictor\nManaCost:B G\nTypes:Creature Snake\nPT:2/3\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Artifact.YouCtrl+inZoneBattlefield,"
     "Creature.YouCtrl+inZoneBattlefield | ReplaceWith$ AddOneMoreCounters | Description$ If one or more counters "
     "would be put on an artifact or creature you control, that many plus one of each of those kinds of counters are "
     "put on that permanent instead.\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ AddOneMoreCounters | "
     "Description$ If you would get one or more counters, you get that many plus one of each of those kinds of "
     "counters instead.\n"
     "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X\n"
     "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"laezel",
     "Name:Lae'zel, Vlaakith's Champion\nManaCost:2 W\nTypes:Legendary Creature Gith Warrior\nPT:3/3\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | ValidObject$ "
     "Creature.YouCtrl+inZoneBattlefield,Planeswalker.YouCtrl+inZoneBattlefield,You | ReplaceWith$ "
     "AddOneMoreCounters | Description$ If you would put one or more counters on a creature or planeswalker you "
     "control or on yourself, put that many plus one of each of those kinds of counters on that permanent or player "
     "instead.\n"
     "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X\n"
     "SVar:X:ReplaceCount$CounterNum/Plus.1\nK:Choose a Background\n"},
    {"vorinclex", "Name:Test Vorinclex\nManaCost:3 G G\nTypes:Legendary Creature Praetor\nPT:6/6\n"
                  "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | ValidObject$ "
                  "Permanent.inZoneBattlefield,Player | ReplaceWith$ DoubleCounters\n"
                  "SVar:DoubleCounters:DB$ ReplaceCounter | ValidSource$ You | Amount$ X\n"
                  "SVar:X:ReplaceCount$CounterNum/Twice\n"
                  "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ Opponent | ValidObject$ "
                  "Permanent.inZoneBattlefield,Player | ReplaceWith$ HalfCounters\n"
                  "SVar:HalfCounters:DB$ ReplaceCounter | ValidSource$ Opponent | Amount$ Y\n"
                  "SVar:Y:ReplaceCount$CounterNum/HalfDown\n"},
    {"minusspell", "Name:Test Minusspell\nManaCost:B\nTypes:Instant\n"
                   "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ M1M1 | CounterNum$ 1\n"},
    {"expspell", "Name:Test Expspell\nManaCost:G\nTypes:Instant\n"
                 "A:SP$ PutCounter | Defined$ You | CounterType$ EXPERIENCE | CounterNum$ 1\n"},
    {"plusspell", "Name:Test Plusspell\nManaCost:G\nTypes:Instant\n"
                  "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"chargespell", "Name:Test Chargespell\nManaCost:G\nTypes:Instant\n"
                    "A:SP$ PutCounter | ValidTgts$ Permanent | CounterType$ CHARGE | CounterNum$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Game Trail", "Hardened Scales", "Pir, Imaginative Rascal", "Test Plusspell",
                             "Test Plusspell", "Test Chargespell", "Forest", "Doc Samson, Super Psychiatrist",
                             "Winding Constrictor", "Lae'zel, Vlaakith's Champion", "Test Vorinclex", "Test Minusspell",
                             "Test Minusspell", "Test Expspell", "Test Expspell"}) {
        deck.addCard(name, "main");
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

class ReplaceQwTest : public ::testing::Test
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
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

    /// REPLACE-QW-2: casts @p spellName for @p caster aimed at @p target (or untargeted when null) and resolves it.
    static void castAndResolve(Server_Player *caster, const char *spellName, Server_Card *target)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        if (target) {
            ASSERT_EQ(arrow(caster, spell, target), Response::RespOk);
        }
        GameEventStorage ges;
        ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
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

    static Response::ResponseCode
    answerAmounts(Server_Player *player, unsigned promptId, std::initializer_list<int> amounts, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int amount : amounts) {
            cmd.add_amount(amount);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Plays @p name from @p player's hand (drawing it first) as a client's Command_MoveCard would, so enters
    /// replacements apply; returns the card on the battlefield.
    Server_Card *play(Server_Player *player, const QString &name, GameEventStorage &ges)
    {
        Server_Card *card = nullptr;
        for (Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
            card = c->getName() == name ? c : card;
        }
        if (!card) {
            card = put(player, name, ZoneNames::HAND);
        }
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCards().last();
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

TEST_F(ReplaceQwTest, GameTrailRevealEntersUntapped)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_NE(forest, nullptr);
    GameEventStorage enterGes;
    Server_Card *trail = play(players[0], "Game Trail", enterGes);
    ASSERT_NE(trail, nullptr);
    ASSERT_EQ(trail->getName(), "Game Trail");
    EXPECT_FALSE(trail->getTapped()) << "waiting on the reveal prompt";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->enterTapUnlessReveal);
    const QList<PromptOption> options = game->getPendingResolve()->spec.options;
    ASSERT_EQ(options.size(), 2);
    EXPECT_TRUE(options[0].label.endsWith("Forest")) << options[0].label.toStdString();
    EXPECT_EQ(options.last().key, "decline");
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(trail->getTapped());
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::ENTERED_TAPPED).isEmpty());
    EXPECT_EQ(forest->getZone(), zone(players[0], ZoneNames::HAND)) << "revealing keeps the card in hand";
}

TEST_F(ReplaceQwTest, GameTrailDeclineOrNoRevealEntersTappedAndMovesBackClean)
{
    startGame();
    put(players[0], "Forest", ZoneNames::HAND);
    GameEventStorage enterGes;
    Server_Card *trail = play(players[0], "Game Trail", enterGes);
    ASSERT_EQ(trail->getName(), "Game Trail");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], pendingId(), {1}, ges), Response::RespOk);
    EXPECT_TRUE(trail->getTapped());
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::ENTERED_TAPPED).size(), 1);

    // Undo the land drop by hand (back to hand): the card is plain again and re-enters with a fresh choice.
    {
        CardToMove m;
        m.set_card_id(trail->getId());
        GameEventStorage back;
        ASSERT_EQ(players[0]->moveCard(back, zone(players[0], ZoneNames::TABLE), {&m},
                                       zone(players[0], ZoneNames::HAND), 0, 0),
                  Response::RespOk);
    }
    Server_Card *inHand = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::HAND)->getCards()) {
        inHand = c->getName() == "Game Trail" ? c : inHand;
    }
    ASSERT_NE(inHand, nullptr);
    EXPECT_FALSE(inHand->getTapped());

    // No Mountain or Forest in hand: enters tapped without a prompt.
    for (Server_Card *c : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (c->getName() == "Forest") {
            CardToMove m;
            m.set_card_id(c->getId());
            GameEventStorage g;
            ASSERT_EQ(players[0]->moveCard(g, zone(players[0], ZoneNames::HAND), {&m},
                                           zone(players[0], ZoneNames::GRAVE), 0, 0),
                      Response::RespOk);
        }
    }
    GameEventStorage noRevealGes;
    trail = play(players[0], "Game Trail", noRevealGes);
    ASSERT_EQ(trail->getName(), "Game Trail");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(trail->getTapped());
    EXPECT_EQ(noticesOf(noRevealGes, Event_GameLogNotice::ENTERED_TAPPED).size(), 1);
}

TEST_F(ReplaceQwTest, HardenedScalesAddsOneMoreAndUndoes)
{
    startGame();
    put(players[0], "Hardened Scales", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Plusspell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);

    // Another player's creature gets the plain amount.
    Server_Card *spell2 = put(players[0], "Test Plusspell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell2, theirs), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(countOf(theirs, "+1/+1"), 2);
}

TEST_F(ReplaceQwTest, PirAddsOneMoreOfEveryKindAndUndoes)
{
    startGame();
    Server_Card *pir = put(players[0], "Pir, Imaginative Rascal", ZoneNames::TABLE);
    ASSERT_NE(pir, nullptr);
    Server_Card *spell = put(players[0], "Test Chargespell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, pir), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(pir, "charge"), 2) << "a CHARGE counter gets one more too: no ValidCounterType means every kind";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(pir, "charge"), 0);
}

TEST_F(ReplaceQwTest, PirIgnoresOpponentsPermanents)
{
    startGame();
    put(players[0], "Pir, Imaginative Rascal", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Plusspell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(theirs, "+1/+1"), 2);
}

TEST_F(ReplaceQwTest, AutomationOffAddsNothingAndPromptsNothing)
{
    startGame(false);
    put(players[0], "Hardened Scales", ZoneNames::TABLE);
    put(players[0], "Pir, Imaginative Rascal", ZoneNames::TABLE);
    put(players[0], "Doc Samson, Super Psychiatrist", ZoneNames::TABLE);
    put(players[0], "Winding Constrictor", ZoneNames::TABLE);
    put(players[0], "Forest", ZoneNames::HAND);
    GameEventStorage offGes;
    Server_Card *trail = play(players[0], "Game Trail", offGes);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(trail->getTapped());
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], bear, "+1/+1", 2);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
}

/// REPLACE-QW-2: the player's counter called @p name (case-insensitive), 0 when they have none.
int playerCounter(const Server_Player *player, const QString &name)
{
    for (const Server_Counter *counter : player->getCounters()) {
        if (counter->getName().compare(name, Qt::CaseInsensitive) == 0) {
            return counter->getCount();
        }
    }
    return 0;
}

TEST_F(ReplaceQwTest, DocSamsonAddsOneMoreOnlyForCountersYouPut)
{
    startGame();
    put(players[0], "Doc Samson, Super Psychiatrist", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    castAndResolve(players[0], "Test Plusspell", bear);
    EXPECT_EQ(countOf(bear, "+1/+1"), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);

    // ValidSource$ You: an opponent's -1/-1 counter on your creature gets no extra one.
    castAndResolve(players[1], "Test Minusspell", bear);
    EXPECT_EQ(countOf(bear, "-1/-1"), 1);
    // Your counters on an opponent's creature get the plain amount.
    castAndResolve(players[0], "Test Plusspell", theirs);
    EXPECT_EQ(countOf(theirs, "+1/+1"), 2);
}

TEST_F(ReplaceQwTest, WindingConstrictorCardsAndPlayerCounters)
{
    startGame();
    put(players[0], "Winding Constrictor", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    // An opponent's counters on their own creature: not yours, no extra.
    castAndResolve(players[1], "Test Minusspell", theirs);
    EXPECT_EQ(countOf(theirs, "-1/-1"), 1);
    // The card line has no ValidSource: any player's counters on your permanent get one more.
    castAndResolve(players[1], "Test Minusspell", bear);
    EXPECT_EQ(countOf(bear, "-1/-1"), 2);

    // ValidPlayer$ You: counters on you get one more, and undo takes them all off.
    castAndResolve(players[0], "Test Expspell", nullptr);
    EXPECT_EQ(playerCounter(players[0], "experience"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(playerCounter(players[0], "experience"), 0);
    castAndResolve(players[1], "Test Expspell", nullptr);
    EXPECT_EQ(playerCounter(players[1], "experience"), 1);
}

TEST_F(ReplaceQwTest, LaezelAddsOneMoreOnYourCreaturesAndYou)
{
    startGame();
    put(players[0], "Lae'zel, Vlaakith's Champion", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    castAndResolve(players[0], "Test Plusspell", bear);
    EXPECT_EQ(countOf(bear, "+1/+1"), 3);
    castAndResolve(players[0], "Test Expspell", nullptr);
    EXPECT_EQ(playerCounter(players[0], "experience"), 2);
    castAndResolve(players[1], "Test Expspell", nullptr);
    EXPECT_EQ(playerCounter(players[1], "experience"), 1);
    castAndResolve(players[1], "Test Minusspell", bear);
    EXPECT_EQ(countOf(bear, "-1/-1"), 1) << "ValidSource$ You: an opponent's counters get no extra";
}

TEST_F(ReplaceQwTest, VorinclexDoublesYourCountersAndHalvesOpponents)
{
    startGame();
    put(players[0], "Test Vorinclex", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    // You put counters: twice as many.
    castAndResolve(players[0], "Test Plusspell", mine);
    EXPECT_EQ(countOf(mine, "+1/+1"), 4);
    // An opponent puts counters: half, rounded down.
    castAndResolve(players[1], "Test Plusspell", theirs);
    EXPECT_EQ(countOf(theirs, "+1/+1"), 1);
    // Your counters on an opponent's permanent still double (ValidObject$ Permanent).
    castAndResolve(players[0], "Test Plusspell", theirs);
    EXPECT_EQ(countOf(theirs, "+1/+1"), 5);
    // Player counters: yours double, an opponent's halve.
    castAndResolve(players[0], "Test Expspell", nullptr);
    EXPECT_EQ(playerCounter(players[0], "experience"), 2);
    castAndResolve(players[1], "Test Expspell", nullptr);
    EXPECT_EQ(playerCounter(players[1], "experience"), 0);
}

} // namespace
