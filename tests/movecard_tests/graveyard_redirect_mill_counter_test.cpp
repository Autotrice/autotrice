/** @file graveyard_redirect_mill_counter_test.cpp
 *  @brief Mill and Counter honour graveyard redirects (the Rest in Peace shape) through
 *         effectsupport::moveVerdict. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
    int getPromptTimeoutSeconds() const override
    {
        return 3;
    }
};

const char *kScripts[][2] = {
    {"counterspell", "Name:Test Counterspell\nManaCost:U U\nTypes:Instant\n"
                     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card\n"},
    {"insight", "Name:Test Insight\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"churn", "Name:Test Churn\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Mill | ValidTgts$ Player | NumCards$ 2\n"},
    {"voidstone",
     "Name:Test Voidstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Exiled\n"
     "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"handstone",
     "Name:Test Handstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Moved\n"
     "SVar:Moved:DB$ ChangeZone | Origin$ All | Destination$ Hand | Defined$ ReplacedCard\n"},
    {"sinkstone",
     "Name:Test Sinkstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Land | Destination$ Graveyard | ReplaceWith$ Moved\n"
     "SVar:Moved:DB$ ChangeZone | Origin$ All | Destination$ Library | LibraryPosition$ -1 | Defined$ ReplacedCard\n"},
    {"topstone",
     "Name:Test Topstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Land | Destination$ Graveyard | ReplaceWith$ Moved\n"
     "SVar:Moved:DB$ ChangeZone | Origin$ All | Destination$ Library | LibraryPosition$ 0 | Defined$ ReplacedCard\n"},
    {"tally", "Name:Test Tally\nManaCost:U\nTypes:Sorcery\n"
              "A:SP$ Mill | NumCards$ 2 | Defined$ You | RememberMilled$ True | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    {"dredger", "Name:Test Dredger\nManaCost:U\nTypes:Sorcery\n"
                "A:SP$ Mill | NumCards$ 2 | Defined$ You | RememberMilled$ True | SubAbility$ DBReturn\n"
                "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Hand\n"},
    {"forest", "Name:Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
    {"sievestone",
     "Name:Test Sievestone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Sorcery | Destination$ Graveyard | ReplaceWith$ Exiled\n"
     "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"relic", "Name:Test Relic\nManaCost:2\nTypes:Artifact\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Permanent\n"},
    {"binspell", "Name:Test Bin\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | Destination$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Insight", "Test Counterspell", "Test Churn", "Test Voidstone", "Test Sievestone",
                             "Test Handstone", "Test Sinkstone", "Test Topstone", "Test Tally", "Test Dredger",
                             "Test Bear", "Test Relic", "Test Doom", "Test Doom", "Test Bin"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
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
    const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
    return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
}

class RedirectMillCounterTest : public ::testing::Test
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

    void startGame(bool automate = true, bool commander = false)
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

    /// Moves @p n cards from every library to its hand (hands start empty).
    void dealForests(int n)
    {
        for (Server_Player *player : players) {
            for (int i = 0; i < n; ++i) {
                CardToMove move;
                move.set_card_id(0); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(
                    player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                    Response::RespOk);
            }
        }
    }

    /// Moves the first card called @p name from wherever it is in hand or library to @p to.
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// @p player draws an arrow from @p spell on a stack to @p target, a card or a player.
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

    static void clearArrows(Server_Player *player)
    {
        const auto arrows = player->getArrows();
        for (Server_Arrow *a : arrows) {
            Command_DeleteArrow del;
            del.set_arrow_id(a->getId());
            ResponseContainer rc(0);
            GameEventStorage g;
            player->cmdDeleteArrow(del, rc, g);
        }
    }

    /// Moves @p card from @p from's battlefield to @p to's, which leaves "Owner: <from>" in its annotation.
    static void steal(Server_Player *from, Server_Card *card, Server_Player *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(from->moveCard(ges, zone(from, ZoneNames::TABLE), {&move}, zone(to, ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Asks for @p card's valid targets as @p player. @p out is filled when the command succeeds.
    static Response::ResponseCode
    query(Server_Player *player, const Server_Card *card, Response_ValidTargets &out, const char *zoneName = nullptr)
    {
        Command_QueryValidTargets cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        if (zoneName) {
            cmd.set_zone(zoneName);
        }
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
        EXPECT_TRUE(ges.getGameEventList().isEmpty()) << "a query must not queue game events";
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

    static bool hasPlayer(const Response_ValidTargets &r, const Server_Player *player)
    {
        for (int id : r.legal_player_ids()) {
            if (id == player->getPlayerId()) {
                return true;
            }
        }
        return false;
    }

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges,
                                         bool cancel = false)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.set_cancel(cancel);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Resolves @p spell and returns the id of the prompt it opened (0 if none opened).
    unsigned resolveToPrompt(Server_Player *player, Server_Card *spell)
    {
        GameEventStorage ges;
        EXPECT_EQ(resolve(player, spell, ges), Response::RespOk);
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static void setCounter(Server_Player *player, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }
};

TEST_F(RedirectMillCounterTest, CounterspellWithARedirectSendsTheSpellToExileAndUndoReturnsIt)
{
    startGame();
    put(players[2], "Test Voidstone", ZoneNames::TABLE);
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *counter = put(players[0], "Test Counterspell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], counter, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], counter, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Insight"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Insight"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::SPELL_COUNTERED).size(), 1);
    EXPECT_GE(noticesOf(ges, Event_GameLogNotice::GRAVEYARD_REDIRECTED).size(), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Insight"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Insight"), 1);
}

TEST_F(RedirectMillCounterTest, CounterspellWithoutARedirectStillUsesTheGraveyard)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *counter = put(players[0], "Test Counterspell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], counter, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], counter, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Insight"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::GRAVEYARD_REDIRECTED).size(), 0);
}

QStringList libraryOf(Server_Player *player)
{
    QStringList names;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        names.append(card->getName());
    }
    return names;
}

TEST_F(RedirectMillCounterTest, MillWithARedirectExilesTheCardsAndUndoReturnsThemInOrder)
{
    startGame();
    put(players[2], "Test Voidstone", ZoneNames::TABLE);
    const QStringList before = libraryOf(players[1]);
    Server_Card *spell = put(players[0], "Test Churn", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(libraryOf(players[1]), before.mid(2));
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 2);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(libraryOf(players[1]), before);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
}

TEST_F(RedirectMillCounterTest, MillSplitBetweenExileAndGraveyardUndoesInOrder)
{
    startGame();
    put(players[2], "Test Sievestone", ZoneNames::TABLE);
    // Library top: a Forest, then the sorcery.
    for (const char *name : {"Test Insight", "Forest"}) {
        Server_Card *card = put(players[1], name, ZoneNames::HAND);
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage g;
        ASSERT_EQ(players[1]->moveCard(g, zone(players[1], ZoneNames::HAND), {&move}, zone(players[1], ZoneNames::DECK),
                                       0, 0),
                  Response::RespOk);
    }
    const QStringList before = libraryOf(players[1]);
    ASSERT_EQ(before.mid(0, 2), QStringList({"Forest", "Test Insight"}));
    Server_Card *spell = put(players[0], "Test Churn", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Forest"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Insight"), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(libraryOf(players[1]), before);
}

TEST_F(RedirectMillCounterTest, MillGoesThroughWhenTwoEqualRedirectsApply)
{
    startGame();
    put(players[2], "Test Voidstone", ZoneNames::TABLE);
    put(players[1], "Test Voidstone", ZoneNames::TABLE);
    const int size = count(players[1], ZoneNames::DECK);
    Server_Card *spell = put(players[0], "Test Churn", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    // F2-2: both lines exile, so the order makes no difference and the mill goes ahead.
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::DECK), size - 2);
}

TEST_F(RedirectMillCounterTest, MillWithoutARedirectStillFillsTheGraveyard)
{
    startGame();
    const int size = count(players[1], ZoneNames::DECK);
    Server_Card *spell = put(players[0], "Test Churn", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::DECK), size - 2);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 2);
}

TEST_F(RedirectMillCounterTest, MillRedirectedToHandStaysUnnamedAndUndoes)
{
    startGame();
    put(players[2], "Test Handstone", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Churn", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const QStringList before = libraryOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(libraryOf(players[1]), before.mid(2));
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 2);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    for (const auto &notice : noticesOf(ges, Event_GameLogNotice::GRAVEYARD_REDIRECTED)) {
        if (notice.value() == 2) {
            EXPECT_TRUE(notice.reason().empty());
        }
    }
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(libraryOf(players[1]), before);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 0);
}

/// Puts two Forests on top of @p player's library, taking them from its bottom end.
void stackForests(Server_Player *player)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    for (int moved = 0; moved < 2; ++moved) {
        int at = int(deck->getCards().size()) - 1;
        while (at > 1 && deck->getCards().at(at)->getName() != "Forest") {
            --at;
        }
        CardToMove move;
        move.set_card_id(at);
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
    }
}

TEST_F(RedirectMillCounterTest, MillRedirectedToTheLibraryBottomUndoesInOrder)
{
    startGame();
    put(players[2], "Test Sinkstone", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Churn", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    stackForests(players[1]);
    const QStringList before = libraryOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(libraryOf(players[1]), before.mid(2) + before.mid(0, 2));
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(libraryOf(players[1]), before);
}

TEST_F(RedirectMillCounterTest, MillRedirectedToTheLibraryTopIsLeftToThePlayer)
{
    startGame();
    put(players[2], "Test Topstone", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Churn", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    stackForests(players[1]);
    const QStringList before = libraryOf(players[1]);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(refusalOf(ges).indexOf("Test Topstone"), -1);
    EXPECT_EQ(libraryOf(players[1]), before);
}

TEST_F(RedirectMillCounterTest, RememberMilledCountsCardsRedirectedToExile)
{
    startGame();
    put(players[2], "Test Voidstone", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Tally", ZoneNames::STACK);
    const int start = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), start + 2);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[0]), start);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
}

TEST_F(RedirectMillCounterTest, RememberMilledForgetsCardsRedirectedToAHiddenZone)
{
    startGame();
    put(players[2], "Test Handstone", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Tally", ZoneNames::STACK);
    const int start = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), start);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), 3); // the two milled cards and the spell
}

TEST_F(RedirectMillCounterTest, RememberMilledIsLeftToThePlayerWhenALaterLinkWouldLookInTheGraveyard)
{
    startGame();
    put(players[2], "Test Voidstone", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Dredger", ZoneNames::STACK);
    const int size = count(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), size);
}

TEST_F(RedirectMillCounterTest, FinalityCounterExilesDestroyedCreatureAndNonCreatureAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *relic = put(players[1], "Test Relic", ZoneNames::TABLE);
    setCounter(players[1], bear, "finality", 1);
    setCounter(players[1], relic, "finality", 1);

    Server_Card *doom1 = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom1, bear), Response::RespOk);
    GameEventStorage ges1;
    ASSERT_EQ(resolve(players[0], doom1, ges1), Response::RespOk) << refusalOf(ges1).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);

    Server_Card *doom2 = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom2, relic), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], doom2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Relic"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Relic"), 1)
        << "CR 122.1h finality applies to any permanent leaving battlefield for a graveyard";
    GameEventStorage undo2;
    ASSERT_EQ(undoResolve(players[0], undo2), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Relic"), 1);
}

namespace
{
Event_PromptRequest promptOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

unsigned optionWith(const Event_PromptRequest &req, const char *part)
{
    for (int i = 0; i < req.prompt().options_size(); ++i) {
        if (QString::fromStdString(req.prompt().options(i).label())
                .contains(QLatin1String(part), Qt::CaseInsensitive)) {
            return unsigned(i);
        }
    }
    return 99;
}
} // namespace

// CR 616.1: the affected permanent's controller picks which replacement applies first. The finality counter
// (exile instead) and the competing hand replacement give different results, so the server asks.
TEST_F(RedirectMillCounterTest, FinalityCounterWithCompetingNonExileRedirectAsksThePlayer)
{
    for (const char *choice : {"exile", "hand"}) {
        SCOPED_TRACE(choice);
        startGame();
        put(players[2], "Test Handstone", ZoneNames::TABLE);
        Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
        setCounter(players[1], bear, "finality", 1);
        const int hand = count(players[1], ZoneNames::HAND, "Test Bear");

        Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
        const Event_PromptRequest req = promptOf(ges);
        ASSERT_EQ(req.prompt().options_size(), 2);
        EXPECT_EQ(req.prompt().responder_player_id(), players[1]->getPlayerId());
        ASSERT_NE(optionWith(req, "exile"), 99u);
        ASSERT_NE(optionWith(req, "hand"), 99u);
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1); // nothing moved before the answer

        GameEventStorage done;
        ASSERT_EQ(answer(players[1], req.prompt().prompt_id(), {optionWith(req, choice)}, done), Response::RespOk);
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
        EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
        const bool exile = QString(choice) == "exile";
        EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), exile ? 1 : 0);
        EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), exile ? hand : hand + 1);

        GameEventStorage undo; // one step undoes the destroy and the chosen replacement
        ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
        EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
        EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), hand);
        delete game;
        game = nullptr;
    }
}

TEST_F(RedirectMillCounterTest, FinalityCounterBlocksDirectBattlefieldToGraveyardChangeZone)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "finality", 1);

    Server_Card *bin = put(players[0], "Test Bin", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bin, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], bin, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
}

} // namespace
