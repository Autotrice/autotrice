// t8-816: Omen of Fire: a ChangeZoneAll that returns Islands, then a sacrifice loop that reads white permanents and
// Plains only. The Islands can't be what the loop reads, so the loop is not stale after the bounce. The parser test
// judges the made-up script; the server tests run it, and keep it manual when a returned land is what the loop reads.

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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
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
QStringList reasonsOfText(const QString &text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

QString omen(const QString &changeType,
             const QString &sacValid = "Plains,Permanent.White",
             const QString &count = "Count$Valid Permanent.White+RememberedPlayerCtrl")
{
    return "Name:Test\nManaCost:3 R R\nTypes:Instant\n"
           "A:SP$ ChangeZoneAll | ChangeType$ " +
           changeType +
           " | Origin$ Battlefield | Destination$ Hand | SubAbility$ DBSac\n"
           "SVar:DBSac:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSacEach\n"
           "SVar:DBSacEach:DB$ Sacrifice | Defined$ Player.IsRemembered | Amount$ OppX | SacValid$ " +
           sacValid + "\nSVar:OppX:" + count + "\n";
}
} // namespace

TEST(T8816OmenOfFire, IslandsBouncedBeforeAWhiteAndPlainsSacrificeIsAccepted)
{
    const QStringList got = reasonsOfText(omen("Island"));
    EXPECT_TRUE(got.isEmpty());
}

TEST(T8816OmenOfFire, AMoveThatMayTakeWhatTheLoopReadsStaysManual)
{
    EXPECT_FALSE(reasonsOfText(omen("Plains")).isEmpty());              // the Plains are sacrificed
    EXPECT_FALSE(reasonsOfText(omen("Land")).isEmpty());                // any land, colour unknown
    EXPECT_FALSE(reasonsOfText(omen("Island", "Permanent")).isEmpty()); // any permanent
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
    {"omen_test",
     "Name:Omen Test\nManaCost:3 R R\nTypes:Instant\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Island | Origin$ Battlefield | Destination$ Hand | SubAbility$ DBSac\n"
     "SVar:DBSac:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSacEach\n"
     "SVar:DBSacEach:DB$ Sacrifice | Defined$ Player.IsRemembered | Amount$ OppX | "
     "SacValid$ Plains,Permanent.White\n"
     "SVar:OppX:Count$Valid Permanent.White+RememberedPlayerCtrl\n"},
    {"island", "Name:Test Island\nManaCost:no cost\nTypes:Basic Land Island\n"},
    {"white_island", "Name:White Island\nManaCost:no cost\nColors:white\nTypes:Land Island\n"},
    {"white_bear", "Name:White Bear\nManaCost:1 W\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Omen Test", "main");
        deck.addCard("Test Island", "main");
        deck.addCard("White Island", "main");
        deck.addCard("White Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OmenOfFireServerTest : public ::testing::Test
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
        keepAllOpeningHands(game);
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

int count(Server_Player *player, const char *zone, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
        n += card->getName() == name;
    }
    return n;
}

TEST_F(OmenOfFireServerTest, TheIslandsReturnAndEachPlayerSacrificesTheirWhiteCreature)
{
    for (Server_Player *p : players) {
        ASSERT_NE(put(p, "Test Island", ZoneNames::TABLE), nullptr);
        ASSERT_NE(put(p, "White Bear", ZoneNames::TABLE), nullptr);
    }
    Server_Card *omen = put(players[0], "Omen Test", ZoneNames::STACK);
    ASSERT_NE(omen, nullptr);
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(omen->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const auto code = players[0]->processGameCommand(command, rc, ges);
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(refusals(ges), "");
    for (Server_Player *p : players) {
        EXPECT_EQ(count(p, ZoneNames::TABLE, "Test Island"), 0);
        EXPECT_EQ(count(p, ZoneNames::HAND, "Test Island"), 1);
        EXPECT_EQ(count(p, ZoneNames::TABLE, "White Bear"), 0);
        EXPECT_EQ(count(p, ZoneNames::GRAVE, "White Bear"), 1);
    }
    // Undo puts every card back where it was.
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    for (Server_Player *p : players) {
        EXPECT_EQ(count(p, ZoneNames::TABLE, "Test Island"), 1);
        EXPECT_EQ(count(p, ZoneNames::HAND, "Test Island"), 0);
        EXPECT_EQ(count(p, ZoneNames::TABLE, "White Bear"), 1);
        EXPECT_EQ(count(p, ZoneNames::GRAVE, "White Bear"), 0);
    }
}

TEST_F(OmenOfFireServerTest, AWhiteIslandIsWhatTheLoopReadsSoTheSpellIsLeftToThePlayers)
{
    ASSERT_NE(put(players[1], "White Island", ZoneNames::TABLE), nullptr);
    Server_Card *omen = put(players[0], "Omen Test", ZoneNames::STACK);
    ASSERT_NE(omen, nullptr);
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(omen->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    // The resolve is refused (nothing moves), not run wrongly.
    EXPECT_NE(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "White Island"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "White Island"), 0);
}

} // namespace
