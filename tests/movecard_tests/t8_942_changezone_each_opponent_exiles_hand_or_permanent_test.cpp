/** @file t8_942_changezone_each_opponent_exiles_hand_or_permanent_test.cpp
 *  @brief Nicol Bolas, Dragon-God: each opponent exiles a card from their hand or a permanent they control, and the
 *         ultimate makes each opponent who controls no legendary creature and no planeswalker lose the game. Made-up
 *         scripts that carry the same lines.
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code links against one shared RNG handle (the deck is shuffled when the game starts).
RNG_Abstract *rng = nullptr;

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"legend", "Name:Test Legend\nManaCost:1 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Planeswalker Test\nLoyalty:3\n"},
    {"plus", "Name:Test Bolas Plus\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Battlefield,Hand | Destination$ Exile | DefinedPlayer$ Player.Opponent | "
             "ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True\n"},
    // review-G1 (#4386): `Player.Other` is the same "every opponent" word as `Player.Opponent`.
    {"other", "Name:Test Bolas Other\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Battlefield,Hand | Destination$ Exile | DefinedPlayer$ Player.Other | "
              "ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True\n"},
    {"ult", "Name:Test Bolas Ult\nManaCost:B\nTypes:Sorcery\n"
            "A:SP$ LosesGame | Defined$ Player.Opponent+controlsLegendary.Creature_EQ0+controlsPlaneswalker_LE0\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bolas Plus", "Test Bolas Other", "Test Bolas Ult", "Test Legend", "Test Walker"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BolasTest : public ::testing::Test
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

int count(Server_Player *p, const char *z)
{
    return p->getZones().value(z)->getCards().size();
}

void drawThree(Server_Player *p)
{
    for (int i = 0; i < 3; ++i) {
        CardToMove draw;
        draw.set_card_id(0);
        GameEventStorage drawEvents;
        ASSERT_EQ(p->moveCard(drawEvents, p->getZones().value(ZoneNames::DECK), {&draw},
                              p->getZones().value(ZoneNames::HAND), 0, 0),
                  Response::RespOk);
    }
}

QList<int> ids(Server_Player *p, const char *z)
{
    QList<int> out;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        out.append(c->getId());
    }
    return out;
}

TEST(BolasSupport, BothLinesAreSupportedAndAMalformedFilterIsNot)
{
    using rules::ScriptAbility;
    EXPECT_EQ(rules::checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(
                  "DB$ ChangeZone | Origin$ Battlefield,Hand | Destination$ Exile | DefinedPlayer$ Player.Opponent | "
                  "ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True"))),
              QStringList{});
    EXPECT_EQ(rules::checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(
                  "AB$ LosesGame | Defined$ Player.Opponent+controlsLegendary.Creature_EQ0+controlsPlaneswalker_LE0"))),
              QStringList{});
    // an `X` count, a may-pick and another chooser stay manual
    EXPECT_FALSE(
        rules::checkAbilityLink(
            ScriptAbility::parse(QString::fromLatin1(
                "AB$ LosesGame | Defined$ Player.Opponent+controlsLegendary.Creature_EQX+controlsPlaneswalker_LE0")))
            .isEmpty());
    EXPECT_FALSE(
        rules::checkAbilityLink(
            ScriptAbility::parse(QString::fromLatin1(
                "DB$ ChangeZone | Origin$ Battlefield,Hand | Destination$ Exile | DefinedPlayer$ Player.Opponent | "
                "ChangeType$ Card | ChangeNum$ 1")))
            .isEmpty());
    EXPECT_FALSE(
        rules::checkAbilityLink(
            ScriptAbility::parse(QString::fromLatin1(
                "DB$ ChangeZone | Origin$ Battlefield,Hand | Destination$ Exile | DefinedPlayer$ TriggeredPlayer | "
                "ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True")))
            .isEmpty());
}

TEST_F(BolasTest, EachOpponentInTurnOrderExilesOneCardFromHandOrBattlefield)
{
    startGame();
    drawThree(players[1]);
    drawThree(players[2]);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    CAST(spell, "Test Bolas Plus", players[0]);
    const int hand0 = count(players[0], ZoneNames::HAND);
    const int hand1 = count(players[1], ZoneNames::HAND);
    const int hand2 = count(players[2], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    QList<int> responders;
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        const int who = game->getPendingResolve()->responderId;
        responders.append(who);
        Server_Player *asked = nullptr;
        for (Server_Player *p : players) {
            if (p->getPlayerId() == who) {
                asked = p;
            }
        }
        ASSERT_NE(asked, nullptr);
        ASSERT_EQ(answer(asked, game->getPendingResolve()->promptId, {0}, ges), Response::RespOk);
    }
    EXPECT_EQ(responders, (QList<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}));
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand0) << "the caster's own cards are not offered";
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 1);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND) + count(players[1], ZoneNames::TABLE), hand1)
        << "the bear or a hand card left, one card in all";
    EXPECT_EQ(count(players[2], ZoneNames::HAND), hand2 - 1);
}

// review-G1 (#4386): the rules gate reads `Player.Other` through PlayerSpec like the server does, so the same pick
// runs: each opponent in turn order exiles one card, the caster is never asked, and undo puts both back.
TEST_F(BolasTest, PlayerOtherIsReadLikePlayerOpponent)
{
    startGame();
    drawThree(players[1]);
    drawThree(players[2]);
    CAST(spell, "Test Bolas Other", players[0]);
    const auto hand1 = ids(players[1], ZoneNames::HAND);
    const auto hand2 = ids(players[2], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    QList<int> responders;
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        const int who = game->getPendingResolve()->responderId;
        responders.append(who);
        ASSERT_EQ(answer(who == players[1]->getPlayerId() ? players[1] : players[2],
                         game->getPendingResolve()->promptId, {0}, ges),
                  Response::RespOk);
    }
    EXPECT_EQ(responders, (QList<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}));
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 1);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE), 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE), 0);
    EXPECT_EQ(ids(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(ids(players[2], ZoneNames::HAND), hand2);
}

TEST_F(BolasTest, AnOpponentMayPickAPermanentInsteadOfAHandCard)
{
    startGame();
    drawThree(players[1]);
    drawThree(players[2]);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Bolas Plus", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec spec = game->getPendingResolve()->spec;
    int pick = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        if (spec.options[i].key == QStringLiteral("c%1").arg(bear->getId()) ||
            spec.options[i].key.contains(QString::number(bear->getId()))) {
            pick = i;
        }
    }
    ASSERT_GE(pick, 0) << "the permanent is among the options";
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {unsigned(pick)}, ges), Response::RespOk);
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        ASSERT_EQ(answer(players[2], game->getPendingResolve()->promptId, {0}, ges), Response::RespOk);
    }
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));
}

TEST_F(BolasTest, AnOpponentWithNothingExilesNothingAndIsNotAsked)
{
    startGame();
    drawThree(players[1]);
    drawThree(players[2]);
    // player 1's hand goes to the graveyard; they control nothing
    while (count(players[1], ZoneNames::HAND) > 0) {
        move(players[1], zone(players[1], ZoneNames::HAND)->getCards().first(), ZoneNames::HAND, ZoneNames::GRAVE);
    }
    CAST(spell, "Test Bolas Plus", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId());
    ASSERT_EQ(answer(players[2], game->getPendingResolve()->promptId, {0}, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE), 1);
}

TEST_F(BolasTest, UndoPutsEveryExiledCardBack)
{
    startGame();
    drawThree(players[1]);
    drawThree(players[2]);
    CAST(spell, "Test Bolas Plus", players[0]);
    const auto hand1 = ids(players[1], ZoneNames::HAND);
    const auto hand2 = ids(players[2], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        const int who = game->getPendingResolve()->responderId;
        ASSERT_EQ(answer(who == players[1]->getPlayerId() ? players[1] : players[2],
                         game->getPendingResolve()->promptId, {0}, ges),
                  Response::RespOk);
    }
    ASSERT_EQ(count(players[1], ZoneNames::EXILE), 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE), 0);
    EXPECT_EQ(ids(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(ids(players[2], ZoneNames::HAND), hand2);
}

/// Who the ultimate asks to concede, in order: the pending question names the responder each time.
QList<int> losers(Server_Game *game, Server_Player *players[3], GameEventStorage &ges)
{
    QList<int> out;
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        const int who = game->getPendingResolve()->responderId;
        out.append(who);
        for (int i = 0; i < 3; ++i) {
            if (players[i]->getPlayerId() == who) {
                Command_PromptResponse cmd; // option 1: keep playing, the answer changes nothing
                cmd.set_prompt_id(game->getPendingResolve()->promptId);
                cmd.add_option(1);
                ResponseContainer rc(0);
                if (players[i]->cmdPromptResponse(cmd, rc, ges) != Response::RespOk) {
                    return out;
                }
            }
        }
    }
    return out;
}

TEST_F(BolasTest, TheUltimateNamesOnlyOpponentsWithNoLegendaryCreatureAndNoPlaneswalker)
{
    startGame();
    put(players[1], "Test Legend", ZoneNames::TABLE);
    CAST(spell, "Test Bolas Ult", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(losers(game, players, ges), (QList<int>{players[2]->getPlayerId()}));
}

TEST_F(BolasTest, APlaneswalkerOrALegendaryCreatureSavesAnOpponent)
{
    startGame();
    put(players[1], "Test Legend", ZoneNames::TABLE);
    put(players[2], "Test Walker", ZoneNames::TABLE);
    CAST(spell, "Test Bolas Ult", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(losers(game, players, ges).isEmpty());
}

TEST_F(BolasTest, AnOrdinaryCreatureDoesNotSaveAnOpponentAndTheCasterIsNeverNamed)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    CAST(spell, "Test Bolas Ult", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<int> named = losers(game, players, ges);
    EXPECT_EQ(named.size(), 2);
    EXPECT_FALSE(named.contains(players[0]->getPlayerId()));
}

} // namespace
