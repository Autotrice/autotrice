/** @file replacement_choice_test.cpp
 *  @brief F2-5: when several replacement effects apply to one event and the order changes the result, the affected
 *         player is asked (CR 616.1) before anything changes.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    int getPromptTimeoutSeconds() const override
    {
        return 1;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"madman", "Name:Test Madman\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\nK:Madness:B\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Permanent\n"},
    {"wrath", "Name:Test Wrath\nManaCost:2 W W\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
    {"discarder", "Name:Test Discarder\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n"},
    {"ripa", "Name:Test Rip A\nManaCost:1 W\nTypes:Enchantment\n"
             "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card | "
             "ReplaceWith$ Exile | Description$ exile\n"
             "SVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"hander", "Name:Test Hander\nManaCost:2 U\nTypes:Enchantment\n"
               "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
               "ReplaceWith$ ToHand | Description$ hand\n"
               "SVar:ToHand:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Hand | Defined$ ReplacedCard\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Discarded | ValidCard$ Creature | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"hander2", "Name:Test Hander Two\nManaCost:2 U\nTypes:Enchantment\n"
                "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
                "ReplaceWith$ ToHand | Description$ hand\n"
                "SVar:ToHand:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Hand | Defined$ ReplacedCard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Bear", "Test Madman", "Test Doom", "Test Wrath", "Test Discarder", "Test Rip A",
                                 "Test Hander", "Test Hander Two", "Test Watcher"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ReplacementChoiceTest : public ::testing::Test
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

    void addShield(int playerId, int cardId, int amount)
    {
        EndOfTurnBuff shield;
        shield.targetPlayerId = playerId;
        shield.targetCardId = cardId;
        shield.preventAmount = amount;
        shield.sourceName = "Test Ward";
        game->addEotBuffs({shield});
    }
    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }
    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};


} // namespace

namespace
{
Response::ResponseCode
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

/// The prompt a resolve opened: the full one for the responder, or (toOthers) the stripped one everyone else sees.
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

/// The index of the option whose label contains @p part, or 99.
unsigned optionWith(const Event_PromptRequest &req, const char *part)
{
    for (int i = 0; i < req.prompt().options_size(); ++i) {
        if (QString::fromStdString(req.prompt().options(i).label()).contains(QLatin1String(part), Qt::CaseInsensitive)) {
            return unsigned(i);
        }
    }
    return 99;
}

void emptyHand(Server_Player *player)
{
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
    for (Server_Card *c : hand->getCards()) {
        CardToMove move;
        move.set_card_id(c->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, hand, {&move}, grave, 0, 0), Response::RespOk);
    }
}
} // namespace

TEST_F(ReplacementChoiceTest, OwnerPicksExileOrHand)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Hander", ZoneNames::TABLE);
    put(players[2], "Test Rip A", ZoneNames::TABLE);
    const int hand = count(players[1], ZoneNames::HAND, "Test Bear");
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().options_size(), 2);
    EXPECT_EQ(req.prompt().responder_player_id(), players[1]->getPlayerId()); // the permanent's controller
    EXPECT_NE(optionWith(req, "exile"), 99u);
    EXPECT_NE(optionWith(req, "hand"), 99u);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1); // nothing moved yet
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], req.prompt().prompt_id(), {optionWith(req, "hand")}, done), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), hand + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // one unit
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), hand);
}

TEST_F(ReplacementChoiceTest, ChoosingExileExilesAndUndoesAsOneUnit)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Hander", ZoneNames::TABLE);
    put(players[2], "Test Rip A", ZoneNames::TABLE);
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest req = requestOf(ges);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], req.prompt().prompt_id(), {optionWith(req, "exile")}, done), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
}

TEST_F(ReplacementChoiceTest, EqualResultsDoNotAsk)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Hander", ZoneNames::TABLE);
    put(players[2], "Test Hander Two", ZoneNames::TABLE);
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
}

TEST_F(ReplacementChoiceTest, OnlyTheAffectedPlayerIsAsked)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Hander", ZoneNames::TABLE);
    put(players[2], "Test Rip A", ZoneNames::TABLE);
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    GameEventStorage wrong;
    EXPECT_NE(answer(players[0], req.prompt().prompt_id(), {0}, wrong), Response::RespOk); // not the caster
    EXPECT_NE(answer(players[2], req.prompt().prompt_id(), {0}, wrong), Response::RespOk); // not a third player
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ReplacementChoiceTest, TimeoutChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Hander", ZoneNames::TABLE);
    put(players[2], "Test Rip A", ZoneNames::TABLE);
    const int hand = count(players[1], ZoneNames::HAND, "Test Bear");
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 5; ++i) {
        QMetaObject::invokeMethod(game, "pingClockTimeout", Qt::DirectConnection);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), hand);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Doom"), 1); // still on the stack
}

TEST_F(ReplacementChoiceTest, MadnessAgainstRestInPeace)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Madman", ZoneNames::HAND);
    put(players[2], "Test Rip A", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Discarder", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().options_size(), 2);
    EXPECT_EQ(req.prompt().responder_player_id(), players[0]->getPlayerId()); // the card's owner
    // The card is hidden in its owner's hand: everyone else sees neither its name nor the options.
    const Event_PromptRequest others = requestOf(ges, true);
    EXPECT_EQ(others.prompt().options_size(), 0);
    EXPECT_FALSE(QString::fromStdString(others.prompt().text()).contains(QLatin1String("Madman")));
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Madman"), 1); // nothing moved yet
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {optionWith(req, "madness")}, done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Madman"), 0);
    ASSERT_EQ(count(players[0], ZoneNames::EXILE, "Test Madman"), 1);
    int pending = 0; // the spell itself is exiled too (Rest in Peace); only the discarded card waits on madness
    for (Server_Card *c : players[0]->getZones().value(ZoneNames::EXILE)->getCards()) {
        pending += c->getName() == QLatin1String("Test Madman") && c->getMadness() == Server_Card::MadnessPending;
    }
    EXPECT_EQ(pending, 1);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->madness); // the owner is asked whether to cast it
}

TEST_F(ReplacementChoiceTest, RestInPeaceOverMadnessExilesWithoutAsking)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Madman", ZoneNames::HAND);
    put(players[2], "Test Rip A", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Discarder", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest req = requestOf(ges);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {unsigned(1 - optionWith(req, "madness"))}, done),
              Response::RespOk);
    ASSERT_EQ(count(players[0], ZoneNames::EXILE, "Test Madman"), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::EXILE)->getCards().first()->getMadness(),
              Server_Card::MadnessNone);
    EXPECT_EQ(game->getPendingResolve(), nullptr); // no madness question follows
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Madman"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Madman"), 0);
}

TEST_F(ReplacementChoiceTest, TwoChoosersAreAskedActivePlayerFirst)
{
    startGame();
    game->setActivePlayer(players[2]->getPlayerId());
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Hander", ZoneNames::TABLE);
    put(players[1], "Test Rip A", ZoneNames::TABLE);
    Server_Card *wrath = put(players[0], "Test Wrath", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], wrath, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_EQ(first.prompt().options_size(), 2);
    EXPECT_EQ(first.prompt().responder_player_id(), players[2]->getPlayerId()); // the active player
    GameEventStorage g2;
    ASSERT_EQ(answer(players[2], first.prompt().prompt_id(), {optionWith(first, "exile")}, g2), Response::RespOk);
    const Event_PromptRequest second = requestOf(g2);
    ASSERT_EQ(second.prompt().options_size(), 2);
    EXPECT_EQ(second.prompt().responder_player_id(), players[0]->getPlayerId());
    GameEventStorage g3;
    ASSERT_EQ(answer(players[0], second.prompt().prompt_id(), {optionWith(second, "hand")}, g3), Response::RespOk);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ReplacementChoiceTest, ADiscardExiledInsteadStillTriggersDiscardWatchers)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Madman", ZoneNames::HAND);
    put(players[0], "Test Watcher", ZoneNames::TABLE);
    put(players[2], "Test Rip A", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Discarder", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest req = requestOf(ges);
    GameEventStorage done;
    // Through the command wrapper, which is what offers the triggers the answer's resolve noted.
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(req.prompt().prompt_id());
    cmd->add_option(unsigned(1 - optionWith(req, "madness")));
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->processGameCommand(command, rc, done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Madman"), 1);
    int offered = 0;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offered += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offered, 1);
}
