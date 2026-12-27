/** @file t8_913d_web_slinging_returned_mv_test.cpp
 *  @brief t8-913d: Scarlet Spider enters with counters equal to the web-slinging returned creature's mana value:
 * t8-913d: Scarlet Spider enters with counters equal to the web-slinging returned creature's mana value Uses made-up
 * scripts only.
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
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"triple", "Name:Test Triple\nManaCost:2 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"spider", "Name:Test Spider\nManaCost:1 R G\nTypes:Creature Spider\nPT:4/3\nK:Flash\nK:Web-slinging:R G\n"
               "R:Event$ Moved | ValidCard$ Card.Self+webSlinged+wasCast | Destination$ Battlefield | "
               "ReplacementResult$ Updated | "
               "ReplaceWith$ AddExtraCounter\n"
               "SVar:AddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
               "SVar:X:CastSA>Returned$CardManaCost\n"},
    {"badspider",
     "Name:Test Bad Spider\nManaCost:1 R G\nTypes:Creature Spider\nPT:4/3\n"
     "R:Event$ Moved | ValidCard$ Card.Self+wasCast | Destination$ Battlefield | ReplacementResult$ Updated | "
     "ReplaceWith$ AddExtraCounter\n"
     "SVar:AddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
     "SVar:X:CastSA>Collected$Amount\n"},
    {"loosespider",
     "Name:Test Loose Spider\nManaCost:1 R G\nTypes:Creature Spider\nPT:4/3\n"
     "R:Event$ Moved | ValidCard$ Card.Self+wasCast | Destination$ Battlefield | ReplacementResult$ Updated | "
     "ReplaceWith$ AddExtraCounter\n"
     "SVar:AddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
     "SVar:X:CastSA>Returned$CardManaCost\n"},
    {"zero", "Name:Test Zero\nTypes:Creature Construct\nPT:0/1\n"},
    {"hastyspider",
     "Name:Test Hasty Spider\nManaCost:1 R G\nTypes:Creature Spider\nPT:4/3\nK:Flash\nK:Web-slinging:R G\n"
     "R:Event$ Moved | ValidCard$ Card.Self+webSlinged+wasCast | Destination$ Battlefield | "
     "ReplacementResult$ Updated | ReplaceWith$ AddExtraCounter\n"
     "SVar:AddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | CounterNum$ X | "
     "SubAbility$ DBPump\n"
     "SVar:DBPump:DB$ Animate | Defined$ Self | Keywords$ Haste | Duration$ Permanent\n"
     "SVar:X:CastSA>Returned$CardManaCost\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Spider", "main");
    deck.addCard("Test Loose Spider", "main");
    deck.addCard("Test Triple", "main");
    deck.addCard("Test Zero", "main");
    deck.addCard("Test Hasty Spider", "main");
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8913dWebSlingingReturnedMvTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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
};

Response_PayCost payAltCost(Server_Player *p, const Server_Card *spell, bool *ok = nullptr)
{
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    cmd.set_alt_cost(true);
    GameEventStorage ges;
    ResponseContainer rc(0);
    p->cmdPayCost(cmd, rc, ges);
    Response_PayCost out;
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    if (re) {
        out = *re;
    }
    if (ok) {
        *ok = re && re->paid() && re->alt_cost_paid();
    }
    return out;
}

void setPool(Server_Player *p, const QString &name, int value)
{
    for (Server_Counter *c : p->getCounters()) {
        if (c->getName() == name) {
            c->setCount(value);
            return;
        }
    }
    ADD_FAILURE() << "no counter " << name.toStdString();
}

Server_Card *onTable(Server_Player *p, const QString &name)
{
    for (Server_Card *card : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == name) {
            return card;
        }
    }
    return nullptr;
}

int plusCounters(const Server_Card *card)
{
    return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
}

TEST_F(T8913dWebSlingingReturnedMvTest, WebSlungSpiderEntersWithCountersEqualToTheReturnedCreaturesManaValue)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *triple = put(p, "Test Triple");
    ASSERT_NE(triple, nullptr);
    triple->setTapped(true);
    ASSERT_NE(put(p, "Test Spider", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(p, "Test Spider", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(p, "r", 1);
    setPool(p, "g", 1);
    bool ok = false;
    const Response_PayCost r = payAltCost(p, spell, &ok);
    ASSERT_NE(game->getPendingResolve(), nullptr)
        << r.DebugString() << " ok=" << ok << " status=" << r.status() << " reasons=" << r.reasons_size()
        << " issues=" << (r.issues_size() ? r.issues(0) : std::string()) << " cost=" << r.cost();
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    answer.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdPromptResponse(answer, rc, ges), Response::RespOk);
    EXPECT_TRUE(spell->isWebSlinged());
    ASSERT_TRUE(spell->getPaidReturned().has_value());
    ASSERT_EQ(spell->getPaidReturned()->size(), 1);
    EXPECT_TRUE(spell->getPaidReturned()->first().cmcKnown);
    EXPECT_EQ(spell->getPaidReturned()->first().cmc, 3);
    EXPECT_EQ(spell->getCastFromZone(), QString(ZoneNames::HAND));
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, spell, resolveGes), Response::RespOk);
    Server_Card *spider = onTable(p, "Test Spider");
    ASSERT_NE(spider, nullptr);
    EXPECT_EQ(plusCounters(spider), 3);
}

TEST_F(T8913dWebSlingingReturnedMvTest, UndoingTheWebSlingingPaymentClearsTheRecord)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *triple = put(p, "Test Triple");
    ASSERT_NE(triple, nullptr);
    triple->setTapped(true);
    ASSERT_NE(put(p, "Test Spider", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(p, "Test Spider", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(p, "r", 1);
    setPool(p, "g", 1);
    bool ok = false;
    payAltCost(p, spell, &ok);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    answer.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdPromptResponse(answer, rc, ges), Response::RespOk);
    ASSERT_TRUE(spell->isWebSlinged());
    Command_UndoMana undo;
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    ASSERT_EQ(p->cmdUndoMana(undo, rc2, ges2), Response::RespOk);
    EXPECT_FALSE(spell->isWebSlinged());
    EXPECT_FALSE(spell->getPaidReturned().has_value());
}

TEST_F(T8913dWebSlingingReturnedMvTest, HardCastSpiderEntersWithoutCounters)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Spider", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(p, "Test Spider", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(spell->isWebSlinged());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_Card *spider = onTable(p, "Test Spider");
    ASSERT_NE(spider, nullptr);
    EXPECT_EQ(plusCounters(spider), 0);
}

/// The returned creature's mana value on a line not gated on web-slinging: a cast that returned nothing has no record,
/// so the server refuses the counters and leaves the entry by hand instead of guessing an amount.
TEST_F(T8913dWebSlingingReturnedMvTest, UnrecordedReturnedManaValueRefusesTheCounters)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Loose Spider", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(p, "Test Loose Spider", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_FALSE(spell->getPaidReturned().has_value());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_Card *spider = onTable(p, "Test Loose Spider");
    ASSERT_NE(spider, nullptr);
    EXPECT_EQ(plusCounters(spider), 0);
    // The refusal changes nothing on the card: no counter of any kind, untapped, no buff.
    EXPECT_TRUE(spider->getCounters().isEmpty());
    EXPECT_FALSE(spider->getTapped());
    EXPECT_TRUE(game->eotKeywordsOf(p->getPlayerId(), spider->getId()).isEmpty());
    bool refused = false;
    for (const GameEventStorageItem *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            refused = refused || (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED &&
                                  QString::fromStdString(notice.reason()).contains("returned creature's mana value"));
        }
    }
    EXPECT_TRUE(refused);
}

/// A returned creature with mana value 0 puts no counters (CR 122.1: putting zero counters puts none), but the rest of
/// the line still applies: the permanent Animate it chains is not dropped with the counters.
TEST_F(T8913dWebSlingingReturnedMvTest, ZeroReturnedManaValueStillAppliesTheLinesAnimate)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *zero = put(p, "Test Zero");
    ASSERT_NE(zero, nullptr);
    zero->setTapped(true);
    ASSERT_NE(put(p, "Test Hasty Spider", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(p, "Test Hasty Spider", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(p, "r", 1);
    setPool(p, "g", 1);
    bool ok = false;
    payAltCost(p, spell, &ok);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    answer.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdPromptResponse(answer, rc, ges), Response::RespOk);
    ASSERT_TRUE(spell->getPaidReturned().has_value());
    ASSERT_EQ(spell->getPaidReturned()->size(), 1);
    ASSERT_TRUE(spell->getPaidReturned()->first().cmcKnown);
    ASSERT_EQ(spell->getPaidReturned()->first().cmc, 0);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, spell, resolveGes), Response::RespOk);
    Server_Card *spider = onTable(p, "Test Hasty Spider");
    ASSERT_NE(spider, nullptr);
    EXPECT_EQ(plusCounters(spider), 0);
    EXPECT_TRUE(game->eotKeywordsOf(p->getPlayerId(), spider->getId()).contains(QStringLiteral("Haste")));
}

TEST_F(T8913dWebSlingingReturnedMvTest, OtherCastSAReadsStillRefuse)
{
    const auto script = server.library.find("Test Bad Spider");
    ASSERT_TRUE(script);
    const rules::CardFace &face = script.script->faces.first();
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements.first());
    EXPECT_NE(spec.kind, rules::ReplacementSpec::SelfEntersWithCounters);
}

TEST_F(T8913dWebSlingingReturnedMvTest, WebSlingedSpiderLineIsReadAsAnEnterWithCountersReplacement)
{
    const auto script = server.library.find("Test Spider");
    ASSERT_TRUE(script);
    const rules::CardFace &face = script.script->faces.first();
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements.first());
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::SelfEntersWithCounters);
    EXPECT_TRUE(spec.rememberedCounters.counterReturnedMv);
}

} // namespace
