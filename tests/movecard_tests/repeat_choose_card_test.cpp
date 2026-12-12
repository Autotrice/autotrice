/** @file repeat_choose_card_test.cpp
 *  @brief ChooseCard with Choices$ inside a RepeatEach over players: each iteration picks among that player's cards
 *         (RememberedPlayerCtrl, greatest power / mana value), and later links read what was remembered.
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Beast\nPT:3/3\n"},
    {"wall", "Name:Test Wall\nManaCost:4\nTypes:Creature Beast\nPT:0/5\n"},
    {"might", "Name:Test Might\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Opponent | "
              "RepeatSubAbility$ DBChoose | SubAbility$ DBSac\nSVar:DBChoose:DB$ ChooseCard | Defined$ "
              "Player.IsRemembered | Choices$ Creature.greatestPowerControlledByRemembered | Mandatory$ True | Reveal$ "
              "True | RememberChosen$ True\nSVar:DBSac:DB$ SacrificeAll | ValidCards$ Card.IsRemembered | SubAbility$ "
              "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"dig",
     "Name:Test Dig\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoose "
     "| SubAbility$ DBExile\nSVar:DBChoose:DB$ ChooseCard | Defined$ You | Choices$ Creature.RememberedPlayerCtrl | "
     "ChoiceZone$ Graveyard | Mandatory$ True | RememberChosen$ True\nSVar:DBExile:DB$ ChangeZoneAll | ChangeType$ "
     "Card.IsRemembered | Origin$ Graveyard | Destination$ Exile\n"},
    {"odd", "Name:Test Odd\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
            "DBChoose\nSVar:DBChoose:DB$ ChooseCard | Choices$ Creature.!RememberedPlayerCtrl | Mandatory$ True | "
            "RememberChosen$ True\n"},
    {"hubris",
     "Name:Test Hubris\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
     "DBChoose | SubAbility$ DBSac\nSVar:DBChoose:DB$ ChooseCard | Defined$ You | Choices$ Permanent | ChooseEach$ "
     "Artifact & Creature | ControlledByPlayer$ Remembered | RememberChosen$ True | Mandatory$ True | Reveal$ "
     "True\nSVar:DBSac:DB$ SacrificeAll | ValidCards$ Permanent.nonLand+!IsRemembered | SubAbility$ "
     "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

/// The real script of @p file ("r/rakdos_charm.txt"), or an empty string (FORGE_CARDSFOLDER unset).
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"s/soul_shatter.txt", "shatter"},
};

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Might", "Test Dig", "Test Odd", "Test Hubris", "Soul Shatter"}) {
        deck.addCard(name, "main");
    }
    for (const char *name : {"Test Bear", "Test Ogre", "Test Wall"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class RepeatChooseCardTest : public ::testing::Test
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
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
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

#define CAST(spell, name, p) Server_Card *spell = put(p, name, ZoneNames::STACK); ASSERT_NE(spell, nullptr)

namespace
{
QStringList namesIn(Server_Player *player, const char *name)
{
    QStringList out;
    for (const Server_Card *card : player->getZones().value(name)->getCards()) {
        out << card->getName();
    }
    out.sort();
    return out;
}
} // namespace

TEST_F(RepeatChooseCardTest, OpponentLosesTheirGreatestPowerCreature)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Ogre");
    put(players[1], "Test Bear");
    put(players[1], "Test Ogre");
    put(players[1], "Test Wall");
    CAST(spell, "Test Might", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(namesIn(players[1], ZoneNames::TABLE), (QStringList{"Test Bear", "Test Wall"}));
    EXPECT_EQ(namesIn(players[1], ZoneNames::GRAVE), QStringList{"Test Ogre"});
    EXPECT_EQ(namesIn(p, ZoneNames::TABLE), QStringList{"Test Ogre"});
}

TEST_F(RepeatChooseCardTest, TheIterationPlayerBreaksATie)
{
    startGame();
    Server_Player *p = players[0];
    put(players[1], "Test Ogre");
    put(players[1], "Test Ogre");
    CAST(spell, "Test Might", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], ask.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(namesIn(players[1], ZoneNames::TABLE), QStringList{"Test Ogre"});
    EXPECT_EQ(namesIn(players[1], ZoneNames::GRAVE), QStringList{"Test Ogre"});
}

TEST_F(RepeatChooseCardTest, SoulShatterTakesTheHighestManaValue)
{
    if (realScript("s/soul_shatter.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER unset";
    }
    startGame();
    Server_Player *p = players[0];
    put(players[1], "Test Bear");
    put(players[1], "Test Wall");
    put(players[1], "Test Ogre");
    CAST(spell, "Soul Shatter", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(namesIn(players[1], ZoneNames::GRAVE), QStringList{"Test Wall"});
}

TEST_F(RepeatChooseCardTest, CasterPicksFromEachGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Ogre", ZoneNames::GRAVE);
    CAST(spell, "Test Dig", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(namesIn(p, ZoneNames::EXILE), QStringList{"Test Bear"});
    EXPECT_EQ(namesIn(players[1], ZoneNames::EXILE), QStringList{"Test Ogre"});
}

TEST_F(RepeatChooseCardTest, OtherRememberedChoicesStayManual)
{
    startGame();
    Server_Player *p = players[0];
    put(players[1], "Test Bear");
    CAST(spell, "Test Odd", p);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(namesIn(players[1], ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_FALSE(requestOf(ges).has_prompt());
}

TEST_F(RepeatChooseCardTest, CasterKeepsOneOfEachTypeForEveryPlayer)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear");
    put(players[1], "Test Ogre");
    put(players[1], "Test Wall");
    put(players[1], "Forest");
    CAST(spell, "Test Hubris", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().options_size(), 2); // only the opponent's creatures; the caster's lone one is forced
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(namesIn(p, ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_EQ(namesIn(players[1], ZoneNames::TABLE).size(), 2); // the land and one creature
    EXPECT_EQ(namesIn(players[1], ZoneNames::GRAVE).size(), 1);
}
