/** @file train_t8_634_combat_relation_and_history_selectors_test.cpp
 *  @brief Server tests for the Valid selector properties dealtDamageToYouThisTurn (read from the
 *         damage history) and IsGoaded (read from goad buffs and live Goad$ statics). Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_effect_statics.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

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
    {"goader", "Name:Test Goader\nManaCost:1 R\nTypes:Creature Goblin\nPT:2/2\n"
               "S:Mode$ Continuous | Affected$ Creature.OppCtrl | Goad$ True\n"},
    {"oddgoader", "Name:Test Odd Goader\nManaCost:1 R\nTypes:Creature Goblin\nPT:2/2\n"
                  "S:Mode$ Continuous | Affected$ Creature.powerLTY | Goad$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Goader", "main");
    deck.addCard("Test Odd Goader", "main");
    deck.addCard("Test Goader", "main");
    deck.addCard("Test Odd Goader", "main");
    return deck.writeToString_Native().toStdString();
}

class T8634Test : public ::testing::Test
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
        keepAllOpeningHands(game);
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

TEST_F(T8634Test, UnreadableEffectStaticGoadsNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_TRUE(bear);
    const auto sel = rules::ValidSelector::parse("Creature.IsGoaded", false, false, true);
    EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, bear, false)), rules::Match::No);
    // A resolved `DB$ Effect` whose static can't be read goads nothing (as the combat restrictions treat it), and
    // the answer stays firm so an Attacks trigger on other creatures is not silently suppressed.
    EffectStatic effect;
    effect.controllerId = players[0]->getPlayerId();
    effect.sourcePlayerId = players[0]->getPlayerId();
    effect.statics = {"GoadStatic"};
    game->addEffectStatic(effect);
    EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, bear, false)), rules::Match::No);
}

TEST_F(T8634Test, IsGoadedReadsALiveGoadStatic)
{
    startGame();
    Server_Card *goader = put(players[0], "Test Goader");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *mine = put(players[0], "Test Bear");
    ASSERT_TRUE(goader && theirs && mine);
    const auto sel = rules::ValidSelector::parse("Creature.IsGoaded", false, false, true);
    EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, theirs, false)), rules::Match::Yes);
    EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, mine, false)), rules::Match::No);
}

TEST_F(T8634Test, IsGoadedIsUnknownWhenAGoadStaticCannotBeRead)
{
    startGame();
    Server_Card *odd = put(players[0], "Test Odd Goader");
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_TRUE(odd && theirs);
    const auto sel = rules::ValidSelector::parse("Creature.IsGoaded", false, false, true);
    const auto notSel = rules::ValidSelector::parse("Creature.!IsGoaded", false, false, true);
    EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, theirs, false)), rules::Match::Unknown);
    EXPECT_EQ(notSel.matches(serverrules::factsOf(server.library, theirs, false)), rules::Match::Unknown);
}

TEST_F(T8634Test, IsGoadedStaysFirmAcrossCachedReadsAndWithoutAGoadStatic)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_TRUE(theirs);
    const auto sel = rules::ValidSelector::parse("Creature.IsGoaded", false, false, true);
    // No goad anywhere: a firm No, with and without the evaluation cache.
    EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, theirs, false)), rules::Match::No);
    {
        serverrules::BoardEvalScope scope(game, server.library);
        EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, theirs, false)), rules::Match::No);
    }
    Server_Card *goader = put(players[0], "Test Goader");
    ASSERT_TRUE(goader);
    // Cached reads (a board build, then repeated fact reads) keep the answer a firm Yes: a later read of an
    // already-cached card must not reset it, and a nested fill must not leave a partial answer in the cache.
    serverrules::BoardEvalScope scope(game, server.library);
    const rules::BoardView board =
        serverrules::buildBoard({players[0], players[1], players[2]}, server.library, players[0], nullptr, false);
    int yes = 0;
    for (const rules::CardFacts &facts : board.battlefield) {
        yes += sel.matches(facts) == rules::Match::Yes;
    }
    EXPECT_EQ(yes, 1);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, theirs, false)), rules::Match::Yes);
    }
}

TEST_F(T8634Test, DealtDamageToYouReadWithoutASource)
{
    startGame();
    Server_Card *hitter = put(players[1], "Test Bear");
    Server_Card *idle = put(players[1], "Test Bear");
    ASSERT_TRUE(hitter && idle);
    rules::TurnDamageEvent event;
    event.source = qMakePair(hitter->getSerial(), hitter->getZoneChanges());
    event.recipientPlayerId = players[0]->getPlayerId();
    event.amount = 2;
    auto history = std::make_shared<rules::TurnHistory>(*game->getTurnHistory());
    history->damageEvents.append(event);
    game->restoreTurnHistory(history, game->getTurnHistoryEpoch());
    const auto sel = rules::ValidSelector::parse("Creature.dealtDamageToYouThisTurn");
    const rules::BoardView board =
        serverrules::buildBoard({players[0], players[1], players[2]}, server.library, players[0], nullptr, false);
    int yes = 0, no = 0;
    for (const rules::CardFacts &facts : board.battlefield) {
        const rules::Match m = sel.matches(facts);
        yes += m == rules::Match::Yes;
        no += m == rules::Match::No;
    }
    EXPECT_EQ(yes, 1);
    EXPECT_EQ(no, 1);
}

// Witch-king of Angmar (`SacValid$ Creature.dealtCombatDamageThisTurn You`): the sacrifice pick fills the combat
// relations for the caster, so a creature that hit the caster answers Yes and one that did not answers No.
TEST_F(T8634Test, CombatDamageToYouIsKnownThroughFillCombatRelations)
{
    startGame();
    Server_Card *hitter = put(players[1], "Test Bear");
    Server_Card *idle = put(players[1], "Test Bear");
    ASSERT_TRUE(hitter && idle);
    rules::TurnDamageEvent event;
    event.source = qMakePair(hitter->getSerial(), hitter->getZoneChanges());
    event.recipientPlayerId = players[0]->getPlayerId();
    event.amount = 2;
    event.combat = true;
    auto history = std::make_shared<rules::TurnHistory>(*game->getTurnHistory());
    history->damageEvents.append(event);
    game->restoreTurnHistory(history, game->getTurnHistoryEpoch());
    const auto sel = rules::ValidSelector::parse("Creature.dealtCombatDamageThisTurn You", false, true);
    ASSERT_TRUE(sel.isSupported());
    QList<Server_Card *> remembered;
    auto matchOf = [&](Server_Card *card) {
        rules::CardFacts facts = serverrules::factsOf(server.library, card, false, false);
        EXPECT_EQ(sel.matches(facts), rules::Match::Unknown); // not read until the relations are filled
        serverrules::fillCombatRelations(facts, card, nullptr, nullptr, game->getCombat(), players[0], &remembered);
        return sel.matches(facts);
    };
    EXPECT_EQ(matchOf(hitter), rules::Match::Yes);
    EXPECT_EQ(matchOf(idle), rules::Match::No);
}

// CR 113.7a / 608.2b: an ability token keeps the zone count its source had when it went on the stack, so the damage
// record (keyed by that object) is still found once the source has left the battlefield.
TEST_F(T8634Test, OfferedAbilityKeepsItsSourceZoneCount)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    ASSERT_NE(source, nullptr);
    Server_Card token(CardRef{}, 0, 0, 0, nullptr);
    token.setOfferedAbility(0, source);
    const int then = source->getZoneChanges();
    EXPECT_EQ(token.getOfferedSourceZoneChanges(), then);
    Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(source->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, grave, 0, 0), Response::RespOk);
    EXPECT_GT(source->getZoneChanges(), then);
    EXPECT_EQ(token.getOfferedSourceZoneChanges(), then);
}

// Undo re-attaches the source after restoreRules(): the snapshotted count (LKI) must survive, not the source's count
// now (CR 400.7).
TEST_F(T8634Test, UndoReattachKeepsSnapshottedSourceZoneCount)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    ASSERT_NE(source, nullptr);
    Server_Card token(CardRef{}, 0, 0, 0, nullptr);
    token.setOfferedTrigger(0, source);
    const int then = source->getZoneChanges();
    Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(source->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, grave, 0, 0), Response::RespOk);
    ASSERT_GT(source->getZoneChanges(), then);
    token.setOfferedTrigger(0, source, true);
    EXPECT_EQ(token.getOfferedSourceZoneChanges(), then);
    token.setOfferedAbility(0, source, true);
    EXPECT_EQ(token.getOfferedSourceZoneChanges(), then);
    token.setOfferedAbility(0, nullptr, true);
    EXPECT_EQ(token.getOfferedSourceZoneChanges(), then);
}

} // namespace
