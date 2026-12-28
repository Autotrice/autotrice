/** @file t8_472_one_of_each_sacrifice_and_choosing_a_test.cpp
 *  @brief t8-472: `SacEachValid$` sacrifices one card of each `&` part of the set, and an `UnlockDoor` link picks
 *         its Room from `Choices$` instead of a target. Scripts are made-up cards in Forge syntax.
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

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// `RNG_Abstract *rng` is referenced by the linked server library; the test binary provides it.
RNG_Abstract *rng = nullptr;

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
    {"lobby", "Name:Test Lobby\nManaCost:1 W\nTypes:Enchantment Room\nAlternateMode:Split\n\nALTERNATE\n\n"
              "Name:Test Cellar\nManaCost:2 B\nTypes:Enchantment Room\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // An artifact land matches both parts of `Artifact & Land`.
    {"monument", "Name:Test Monument\nManaCost:2\nTypes:Artifact Land\n"},
    {"key", "Name:Test Key\nManaCost:0\nTypes:Artifact\n"
            "A:AB$ UnlockDoor | Cost$ 0 | Mode$ Unlock | Choices$ Room.YouCtrl+!FullyUnlocked\n"},
    {"collapse", "Name:Test Collapse\nManaCost:3 R\nTypes:Sorcery\n"
                 "A:SP$ Sacrifice | Defined$ You | SacValid$ Artifact & Land | Amount$ 1 | SacEachValid$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Lobby", "Test Lobby", "Test Key", "Test Collapse", "Test Monument", "Test Golem"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8472Test : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int count(Server_Player *player, const char *zoneName, const char *name = nullptr)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += name == nullptr || card->getName() == name ? 1 : 0;
        }
        return n;
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name).
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Casts "Test Lobby" as @p face (stack, then resolve) and returns the permanent on the battlefield.
    Server_Card *castRoom(const char *face)
    {
        Server_Card *card = place(players[0], "Test Lobby", ZoneNames::HAND);
        GameCommand cast;
        auto *move = cast.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(players[0]->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        CardToMove *item = move->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        item->set_active_face(face); // the client names the half it casts
        move->set_target_player_id(players[0]->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        GameEventStorage castGes;
        EXPECT_EQ(players[0]->processGameCommand(cast, rc, castGes), Response::RespOk);
        castGes.sendToGame(game);
        GameCommand resolveCmd;
        auto *cmd = resolveCmd.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        cmd->set_face_name(face);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(resolveCmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return zone(players[0], ZoneNames::TABLE)->getCards().isEmpty()
                   ? nullptr
                   : zone(players[0], ZoneNames::TABLE)->getCards().last();
    }

    Response::ResponseCode setFace(Server_Card *card, const char *face)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrActiveFace);
        cmd->set_attr_value(face);
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoCmd()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Activates ability @p index of @p source and returns the ability card now on the stack.
    Server_Card *activate(Server_Card *source, int index)
    {
        Command_ActivateAbility command;
        command.set_card_id(source->getId());
        command.set_ability_index(index);
        GameEventStorage ges;
        if (players[0]->cmdActivateAbility(command, rc, ges) != Response::RespOk) {
            return nullptr;
        }
        ges.sendToGame(game);
        return zone(players[0], ZoneNames::STACK)->getCards().isEmpty()
                   ? nullptr
                   : zone(players[0], ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// The prompt the resolve stopped to ask the responder, or an empty one.
    static ServerInfo_Prompt promptOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext).prompt();
            }
        }
        return {};
    }

    /// The index of the option that names card @p card in @p prompt, or -1.
    static int optionFor(const ServerInfo_Prompt &prompt, const Server_Card *card)
    {
        for (int i = 0; i < prompt.options_size(); ++i) {
            if (prompt.options(i).card_id() == card->getId()) {
                return i;
            }
        }
        return -1;
    }
};

// ---- The parse-side reasons ----------------------------------------------------------------

TEST(T8472Support, SacEachValidSplitsTheSacrificedSet)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ Sacrifice | Defined$ Opponent | SacValid$ Artifact & Land | SacEachValid$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ Sacrifice | Defined$ Opponent | SacValid$ Creature.Artifact & Creature.nonArtifact | "
                  "SacEachValid$ True")),
              QStringList{});
    // Without SacEachValid$ a `&` is not a selector the server reads.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Sacrifice | Defined$ Opponent | SacValid$ Artifact & Land"))
                     .isEmpty());
    // Only a plain boolean is read.
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse("SP$ Sacrifice | Defined$ Opponent | SacValid$ Artifact | SacEachValid$ X"))
                     .isEmpty());
}

TEST(T8472Support, UnlockDoorReadsAChoicesRoomWithoutATarget)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ UnlockDoor | Mode$ Unlock | Choices$ Room.YouCtrl+!FullyUnlocked")),
        QStringList{});
    // A selector the server does not understand is still refused.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ UnlockDoor | Mode$ Unlock | Choices$ Artifact & Land")).isEmpty());
    // Neither a target nor a choice: nothing names the Room.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ UnlockDoor | Mode$ Unlock")).isEmpty());
}

// ---- SacEachValid on the server ------------------------------------------------------------

TEST_F(T8472Test, SacEachValidAsksForEachPartAndSacrificesTogether)
{
    startGame();
    Server_Card *monument = place(players[0], "Test Monument", ZoneNames::TABLE); // artifact land: matches both
    Server_Card *golem = place(players[0], "Test Golem", ZoneNames::TABLE);       // artifact
    Server_Card *forest = place(players[0], "Forest", ZoneNames::TABLE);          // land
    ASSERT_TRUE(monument && golem && forest);
    Server_Card *spell = place(players[0], "Test Collapse", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const ServerInfo_Prompt ask = promptOf(ges);
    ASSERT_EQ(ask.kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(ask.responder_player_id(), players[0]->getPlayerId()) << "the affected player chooses";
    // The artifact part offers the artifact land and the golem; the forest is a land only.
    EXPECT_EQ(ask.options_size(), 2);
    EXPECT_GE(optionFor(ask, monument), 0);
    EXPECT_GE(optionFor(ask, golem), 0);
    EXPECT_EQ(optionFor(ask, forest), -1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 3) << "nothing leaves until answered";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt_id(), {unsigned(optionFor(ask, monument))}, done), Response::RespOk);
    // The land part had one candidate (the forest) and asked nothing.
    EXPECT_EQ(promptOf(done).options_size(), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Monument"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Forest"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Golem"), 1) << "the golem was not picked";
    // One undo brings both sacrificed permanents back.
    ASSERT_EQ(undoCmd(), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Monument"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Forest"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Monument"), 0);
}

TEST_F(T8472Test, APartWithOneMatchingPermanentIsStillSacrificed)
{
    startGame();
    place(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Collapse", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(promptOf(ges).options_size(), 0) << "one candidate per part: nothing to choose";
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Forest"), 1);
}

TEST_F(T8472Test, OnePermanentFillsOnlyOnePart)
{
    startGame();
    place(players[0], "Test Monument", ZoneNames::TABLE); // artifact land, and nothing else
    Server_Card *spell = place(players[0], "Test Collapse", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(promptOf(ges).options_size(), 0);
    // It filled the artifact part, so the land part had nothing left to take.
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Monument"), 1);
}

// ---- UnlockDoor with a Choices$ Room -------------------------------------------------------

TEST_F(T8472Test, UnlockDoorChoicesAsksTheControllerWhichRoom)
{
    startGame();
    Server_Card *room = castRoom("Test Lobby");
    ASSERT_NE(room, nullptr);
    ASSERT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});
    place(players[0], "Test Lobby", ZoneNames::TABLE); // a second Room: the pick needs asking
    Server_Card *key = place(players[0], "Test Key", ZoneNames::TABLE);
    ASSERT_NE(key, nullptr);
    Server_Card *ability = activate(key, 0);
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    const ServerInfo_Prompt ask = promptOf(ges);
    ASSERT_EQ(ask.kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(ask.responder_player_id(), players[0]->getPlayerId());
    EXPECT_EQ(ask.options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt_id(), {unsigned(optionFor(ask, room))}, done), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), (QStringList{"Test Lobby", "Test Cellar"}));
    EXPECT_EQ(room->getActiveFace(), QString("Test Cellar")) << "the newly unlocked half is the one evaluated";
    ASSERT_EQ(undoCmd(), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(room->getActiveFace(), QString("Test Lobby"));
}

TEST_F(T8472Test, UnlockDoorChoicesWithNoMatchingRoomDoesNothing)
{
    startGame();
    Server_Card *room = castRoom("Test Lobby");
    ASSERT_NE(room, nullptr);
    ASSERT_EQ(setFace(room, "Test Cellar"), Response::RespOk); // fully unlocked: no Room matches
    ASSERT_EQ(room->getUnlockedDoors().size(), 2);
    Server_Card *key = place(players[0], "Test Key", ZoneNames::TABLE);
    ASSERT_NE(key, nullptr);
    Server_Card *ability = activate(key, 0);
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_EQ(promptOf(ges).options_size(), 0);
    EXPECT_EQ(room->getUnlockedDoors().size(), 2);
}

} // namespace
