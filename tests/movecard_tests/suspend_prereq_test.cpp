/** @file suspend_prereq_test.cpp
 *  @brief SUSPEND prerequisites: a ChangeZone of `Defined$ Self` out of the hand with `WithCountersType$` /
 *         `WithCountersAmount$` (exile with counters), and `Play | Defined$ Self` casting the source card from exile.
 *         Made-up cards in Forge syntax, run as activated abilities from the hand and from exile.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"suspender", "Name:Test Suspender\nManaCost:2\nTypes:Creature Test\nPT:1/1\n"
                  "A:AB$ ChangeZone | Cost$ 0 | ActivationZone$ Hand | Defined$ Self | Origin$ Hand | Destination$ Exile | "
                  "WithCountersType$ TIME | WithCountersAmount$ 3\n"},
    {"badsuspender", "Name:Test Bad Suspender\nManaCost:2\nTypes:Creature Test\nPT:1/1\n"
                     "A:AB$ ChangeZone | Cost$ 0 | ActivationZone$ Hand | Defined$ Self | Origin$ Hand | Destination$ Exile | "
                     "WithCountersType$ TIME | WithCountersAmount$ X\n"},
    {"caster", "Name:Test Caster\nManaCost:3\nTypes:Creature Test\nPT:2/2\n"
               "A:AB$ Play | Cost$ 0 | ActivationZone$ Exile | Defined$ Self | WithoutManaCost$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Suspender", "Test Caster", "Test Bad Suspender"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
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

class SuspendPrereqBase : public ::testing::Test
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
        server.library.addTokenScript("rg_a_heartwood",
                                      "Name:Heartwood\nManaCost:no cost\nColors:red,green\nTypes:Artifact Heartwood\n"
                                      "A:AB$ Mana | Cost$ T | Produced$ Combo R G | Amount$ 1 | SpellDescription$ Add "
                                      "{R} or {G}.\nOracle:{T}: Add {R} or {G}.\n");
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

    void startGame(bool automate = true)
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};



class SuspendPrereqTest : public SuspendPrereqBase
{
protected:
    /// Moves the first card called @p name from the library or hand into @p zoneName and returns it.
    Server_Card *pull(const QString &name, const char *zoneName)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                if (qstrcmp(from, zoneName) == 0) {
                    return cards[i];
                }
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move}, zone(players[0], zoneName), 0, 0),
                          Response::RespOk);
                return zone(players[0], zoneName)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode activate(Server_Card *card, const char *zoneName, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(zoneName);
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Response::ResponseCode resolveTop(GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(stackTop()->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undo(GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_Card *find(Server_CardZone *z, const QString &name)
    {
        for (Server_Card *c : z->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int timeCounters(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("TIME")));
    }
};

TEST_F(SuspendPrereqTest, HandSelfMoveToExileWithCounters)
{
    startGame();
    Server_Card *card = pull(QStringLiteral("Test Suspender"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, ZoneNames::HAND, ges), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolveTop(ges2), Response::RespOk)
        << reasonOf(ges2, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    EXPECT_EQ(find(zone(players[0], ZoneNames::HAND), QStringLiteral("Test Suspender")), nullptr);
    Server_Card *exiled = find(zone(players[0], ZoneNames::EXILE), QStringLiteral("Test Suspender"));
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(timeCounters(exiled), 3);
}

TEST_F(SuspendPrereqTest, UndoReturnsCardToHandWithoutCounters)
{
    startGame();
    Server_Card *card = pull(QStringLiteral("Test Suspender"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, ZoneNames::HAND, ges), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolveTop(ges2), Response::RespOk);
    GameEventStorage ges3;
    ASSERT_EQ(undo(ges3), Response::RespOk);
    Server_Card *back = find(zone(players[0], ZoneNames::HAND), QStringLiteral("Test Suspender"));
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(find(zone(players[0], ZoneNames::EXILE), QStringLiteral("Test Suspender")), nullptr);
    EXPECT_EQ(timeCounters(back), 0);
}

TEST_F(SuspendPrereqTest, CountersClearWhenTheCardLeavesExile)
{
    startGame();
    Server_Card *card = pull(QStringLiteral("Test Suspender"), ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, ZoneNames::HAND, ges), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolveTop(ges2), Response::RespOk);
    Server_Card *exiled = find(zone(players[0], ZoneNames::EXILE), QStringLiteral("Test Suspender"));
    ASSERT_NE(exiled, nullptr);
    CardToMove move;
    move.set_card_id(exiled->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, zone(players[0], ZoneNames::EXILE), {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    Server_Card *grave = find(zone(players[0], ZoneNames::GRAVE), QStringLiteral("Test Suspender"));
    ASSERT_NE(grave, nullptr);
    EXPECT_EQ(timeCounters(grave), 0);
}

TEST_F(SuspendPrereqTest, UnreadableAmountIsRefusedAndMovesNothing)
{
    startGame();
    Server_Card *card = pull(QStringLiteral("Test Bad Suspender"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_NE(activate(card, ZoneNames::HAND, ges), Response::RespOk);
    EXPECT_NE(find(zone(players[0], ZoneNames::HAND), QStringLiteral("Test Bad Suspender")), nullptr);
}

TEST_F(SuspendPrereqTest, PlaySelfCastsTheExiledSourceCard)
{
    startGame();
    Server_Card *card = pull(QStringLiteral("Test Caster"), ZoneNames::EXILE);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, ZoneNames::EXILE, ges), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolveTop(ges2), Response::RespOk);
    EXPECT_EQ(find(zone(players[0], ZoneNames::EXILE), QStringLiteral("Test Caster")), nullptr);
    EXPECT_NE(find(zone(players[0], ZoneNames::STACK), QStringLiteral("Test Caster")), nullptr);
}

TEST_F(SuspendPrereqTest, PlaySelfUndoPutsTheCardBackInExile)
{
    startGame();
    Server_Card *card = pull(QStringLiteral("Test Caster"), ZoneNames::EXILE);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, ZoneNames::EXILE, ges), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolveTop(ges2), Response::RespOk);
    GameEventStorage ges3;
    ASSERT_EQ(undo(ges3), Response::RespOk);
    EXPECT_NE(find(zone(players[0], ZoneNames::EXILE), QStringLiteral("Test Caster")), nullptr);
    // The ability token is back on the stack; the card itself is not.
    Server_Card *onStack = find(zone(players[0], ZoneNames::STACK), QStringLiteral("Test Caster"));
    ASSERT_NE(onStack, nullptr);
    EXPECT_TRUE(onStack->isOfferedAbility());
}

} // namespace
