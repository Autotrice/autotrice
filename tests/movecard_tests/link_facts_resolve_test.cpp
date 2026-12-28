/** @file condition_gate_test.cpp
 *  @brief Tests for CONDITION-GATE: the generic ConditionPresent$ / ConditionDefined$ / ConditionCompare$ gate on a
 *         chain link (rules::LinkGate, linkgate::check), measured when the resolver plans the link. The spells are
 *         real Forge scripts (FORGE_CARDSFOLDER; skipped when unset); the permanents are made up.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// Made-up scripts: a move or a destroy of the target, then a gate on how that target was.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bounce", "Name:Test Bounce\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | SubAbility$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | LifeAmount$ 3 | Defined$ You | ConditionDefined$ Targeted | "
               "ConditionPresent$ Card.tapped\n"},
    {"smite", "Name:Test Smite\nManaCost:1 B\nTypes:Instant\n"
              "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | LifeAmount$ 3 | Defined$ You | ConditionDefined$ Targeted | "
              "ConditionPresent$ Card.tapped\n"},
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    // F1-5: a plain PutCounter behind another counter reads its gate when it is reached (the first counter counts).
    {"rally", "Name:Test Rally\nManaCost:G\nTypes:Sorcery\n"
              "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBMore\n"
              "SVar:DBMore:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 2 | "
              "ConditionPresent$ Creature.YouCtrl+powerGE3 | ConditionCompare$ GE1\n"},
    {"highrally", "Name:Test High Rally\nManaCost:G\nTypes:Sorcery\n"
                  "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBMore\n"
                  "SVar:DBMore:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 2 | "
                  "ConditionPresent$ Creature.YouCtrl+powerGE4 | ConditionCompare$ GE1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bounce", "Test Smite", "Test Shield", "Test Rally", "Test High Rally"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LinkFactsTest : public ::testing::Test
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

    static int handSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }
};

int counters(const Server_Card *card)
{
    int sum = 0;
    for (int value : card->getCounters()) {
        sum += value;
    }
    return sum;
}

bool afterReason(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(QLatin1String("condition:after-"))) {
            return true;
        }
    }
    return false;
}

QStringList reasonsOf(const rules::CardScriptLibrary &library, const char *name)
{
    QStringList all;
    const auto found = library.find(QString::fromLatin1(name));
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

} // namespace

TEST_F(LinkFactsTest, BouncedTappedTargetUsesLastKnownState)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Bounce").isEmpty())
        << reasonsOf(server.library, "Test Bounce").join(' ').toStdString();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setTapped(true);
    Server_Card *spell = put(players[0], "Test Bounce", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(life(players[0]), before + 3) << "it was tapped when it left";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(LinkFactsTest, BouncedUntappedTargetSkipsTheGain)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bounce", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(life(players[0]), before);
}

// A gate on the target of a Destroy is read before the Destroy runs: the target is judged as it was (CR 608.2h), not as
// the untapped card in the graveyard.
TEST_F(LinkFactsTest, DestroyedTappedTargetUsesLastKnownState)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Smite").isEmpty())
        << reasonsOf(server.library, "Test Smite").join(' ').toStdString();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setTapped(true);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(life(players[0]), before + 3) << "it was tapped when it was destroyed";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(LinkFactsTest, DestroyedUntappedTargetSkipsTheGain)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(life(players[0]), before);
}

// A regenerated permanent stays, tapped, so what it was before the Destroy isn't the answer: the spell stays manual.
TEST_F(LinkFactsTest, DestroyThenTappedStaysManualWhenTheTargetMayRegenerate)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], shield, bear), Response::RespOk);
    GameEventStorage shieldGes;
    ASSERT_EQ(resolve(players[0], shield, shieldGes), Response::RespOk) << refusalOf(shieldGes).toStdString();
    ASSERT_EQ(game->regenShieldsOf(1, bear->getId()), 1);

    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty()) << "the bear would regenerate, tapped";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << "a refusal changes nothing";
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 1);
    EXPECT_EQ(life(players[0]), before);
}

// The registered/plain PutCounter behind another counter: the gate is read after the first counter went on.
TEST_F(LinkFactsTest, PlainCounterBehindACounterReadsTheGateWhenReached)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE); // 2/2: 3/3 after the first counter
    Server_Card *spell = put(players[1], "Test Rally", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(counters(bear), 3) << "the gate counted the new 3/3, so the second counter went on too";
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(counters(bear), 0) << "both counters undo as one unit";
}

TEST_F(LinkFactsTest, PlainCounterBehindACounterSkipsWhenTheGateFails)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[1], "Test High Rally", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(counters(bear), 1) << "a 3/3 is not power 4: the second counter is skipped";
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(counters(bear), 0);
}
