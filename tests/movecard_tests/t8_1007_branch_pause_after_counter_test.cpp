// t8-1007: a Branch whose count an earlier PutCounter changes is planned after a pause (Strixhaven Stadium): the
// parser accepts the real trigger, and the server runs the same chain from an activated ability.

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

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList all;
    for (const rules::AbilitySupport &ability : support.abilities) {
        all.append(ability.reasons);
    }
    return all;
}

const QString kStadium = QStringLiteral(
    "Name:Strixhaven Stadium\nManaCost:3\nTypes:Artifact\n"
    "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Opponent | CombatDamage$ True | "
    "Execute$ TrigPutCounter | TriggerZones$ Battlefield\n"
    "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ POINT | CounterNum$ 1 | SubAbility$ DBBranch\n"
    "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE10 | "
    "TrueSubAbility$ DBRemoveAll\n"
    "SVar:DBRemoveAll:DB$ RemoveCounter | Defined$ Self | CounterType$ POINT | CounterNum$ All | "
    "SubAbility$ DBLosesGame\n"
    "SVar:DBLosesGame:DB$ LosesGame | Defined$ TriggeredTarget\n"
    "SVar:X:Count$CardCounters.POINT\n");
} // namespace

TEST(T8_1007BranchPauseAfterCounter, ABranchWhoseArmDoesNotAskNoLongerReportsBranchAfterPutCounter)
{
    QString quiet = kStadium;
    quiet.replace(QStringLiteral("DB$ LosesGame | Defined$ TriggeredTarget"),
                  QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 5"));
    EXPECT_FALSE(reasonsOf(quiet).contains(QStringLiteral("branch:after-putcounter")))
        << reasonsOf(quiet).join(' ').toStdString();
}

TEST(T8_1007BranchPauseAfterCounter, StrixhavenStadiumIsNoLongerRefusedForItsLosesGameArm)
{
    EXPECT_FALSE(reasonsOf(kStadium).contains(QStringLiteral("branch:after-putcounter")))
        << reasonsOf(kStadium).join(' ').toStdString();
}

TEST(T8_1007BranchPauseAfterCounter, ABranchAfterAnEarlierNonCounterWriteStaysManual)
{
    QString other = kStadium;
    other.replace(QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ POINT | CounterNum$ 1"),
                  QStringLiteral("DB$ Draw | NumCards$ 1"));
    other.replace(QStringLiteral("Count$CardCounters.POINT"), QStringLiteral("Count$ValidHand Card.YouCtrl"));
    EXPECT_TRUE(reasonsOf(other).contains(QStringLiteral("branch:after-draw")))
        << reasonsOf(other).join(' ').toStdString();
}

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
};

const char *kScripts[][2] = {
    {"stadium",
     "Name:Test Stadium\nManaCost:3\nTypes:Artifact\n"
     "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ POINT | CounterNum$ 1 | SubAbility$ DBBranch\n"
     "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE10 | "
     "TrueSubAbility$ DBRemoveAll\n"
     "SVar:DBRemoveAll:DB$ RemoveCounter | Defined$ Self | CounterType$ POINT | CounterNum$ All | "
     "SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"
     "SVar:X:Count$CardCounters.POINT\n"},
    {"loser", "Name:Test Loser\nManaCost:3\nTypes:Artifact\n"
              "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ POINT | CounterNum$ 1 | SubAbility$ DBBranch\n"
              "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE10 | "
              "TrueSubAbility$ DBRemoveAll\n"
              "SVar:DBRemoveAll:DB$ RemoveCounter | Defined$ Self | CounterType$ POINT | CounterNum$ All | "
              "SubAbility$ DBLosesGame\n"
              "SVar:DBLosesGame:DB$ LosesGame | Defined$ Player.Opponent\n"
              "SVar:X:Count$CardCounters.POINT\n"},
    {"island", "Name:Test Island\nManaCost:no cost\nTypes:Basic Land Island\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Stadium", "main");
        deck.addCard("Test Loser", "main");
        deck.addCard("Test Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StadiumServerTest : public ::testing::Test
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
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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
        ASSERT_EQ(game->getActivePlayer(), 0);
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(3); // main phase, for the sorceries
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        Server_CardZone *from = card->getZone();
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(
            from->getName() == ZoneNames::DECK ? int(from->getCards().indexOf(card)) : card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << "the card did not move";
        return nullptr;
    }

    /// Moves the first card called @p name from @p player's library.
    static Server_Card *put(Server_Player *player, const QString &name, const char *toZone)
    {
        for (Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            if (card->getName() == name) {
                return move(player, card, toZone);
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }
};

std::string refusals(const GameEventStorage &ges)
{
    std::string out;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            out += event.GetExtension(Event_GameLogNotice::ext).reason();
        }
    }
    return out;
}

/// Activates the stadium's first ability and resolves it.
void runStadium(Server_Player *player, Server_Card *stadium, GameEventStorage &ges)
{
    Command_ActivateAbility activate;
    activate.set_card_id(stadium->getId());
    activate.set_ability_index(0);
    activate.set_pay_cost(false);
    ResponseContainer rc(0);
    ASSERT_EQ(player->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    Server_Card *token = player->getZones().value(ZoneNames::STACK)->getCards().last();
    Command_ResolveCard resolve;
    resolve.set_card_id(token->getId());
    ResponseContainer rc2(0);
    ASSERT_EQ(player->cmdResolveCard(resolve, rc2, ges), Response::RespOk);
}

int life(Server_Player *player)
{
    return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

TEST_F(StadiumServerTest, TheTenthCounterTriggersTheArmAfterItLands)
{
    Server_Card *stadium = put(players[0], "Test Stadium", ZoneNames::TABLE);
    ASSERT_NE(stadium, nullptr);
    ASSERT_TRUE(stadium->setCounterByType(QStringLiteral("POINT"), 9));
    const int lifeBefore = life(players[0]);
    GameEventStorage ges;
    runStadium(players[0], stadium, ges);
    EXPECT_EQ(refusals(ges).find("by hand"), std::string::npos) << refusals(ges);
    EXPECT_EQ(stadium->getCounter(stadium->counterIdForType(QStringLiteral("POINT"))), 0);
    EXPECT_EQ(life(players[0]), lifeBefore + 5);
}

TEST_F(StadiumServerTest, TheNinthCounterDoesNothingElse)
{
    Server_Card *stadium = put(players[0], "Test Stadium", ZoneNames::TABLE);
    ASSERT_NE(stadium, nullptr);
    ASSERT_TRUE(stadium->setCounterByType(QStringLiteral("POINT"), 8));
    const int lifeBefore = life(players[0]);
    GameEventStorage ges;
    runStadium(players[0], stadium, ges);
    EXPECT_EQ(refusals(ges).find("by hand"), std::string::npos) << refusals(ges);
    EXPECT_EQ(stadium->getCounter(stadium->counterIdForType(QStringLiteral("POINT"))), 9);
    EXPECT_EQ(life(players[0]), lifeBefore);
}

TEST_F(StadiumServerTest, TheTenthCounterRemovesThemAllAndOffersTheOpponentTheLoss)
{
    Server_Card *loser = put(players[0], "Test Loser", ZoneNames::TABLE);
    ASSERT_NE(loser, nullptr);
    ASSERT_TRUE(loser->setCounterByType(QStringLiteral("POINT"), 9));
    GameEventStorage ges;
    runStadium(players[0], loser, ges);
    EXPECT_EQ(refusals(ges).find("by hand"), std::string::npos) << refusals(ges);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the opponent is asked to concede";
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId());
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    answer.add_option(1); // keep playing
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[1]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(loser->getCounter(loser->counterIdForType(QStringLiteral("POINT"))), 0);
    EXPECT_FALSE(players[1]->getConceded());
}

TEST_F(StadiumServerTest, TheNinthCounterOffersNoLoss)
{
    Server_Card *loser = put(players[0], "Test Loser", ZoneNames::TABLE);
    ASSERT_NE(loser, nullptr);
    ASSERT_TRUE(loser->setCounterByType(QStringLiteral("POINT"), 8));
    GameEventStorage ges;
    runStadium(players[0], loser, ges);
    EXPECT_EQ(refusals(ges).find("by hand"), std::string::npos) << refusals(ges);
    EXPECT_EQ(loser->getCounter(loser->counterIdForType(QStringLiteral("POINT"))), 9);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
