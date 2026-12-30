/** @file history_entry_card_test.cpp
 *  @brief The resolve history entry of a single card carries its name and printing id; hidden or multi-card
 *         entries do not.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_flip_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_resolve_history_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>
#include <string>
#include <vector>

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

/// Keeps the last resolve history event it was sent.
class RecordingUserInterface : public Server_AbstractUserInterface
{
public:
    std::optional<Event_ResolveHistoryChanged> history;

    RecordingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            if (event.HasExtension(Event_ResolveHistoryChanged::ext)) {
                history = event.GetExtension(Event_ResolveHistoryChanged::ext);
            }
        }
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

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Gain", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HistoryEntryCardTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    RecordingUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("gain",
                                 "Name:Test Gain\nManaCost:1 G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new RecordingUserInterface(&server, users[i]);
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
        keepAllOpeningHands(game);
        game->setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// The first card called @p name in @p from; a card of the library is first put in hand.
    static Server_Card *find(Server_Player *player, const QString &name, const char *from)
    {
        if (qstrcmp(from, ZoneNames::HAND) == 0) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size(); ++i) {
                if (deck[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    break;
                }
            }
        }
        for (Server_Card *card : zone(player, from)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        for (auto *ui : uis) {
            ui->history.reset();
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode
    move(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        return send(player, command);
    }

    Response::ResponseCode tap(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value("1");
        return send(player, command);
    }

    /// The newest entry viewer @p viewer was sent.
    ServerInfo_ResolveHistoryEntry newest(int viewer) const
    {
        EXPECT_TRUE(uis[viewer]->history.has_value());
        if (!uis[viewer]->history || uis[viewer]->history->entries_size() == 0) {
            return ServerInfo_ResolveHistoryEntry();
        }
        return uis[viewer]->history->entries(uis[viewer]->history->entries_size() - 1);
    }
};

TEST_F(HistoryEntryCardTest, ATapEntryCarriesTheCardNameAndPrinting)
{
    Server_Card *forest = find(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(move(players[0], {forest}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    forest = find(players[0], "Forest", ZoneNames::TABLE);
    forest->setProviderId("prov-forest");
    ASSERT_EQ(tap(players[0], forest), Response::RespOk);
    for (int viewer : {0, 1}) {
        const auto entry = newest(viewer);
        EXPECT_EQ(entry.label(), "Tap Forest");
        EXPECT_EQ(entry.card_name(), "Forest");
        EXPECT_EQ(entry.card_provider_id(), "prov-forest");
    }
}

TEST_F(HistoryEntryCardTest, ACastEntryNamesTheCardForItsCasterOnly)
{
    Server_Card *spell = find(players[0], "Test Gain", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    spell->setProviderId("prov-gain");
    ASSERT_EQ(move(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(newest(0).label(), "Cast Test Gain");
    EXPECT_EQ(newest(0).card_name(), "Test Gain");
    EXPECT_EQ(newest(0).card_provider_id(), "prov-gain");
    // It came from a hand, so the opponent's label hides it and so do the card fields.
    EXPECT_FALSE(newest(1).has_card_name());
    EXPECT_FALSE(newest(1).has_card_provider_id());
    EXPECT_EQ(newest(1).label().find("Test Gain"), std::string::npos);
}

TEST_F(HistoryEntryCardTest, AResolveEntryCarriesTheSpellName)
{
    Server_Card *spell = find(players[0], "Test Gain", ZoneNames::HAND);
    spell->setProviderId("prov-gain");
    ASSERT_EQ(move(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(spell->getId());
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->CopyFrom(resolveCmd);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    for (int viewer : {0, 1}) {
        const auto entry = newest(viewer);
        EXPECT_EQ(entry.kind(), ServerInfo_ResolveHistoryEntry::SPELL);
        EXPECT_EQ(entry.card_name(), "Test Gain");
        EXPECT_EQ(entry.card_provider_id(), "prov-gain");
    }
}

TEST_F(HistoryEntryCardTest, AFaceDownCardLeavesTheFieldsEmpty)
{
    Server_Card *forest = find(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(move(players[0], {forest}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    forest = find(players[0], "Forest", ZoneNames::TABLE);
    forest->setFaceDown(true);
    forest->setProviderId("prov-forest");
    ASSERT_EQ(tap(players[0], forest), Response::RespOk);
    for (int viewer : {0, 1}) {
        const auto entry = newest(viewer);
        EXPECT_EQ(entry.label(), "Tap a card");
        EXPECT_FALSE(entry.has_card_name());
        EXPECT_FALSE(entry.has_card_provider_id());
    }
}

TEST_F(HistoryEntryCardTest, AMultiCardEntryLeavesTheFieldsEmpty)
{
    QList<Server_Card *> two;
    find(players[0], "Forest", ZoneNames::HAND); // draws one
    find(players[0], "Forest", ZoneNames::HAND); // and another
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == "Forest" && two.size() < 2) {
            two.append(card);
        }
    }
    ASSERT_EQ(two.size(), 2);
    ASSERT_EQ(move(players[0], two, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    for (int viewer : {0, 1}) {
        const auto entry = newest(viewer);
        if (viewer == 0) {
            EXPECT_EQ(entry.label().rfind("Play 2 cards", 0), 0u);
        }
        EXPECT_FALSE(entry.has_card_name());
        EXPECT_FALSE(entry.has_card_provider_id());
    }
}

} // namespace
