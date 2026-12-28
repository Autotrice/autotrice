/** @file t8_449_durations_and_effect_bookkeeping_test.cpp
 *  @brief t8-449: an Effect's `SetChosenNumber$` number bound into the selectors its statics evaluate
 *         (`Affected$ Creature.cmcEQChosen`, `ValidCard$ Creature.powerLEX` with `X:Count$ChosenNumber`).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// cmc 2 and cmc 3 creatures for `cmcEQChosen`; 1/1 and 2/2 blockers for `powerLEX`.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"big", "Name:Test Big\nManaCost:2 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"small", "Name:Test Small\nManaCost:G\nTypes:Creature Mouse\nPT:1/1\n"},
    {"chosen",
     "Name:Test Chosen\nManaCost:W\nTypes:Instant\nA:SP$ Effect | SetChosenNumber$ 2 | StaticAbilities$ "
     "NoCombat | Duration$ EOT\nSVar:NoCombat:Mode$ Continuous | Affected$ Creature.cmcEQChosen | "
     "AddHiddenKeyword$ CARDNAME can't attack or block.\n"},
    {"ruin",
     "Name:Test Ruin\nManaCost:R\nTypes:Instant\nA:SP$ Effect | SetChosenNumber$ 1 | StaticAbilities$ KWPump | "
     "Duration$ EOT\nSVar:KWPump:Mode$ CantBlock | ValidCard$ Creature.OppCtrl+powerLEX\n"
     "SVar:X:Count$ChosenNumber\n"},
    // Triple Triad: the Effect remembers the exiled cards, stamps a number, and its MayPlay static tests the
    // remembered cards against it (`cmcLTX` with `X:Count$ChosenNumber`).
    {"gather",
     "Name:Test Gather\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Dig | Defined$ You | DigNum$ 3 | ChangeNum$ All | "
     "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | SetChosenNumber$ 2 | "
     "ForgetOnMoved$ Exile\n"
     "SVar:STPlay:Mode$ Continuous | AffectedZone$ Exile | Affected$ Card.IsRemembered+YouOwn+cmcLTX | MayPlay$ True "
     "| MayPlayWithoutManaCost$ True\n"
     "SVar:X:Count$ChosenNumber\n"},
    {"cheap", "Name:Test Cheap Nonland\nManaCost:U\nTypes:Artifact\n"},
    {"costly", "Name:Test Costly Nonland\nManaCost:3 U U\nTypes:Artifact\n"},
    {"filler", "Name:Test Filler\nManaCost:1\nTypes:Artifact\n"},
};

class T8_449Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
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

    static std::string makeDeck()
    {
        DeckList deck;
        for (const char *name : {"Test Chosen", "Test Chosen", "Test Chosen", "Test Ruin", "Test Ruin", "Test Ruin"}) {
            deck.addCard(name, "main");
        }
        for (int i = 0; i < 8; ++i) {
            deck.addCard("Test Bear", "main");
            deck.addCard("Test Big", "main");
            deck.addCard("Test Small", "main");
        }
        deck.addCard("Test Gather", "main");
        deck.addCard("Test Cheap Nonland", "main");
        deck.addCard("Test Costly Nonland", "main");
        for (int i = 0; i < 10; ++i) {
            deck.addCard("Test Filler", "main");
        }
        return deck.writeToString_Native().toStdString();
    }

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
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
};

} // namespace

TEST_F(T8_449Test, ChosenNumberBindsTheHiddenKeywordSelectorAndUndoTakesItBack)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Small", ZoneNames::TABLE);
    Server_Card *two = put(players[1], "Test Bear", ZoneNames::TABLE);  // mana value 2
    Server_Card *three = put(players[1], "Test Big", ZoneNames::TABLE); // mana value 3
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(two, nullptr);
    ASSERT_NE(three, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Chosen", ZoneNames::STACK), ges), Response::RespOk);

    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = attacker->getId();
    attack.defenderPlayerId = 1;
    attack.blockers.append({1, two->getId()});
    attack.blockers.append({1, three->getId()});
    QList<CombatIssue> issues = combatRestrictionIssues(game, server.library, {attack}, true);
    ASSERT_EQ(issues.size(), 1);
    EXPECT_EQ(issues[0].cardId, two->getId());
    EXPECT_TRUE(issues[0].reason.contains("can't block"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    issues = combatRestrictionIssues(game, server.library, {attack}, true);
    EXPECT_TRUE(issues.isEmpty());
}

TEST_F(T8_449Test, CantBlockXBindsTheChosenNumber)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *small = put(players[1], "Test Small", ZoneNames::TABLE); // 1/1: power <= 1
    Server_Card *big = put(players[1], "Test Bear", ZoneNames::TABLE);    // 2/2: not <= 1
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(small, nullptr);
    ASSERT_NE(big, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Ruin", ZoneNames::STACK), ges), Response::RespOk);

    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = attacker->getId();
    attack.defenderPlayerId = 1;
    attack.blockers.append({1, small->getId()});
    attack.blockers.append({1, big->getId()});
    const QList<CombatIssue> issues = combatRestrictionIssues(game, server.library, {attack}, true);
    ASSERT_EQ(issues.size(), 1);
    EXPECT_EQ(issues[0].cardId, small->getId());
    EXPECT_TRUE(issues[0].reason.contains("can't block"));
}

TEST_F(T8_449Test, MayPlaySelectorReadsRememberedAndChosenNumber)
{
    startGame();
    const int me = players[0]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Gather", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();

    // The cards the Effect exiled and remembers, and whose mana value is at most the stamped 2.
    QSet<int> expected;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::EXILE)->getCards()) {
        const rules::CardFacts facts = serverrules::factsOf(server.library, card, true);
        ASSERT_TRUE(facts.cmcKnown);
        if (facts.cmc <= 2) {
            expected.insert(card->getId());
        }
    }
    ASSERT_FALSE(expected.isEmpty());
    QSet<int> granted;
    for (const serverrules::PlayPermission &p : permissions(me)) {
        granted.insert(p.cardId);
    }
    EXPECT_EQ(granted, expected);
}
