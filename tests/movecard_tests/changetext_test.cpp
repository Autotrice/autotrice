/** @file changetext_test.cpp
 *  @brief ChangeText: swap a colour or basic land type word.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"sleight", "Name:Test Sleight\nManaCost:U\nTypes:Instant\nA:SP$ ChangeText | ValidTgts$ Card | "
                "TgtZone$ Stack,Battlefield | TgtPrompt$ Choose target spell or permanent | Duration$ Permanent | "
                "ChangeColorWord$ Choose Choose\n"},
    {"hack", "Name:Test Hack\nManaCost:U\nTypes:Instant\nA:SP$ ChangeText | ValidTgts$ Card | "
             "TgtZone$ Stack,Battlefield | TgtPrompt$ Choose target spell or permanent | Duration$ Permanent | "
             "ChangeTypeWord$ ChooseBasicLandType ChooseBasicLandType\n"},
    {"slime", "Name:Test Slime\nManaCost:U\nTypes:Instant\nA:SP$ ChangeText | ValidTgts$ Card | "
              "TgtZone$ Stack,Battlefield | TgtPrompt$ Choose target spell or permanent | Duration$ Permanent | "
              "ChangeTypeWord$ ChooseCreatureType ChooseCreatureType\n"},
    {"ooze", "Name:Test Ooze\nManaCost:U\nTypes:Instant\nA:SP$ ChangeText | ValidTgts$ Card | "
             "TgtZone$ Stack,Battlefield | TgtPrompt$ Choose target spell or permanent | Duration$ Permanent | "
             "ChangeColorWord$ White Choose\n"},
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"spray", "Name:Test Spray\nManaCost:2 U\nTypes:Instant\nA:SP$ GenericChoice | ValidTgts$ Creature | "
              "Choices$ ChangeColor\nSVar:ChangeColor:DB$ ChangeText | Defined$ ParentTarget | ChangeColorWord$ "
              "Choose Choose | Duration$ Permanent | SpellDescription$ Change color\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Sleight", "main");
        deck.addCard("Test Hack", "main");
        deck.addCard("Test Slime", "main");
        deck.addCard("Test Ooze", "main");
        deck.addCard("Test Goblin", "main");
        deck.addCard("Test Spray", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangetextTest : public ::testing::Test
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

static Event_PromptRequest lastPrompt(const GameEventStorage &ges)
{
    Event_PromptRequest request;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            const Event_PromptRequest candidate = event.GetExtension(Event_PromptRequest::ext);
            if (candidate.prompt().options_size() > 0) {
                request = candidate;
            }
        }
    }
    return request;
}

QStringList labelsOf(const GameEventStorage &ges)
{
    QStringList labels;
    const Event_PromptRequest request = lastPrompt(ges);
    for (int i = 0; i < request.prompt().options_size(); ++i) {
        labels.append(QString::fromStdString(request.prompt().options(i).label()));
    }
    return labels;
}

bool answer(Server_Player *player, const GameEventStorage &ges, const QString &label, GameEventStorage &next)
{
    const Event_PromptRequest request = lastPrompt(ges);
    for (int i = 0; i < request.prompt().options_size(); ++i) {
        if (QString::fromStdString(request.prompt().options(i).label()) == label) {
            Command_PromptResponse response;
            response.set_prompt_id(request.prompt().prompt_id());
            response.add_option(i);
            ResponseContainer rc(0);
            return player->cmdPromptResponse(response, rc, next) == Response::RespOk;
        }
    }
    ADD_FAILURE() << "no option " << label.toStdString();
    return false;
}

Response::ResponseCode arrowTo(Server_Player *player, const Server_Card *spell, const Server_Card *card)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(card->getZone()->getName().toStdString());
    cmd.set_target_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

TEST_F(ChangetextTest, ColorWordSwapOnAPermanentAsksBothWordsAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sleight", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);
    ASSERT_TRUE(bear->getAnnotation().isEmpty());

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(labelsOf(ges), (QStringList{"white", "blue", "black", "red", "green"}));
    GameEventStorage second;
    ASSERT_TRUE(answer(players[0], ges, "black", second));
    EXPECT_EQ(labelsOf(second), (QStringList{"white", "blue", "red", "green"}))
        << "the replacement is a different word";
    GameEventStorage third;
    ASSERT_TRUE(answer(players[0], second, "blue", third));
    EXPECT_EQ(bear->getAnnotation(), QStringLiteral("Text change: black -> blue"));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(bear->getAnnotation().isEmpty());
}

TEST_F(ChangetextTest, BasicLandTypeSwapAddsToAnExistingNote)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    bear->setAnnotation(QStringLiteral("mine"));
    Server_Card *spell = put(players[0], "Test Hack", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(labelsOf(ges), (QStringList{"Plains", "Island", "Swamp", "Mountain", "Forest"}));
    GameEventStorage second;
    ASSERT_TRUE(answer(players[0], ges, "Swamp", second));
    GameEventStorage third;
    ASSERT_TRUE(answer(players[0], second, "Island", third));
    EXPECT_EQ(bear->getAnnotation(), QStringLiteral("mine\nText change: Swamp -> Island"));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(bear->getAnnotation(), QStringLiteral("mine"));
}

TEST_F(ChangetextTest, ParentTargetBehindAGenericChoiceAsksBothWordsAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Spray", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The mode prompt first, then the two word prompts of the ChangeText sub-link.
    GameEventStorage mode;
    ASSERT_TRUE(answer(players[0], ges, "Change color", mode));
    GameEventStorage first;
    ASSERT_TRUE(answer(players[0], mode, "black", first));
    GameEventStorage second;
    ASSERT_TRUE(answer(players[0], first, "blue", second));
    EXPECT_EQ(bear->getAnnotation(), QStringLiteral("Text change: black -> blue"));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(bear->getAnnotation().isEmpty());
}

TEST_F(ChangetextTest, TargetsASpellOnTheStack)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *spell = put(players[0], "Test Sleight", ZoneNames::STACK);
    ASSERT_NE(theirs, nullptr);
    ASSERT_EQ(arrowTo(players[0], spell, theirs), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_TRUE(answer(players[0], ges, "green", second));
    GameEventStorage third;
    ASSERT_TRUE(answer(players[0], second, "red", third));
    EXPECT_EQ(theirs->getAnnotation(), QStringLiteral("Text change: green -> red"));
}

TEST_F(ChangetextTest, AutomationOffChangesNothing)
{
    startGame(false, false);
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sleight", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(bear->getAnnotation().isEmpty());
    EXPECT_EQ(lastPrompt(ges).prompt().options_size(), 0);
}

bool cancelPrompt(Server_Player *player, const GameEventStorage &ges, GameEventStorage &next)
{
    Command_PromptResponse response;
    response.set_prompt_id(lastPrompt(ges).prompt().prompt_id());
    response.set_cancel(true);
    ResponseContainer rc(0);
    return player->cmdPromptResponse(response, rc, next) == Response::RespOk;
}

TEST_F(ChangetextTest, NoTargetRefusesWithoutAGap)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Sleight", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(lastPrompt(ges).prompt().options_size(), 0);
    EXPECT_TRUE(game->gapRecorder().empty()) << "the player only has to draw the target";
}

TEST_F(ChangetextTest, TargetLeftTheBattlefieldBeforeResolveChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sleight", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);
    // The target leaves the battlefield before the spell resolves.
    {
        CardToMove move;
        move.set_card_id(bear->getId());
        GameEventStorage moveGes;
        players[1]->moveCard(moveGes, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                             0, 0);
    }
    bear->setAnnotation(QStringLiteral("keep"));
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(lastPrompt(ges).prompt().options_size(), 0);
    EXPECT_EQ(bear->getAnnotation(), QStringLiteral("keep"));
}

TEST_F(ChangetextTest, CreatureTypeSwapAsksBothWordsAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Slime", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The creature types the card scripts name: the bear and the goblin.
    EXPECT_TRUE(labelsOf(ges).contains("Bear")) << labelsOf(ges).join(',').toStdString();
    EXPECT_TRUE(labelsOf(ges).contains("Goblin")) << labelsOf(ges).join(',').toStdString();
    GameEventStorage second;
    ASSERT_TRUE(answer(players[0], ges, "Bear", second));
    EXPECT_FALSE(labelsOf(second).contains("Bear")) << "the replacement is a different word";
    GameEventStorage third;
    ASSERT_TRUE(answer(players[0], second, "Goblin", third));
    EXPECT_EQ(bear->getAnnotation(), QStringLiteral("Text change: Bear -> Goblin"));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(bear->getAnnotation().isEmpty());
}

TEST_F(ChangetextTest, UnsupportedFormReachingResolveIsRefusedAndRecorded)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Ooze", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(lastPrompt(ges).prompt().options_size(), 0) << "no word prompt for an unsupported form";
    EXPECT_TRUE(bear->getAnnotation().isEmpty());
    EXPECT_FALSE(game->gapRecorder().empty());
}

TEST_F(ChangetextTest, CancellingTheFirstPromptChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sleight", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage cancelled;
    EXPECT_TRUE(cancelPrompt(players[0], ges, cancelled));
    EXPECT_EQ(lastPrompt(cancelled).prompt().options_size(), 0) << "no second prompt";
    EXPECT_TRUE(bear->getAnnotation().isEmpty());
}

TEST_F(ChangetextTest, CancellingTheSecondPromptChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sleight", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_TRUE(answer(players[0], ges, "black", second));
    GameEventStorage cancelled;
    EXPECT_TRUE(cancelPrompt(players[0], second, cancelled));
    EXPECT_TRUE(bear->getAnnotation().isEmpty());
}

TEST_F(ChangetextTest, UndoIsRefusedAfterTheAnnotationWasEditedByHand)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sleight", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_TRUE(answer(players[0], ges, "black", second));
    GameEventStorage third;
    ASSERT_TRUE(answer(players[0], second, "blue", third));
    bear->setAnnotation(QStringLiteral("edited"));

    GameEventStorage undone;
    EXPECT_NE(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(bear->getAnnotation(), QStringLiteral("edited"));
}

TEST_F(ChangetextTest, UndoIsRefusedAfterTheCardLeftItsZone)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sleight", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_TRUE(answer(players[0], ges, "black", second));
    GameEventStorage third;
    ASSERT_TRUE(answer(players[0], second, "blue", third));

    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[1]->moveCard(moveGes, zone(players[1], ZoneNames::TABLE), {&move},
                                   zone(players[1], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage undone;
    EXPECT_NE(undoResolve(players[0], undone), Response::RespOk);
}

} // namespace
