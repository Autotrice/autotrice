/** @file prepared_enters_test.cpp
 *  @brief Tests for PREPARED-2 (CR 614.12, 723): a creature whose face has `K:ETBReplacement:Other:<SVar>` with
 *         `AlterAttribute | Attributes$ Prepared` enters prepared by every path (cast, put onto the battlefield, token
 *         copy, entering as a copy, flicker), only when it has a prepare spell, and the mark is sent to clients.
 *         Leaving clears it; one undo takes it back with the entry. Three players. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/alter_attribute.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0;
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"fox", "Name:Test Fox\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nK:ETBReplacement:Other:DBPrepare\n"
            "SVar:DBPrepare:DB$ AlterAttribute | Attributes$ Prepared | SpellDescription$ It enters prepared.\n"
            "AlternateMode:Prepare\nALTERNATE\n\n"
            "Name:Test Hop\nManaCost:W\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Flying\n"},
    {"plain", "Name:Test Plain\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nAlternateMode:Prepare\nALTERNATE\n\n"
              "Name:Test Plain Hop\nManaCost:W\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Flying\n"},
    {"cond", "Name:Test Cond\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nK:ETBReplacement:Other:DBPrepare\n"
             "SVar:DBPrepare:DB$ AlterAttribute | Attributes$ Prepared | ConditionPresent$ Creature.Other\n"
             "AlternateMode:Prepare\nALTERNATE\n\n"
             "Name:Test Cond Hop\nManaCost:W\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Flying\n"},
    {"eager", "Name:Test Eager\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:ETBReplacement:Other:DBPrepare\n"
              "SVar:DBPrepare:DB$ AlterAttribute | Attributes$ Prepared\n"},
    {"clone",
     "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
     "K:ETBReplacement:Copy:DBCopy:Optional\n"
     "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | SpellDescription$ You may have CARDNAME enter as a copy.\n"},
    {"dupany", "Name:Test Dup Any\nManaCost:1 G\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Permanent\n"},
    {"duptoken", "Name:Test Dup Token\nManaCost:1 G\nTypes:Sorcery\n"
                 "A:SP$ CopyPermanent | ValidTgts$ Permanent.token+YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Bear", "Test Fox", "Test Plain", "Test Cond", "Test Eager", "Test Clone",
                                 "Test Dup Any", "Test Dup Token"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PreparedEntersTest : public ::testing::Test
{
public:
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

    /// Runs a client command, so the server applies enter replacements and triggers afterwards.
    static Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        return send(player, command, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command, ges);
    }

    /// Moves @p card to @p to with a client's Command_MoveCard.
    static Response::ResponseCode
    moveBy(Server_Player *player, Server_Card *card, const char *to, GameEventStorage &ges, bool faceDown = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        auto *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        item->set_face_down(faceDown);
        return send(player, command, ges);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

Event_GameLogNotice noticeAbout(const GameEventStorage &ges, const QString &needle, bool &found)
{
    found = false;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            if (QString::fromStdString(notice.reason()).contains(needle)) {
                found = true;
                return notice;
            }
        }
    }
    return {};
}

Server_Card *findOn(Server_Player *p, const char *zoneName, const QString &name)
{
    for (Server_Card *c : p->getZones().value(zoneName)->getCards()) {
        if (c->getName() == name) {
            return c;
        }
    }
    return nullptr;
}

int countOn(Server_Player *p, const char *zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *c : p->getZones().value(zoneName)->getCards()) {
        n += c->getName() == name ? 1 : 0;
    }
    return n;
}

bool reportedPrepared(Server_Card *card)
{
    ServerInfo_Card info;
    card->getInfo(&info);
    return info.prepared();
}

/// Puts @p name onto the battlefield of @p p with a move command, keeping its events in @p ges.
Server_Card *enter(Server_Player *p, const QString &name, GameEventStorage &ges, bool faceDown = false)
{
    Server_Card *card = nullptr;
    for (Server_Card *c : p->getZones().value(ZoneNames::HAND)->getCards()) {
        if (c->getName() == name) {
            card = c;
            break;
        }
    }
    if (!card) {
        card = PreparedEntersTest::put(p, name, ZoneNames::HAND);
    }
    if (!card) {
        return nullptr;
    }
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    const QList<Server_Card *> before = table->getCards();
    EXPECT_EQ(PreparedEntersTest::moveBy(p, card, ZoneNames::TABLE, ges, faceDown), Response::RespOk);
    for (Server_Card *c : table->getCards()) {
        if (!before.contains(c)) {
            return c;
        }
    }
    ADD_FAILURE() << "did not enter: " << name.toStdString();
    return nullptr;
}

TEST_F(PreparedEntersTest, TheKeywordLineIsRecognisedAndAConditionedOneStaysManual)
{
    const auto fox = server.library.find("Test Fox");
    ASSERT_TRUE(fox);
    EXPECT_TRUE(
        rules::EtbPrepared::parse(fox.script->faces[0].keywords.value(0), fox.script->faces[0].svars).isValid());
    const auto cond = server.library.find("Test Cond");
    ASSERT_TRUE(cond);
    const rules::EtbPrepared parsed =
        rules::EtbPrepared::parse(cond.script->faces[0].keywords.value(0), cond.script->faces[0].svars);
    EXPECT_TRUE(parsed.present);
    EXPECT_EQ(parsed.unsupported, QStringList{"keyword:ETBReplacement.prepared.ConditionPresent"});
}

TEST_F(PreparedEntersTest, PutOntoTheBattlefieldEntersPreparedForItsOwnerOnly)
{
    startGame();
    GameEventStorage ges;
    Server_Card *fox = enter(players[1], "Test Fox", ges);
    ASSERT_NE(fox, nullptr);
    EXPECT_TRUE(fox->isPrepared());
    EXPECT_TRUE(reportedPrepared(fox)) << "clients are told with ServerInfo_Card.prepared";
    bool found = false;
    noticeAbout(ges, "by hand", found);
    EXPECT_FALSE(found) << "the copy is cast by the server now (PREPARED-3): no by-hand notice";
    GameEventStorage others;
    Server_Card *theirs = enter(players[2], "Test Plain", others);
    ASSERT_NE(theirs, nullptr);
    EXPECT_FALSE(theirs->isPrepared()) << "a prepare spell without the line does not enter prepared";
    EXPECT_TRUE(fox->isPrepared()) << "the other players' entries do not touch it";
}

TEST_F(PreparedEntersTest, WithoutAPrepareSpellOrWithAConditionNothingHappens)
{
    startGame();
    GameEventStorage ges;
    Server_Card *eager = enter(players[0], "Test Eager", ges);
    Server_Card *cond = enter(players[0], "Test Cond", ges);
    ASSERT_TRUE(eager && cond);
    EXPECT_FALSE(eager->isPrepared()) << "no prepare spell";
    EXPECT_FALSE(cond->isPrepared()) << "a conditioned line stays manual";
    bool found = true;
    noticeAbout(ges, "by hand", found);
    EXPECT_FALSE(found);
    EXPECT_FALSE(reportedPrepared(eager));
}

TEST_F(PreparedEntersTest, CastingItEntersPreparedAndOneUndoTakesTheEntryAndTheMarkBack)
{
    startGame();
    Server_Player *p = players[1];
    Server_Card *spell = put(p, "Test Fox", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_Card *fox = findOn(p, ZoneNames::TABLE, "Test Fox");
    ASSERT_NE(fox, nullptr);
    EXPECT_TRUE(fox->isPrepared());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(p, undo), Response::RespOk);
    EXPECT_EQ(countOn(p, ZoneNames::TABLE, "Test Fox"), 0);
    EXPECT_FALSE(fox->isPrepared());
    GameEventStorage again;
    ASSERT_EQ(resolve(p, put(p, "Test Fox", ZoneNames::STACK), again), Response::RespOk);
    EXPECT_TRUE(findOn(p, ZoneNames::TABLE, "Test Fox")->isPrepared()) << "a second entry is prepared again";
}

TEST_F(PreparedEntersTest, LeavingAndReenteringIsANewObjectThatEntersPreparedAgain)
{
    startGame();
    Server_Player *p = players[0];
    GameEventStorage first;
    Server_Card *fox = enter(p, "Test Fox", first);
    ASSERT_NE(fox, nullptr);
    ASSERT_TRUE(fox->isPrepared());
    GameEventStorage out;
    ASSERT_EQ(moveBy(p, fox, ZoneNames::EXILE, out), Response::RespOk);
    EXPECT_FALSE(fox->isPrepared()) << "leaving ends it";
    GameEventStorage in;
    ASSERT_EQ(moveBy(p, fox, ZoneNames::TABLE, in), Response::RespOk);
    Server_Card *back = findOn(p, ZoneNames::TABLE, "Test Fox");
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->isPrepared()) << "a new object, prepared as it enters";
    GameEventStorage gone;
    ASSERT_EQ(moveBy(p, back, ZoneNames::HAND, gone), Response::RespOk);
    EXPECT_FALSE(reportedPrepared(back));
}

TEST_F(PreparedEntersTest, ATokenCopyOfItEntersPreparedAndUndoRemovesIt)
{
    startGame();
    Server_Player *p = players[2];
    Server_CardZone *table = zone(p, ZoneNames::TABLE);
    GameEventStorage tokenEvents;
    Server_Card *source =
        p->createTokenCard(table, {"Test Fox", QString()}, 0, 0, QString(), true, tokenEvents, false, "w", "2/3");
    source->setCopyOf("Test Fox");
    Server_Card *spell = put(p, "Test Dup Token", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(p->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(p->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(source->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowEvents;
    ASSERT_EQ(p->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_EQ(table->getCards().size(), 2);
    Server_Card *copy = table->getCards().last();
    ASSERT_NE(copy, source);
    EXPECT_TRUE(copy->isPrepared());
    EXPECT_TRUE(reportedPrepared(copy));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(p, undo), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 1);
}

TEST_F(PreparedEntersTest, ACopyTokenOfARealPermanentEntersPrepared)
{
    startGame();
    Server_Player *p = players[0];
    GameEventStorage first;
    Server_Card *fox = enter(p, "Test Fox", first);
    ASSERT_NE(fox, nullptr);
    Server_Card *spell = put(p, "Test Dup Any", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(p->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(p->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(fox->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowEvents;
    ASSERT_EQ(p->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const QList<Server_Card *> cards = zone(p, ZoneNames::TABLE)->getCards();
    ASSERT_EQ(cards.size(), 2);
    EXPECT_TRUE(cards.last()->isPrepared());
}

TEST_F(PreparedEntersTest, EnteringAsACopyUsesTheCopiedCardsLine)
{
    startGame();
    GameEventStorage ges;
    ASSERT_NE(enter(players[0], "Test Fox", ges), nullptr);
    Server_Card *clone = enter(players[1], "Test Clone", ges);
    ASSERT_NE(clone, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_FALSE(clone->isPrepared()) << "not while the question is open";
    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], pending->promptId, {0}, answered), Response::RespOk);
    EXPECT_EQ(clone->getCopyOf(), QString("Test Fox"));
    EXPECT_TRUE(clone->isPrepared());
}

TEST_F(PreparedEntersTest, AFaceDownPermanentIsNotPrepared)
{
    startGame();
    GameEventStorage ges;
    Server_Card *fox = enter(players[0], "Test Fox", ges, true);
    ASSERT_NE(fox, nullptr);
    EXPECT_TRUE(fox->getFaceDown());
    EXPECT_FALSE(fox->isPrepared());
}

TEST_F(PreparedEntersTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    GameEventStorage ges;
    Server_Card *fox = enter(players[0], "Test Fox", ges);
    ASSERT_NE(fox, nullptr);
    EXPECT_FALSE(fox->isPrepared());
}

} // namespace
