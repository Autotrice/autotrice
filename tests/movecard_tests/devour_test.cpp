/** @file devour_test.cpp
 *  @brief Tests for the Devour keyword (DEVOUR): sacrifice prompt, named +1/+1 counters, P/T, a counter-reading
 *         upkeep trigger, decline, type variants, undo and automation-off. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <memory>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"protected", "Name:Test Protected\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                  "S:Mode$ CantSacrifice | ValidCard$ Card.Self\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"devourer", "Name:Test Devourer\nManaCost:3 R\nTypes:Creature Dragon\nPT:1/1\nK:Devour:2\n"
                 "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigTok | "
                 "TriggerDescription$ At the beginning of your upkeep, create a token for each +1/+1 counter.\n"
                 "SVar:TrigTok:DB$ Token | TokenScript$ w_1_1_test | TokenAmount$ X\n"
                 "SVar:X:Count$CardCounters.P1P1\n"},
    {"artifactdevourer",
     "Name:Test Artifact Devourer\nManaCost:3\nTypes:Creature Construct\nPT:1/1\nK:Devour:1:Artifact\n"},
    {"xdevourer", "Name:Test X Devourer\nManaCost:3\nTypes:Creature Beast\nPT:1/1\n"
                  "K:Devour:X::, where X is the number of creatures devoured this way\nSVar:X:Count$Devoured Card\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Bear", "Test Rock", "Test Protected", "Test Devourer",
                             "Test Devourer", "Test Artifact Devourer", "Test X Devourer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DevourTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript(
            "w_1_1_test", "Name:Test Soldier Token\nColors:white\nTypes:Creature Soldier\nPT:1/1\nOracle:\n");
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    std::unique_ptr<GameEventStorage> last; ///< the events of the last send()

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        last = std::make_unique<GameEventStorage>();
        return player->processGameCommand(command, rc, *last);
    }

    /// The notices of type @p type among the events of the last send().
    QList<Event_GameLogNotice> noticesOf(Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> out;
        if (!last) {
            return out;
        }
        for (const auto *item : last->getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                out.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
        return out;
    }

    /// A command that changes nothing on the board, so any notices in it come from the SBA pass.
    void say(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_GameSay::ext)->set_message("hi");
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// Like put(), but without a command, so the server does no SBA pass until the next command.
    Server_Card *putQuiet(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, zone(player, ZoneNames::TABLE), 0, 0),
                          Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }

    void setPt(Server_Player *player, Server_Card *card, const char *value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrPT);
        cmd->set_attr_value(value);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    void attach(Server_Player *owner, Server_Card *aura, Server_Card *target)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    /// Sets a named counter with a client's Command_SetCardCounter, so the server recomputes P/T afterwards.
    void counter(Server_Player *player, Server_Card *card, const char *type, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type(type);
        cmd->set_counter_value(value);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    QList<SbaFinding> sbas()
    {
        return computeAdvisorySbas(game, server.library);
    }

    QList<SbaFinding> sbasOfKind(SbaFinding::Kind kind)
    {
        QList<SbaFinding> out;
        for (const SbaFinding &finding : sbas()) {
            if (finding.kind == kind) {
                out.append(finding);
            }
        }
        return out;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }
};


int p1p1(const Server_Card *card)
{
    return card->getCounter(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("+1/+1")));
}

TEST_F(DevourTest, DevouringTwoCreaturesGivesFourCountersTheirPTAndAnUpkeepTriggerReadsThem)
{
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *dragon = put(players[0], "Test Devourer");
    ASSERT_NE(dragon, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->enterDevour);
    EXPECT_EQ(pending->spec.min, 0);
    EXPECT_EQ(pending->spec.options.size(), 3); // not itself
    ASSERT_EQ(answer(players[0], {0, 1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(p1p1(dragon), 4);
    EXPECT_EQ(dragon->getPT(), QString("5/5"));
    // The counters are read by an upkeep trigger's amount.
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offer = c;
        }
    }
    ASSERT_NE(offer, nullptr);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(offer->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolveCmd, rc, ges), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Soldier Token"), 4);
}

TEST_F(DevourTest, DecliningLeavesNoCounters)
{
    put(players[0], "Test Bear");
    Server_Card *dragon = put(players[0], "Test Devourer");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {}), Response::RespOk);
    EXPECT_EQ(p1p1(dragon), 0);
    EXPECT_EQ(dragon->getPT(), QString("1/1"));
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(DevourTest, UndoRestoresTheCreaturesAndTheCounters)
{
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *dragon = put(players[0], "Test Devourer");
    ASSERT_EQ(answer(players[0], {0, 1}), Response::RespOk);
    ASSERT_EQ(p1p1(dragon), 4);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(p1p1(dragon), 0);
    EXPECT_FALSE(game->hasResolveHistory()); // one record, one undo
}

TEST_F(DevourTest, NothingToSacrificeAsksNothing)
{
    Server_Card *dragon = put(players[0], "Test Devourer");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(dragon), 0);
}

TEST_F(DevourTest, OtherPlayersCreaturesAreNotOffered)
{
    put(players[1], "Test Bear");
    put(players[0], "Test Devourer");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(DevourTest, ArtifactVariantOffersOnlyArtifacts)
{
    put(players[0], "Test Bear");
    put(players[0], "Test Rock");
    Server_Card *construct = put(players[0], "Test Artifact Devourer");
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 1);
    EXPECT_EQ(pending->spec.options[0].label, QString("Test Rock"));
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(p1p1(construct), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Rock"), 1);
}

TEST_F(DevourTest, UnreadableVariantStaysManualWithAReason)
{
    put(players[0], "Test Bear");
    put(players[0], "Test X Devourer");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    bool seen = false;
    for (const Event_GameLogNotice &n : noticesOf(Event_GameLogNotice::RESOLVE_REFUSED)) {
        seen = seen || QString::fromStdString(n.reason()).contains("Devour");
    }
    EXPECT_TRUE(seen);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(DevourTest, AutomationOffAutomatesNothing)
{
    delete game;
    game = nullptr;
    startGame(false);
    put(players[0], "Test Bear");
    put(players[0], "Test Devourer");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

} // namespace

TEST_F(DevourTest, CreatureThatCantBeSacrificedIsNotOffered)
{
    Server_Card *shielded = put(players[0], "Test Protected");
    ASSERT_NE(shielded, nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    put(players[0], "Test Devourer");
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.options.size(), 1); // only the Bear
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Protected"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(DevourTest, OnlyUnsacrificeableCreatureAsksNothing)
{
    put(players[0], "Test Protected");
    put(players[0], "Test Devourer");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}
