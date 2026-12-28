/** @file protection_choices_test.cpp
 *  @brief Protection with a choice of colours, colorless or card types: the prompt, the keyword granted, what it
 *         stops, the end of the grant and undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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

const char *kScripts[][2] = {
    {"mix", "Name:Test Mix Ward\nManaCost:W\nTypes:Instant\nA:SP$ Protection | ValidTgts$ Creature.YouCtrl | Gains$ "
            "Choice | Choices$ AnyColor,Artifact,colorless\n"},
    {"typ", "Name:Test Type Ward\nManaCost:W\nTypes:Instant\nA:SP$ Protection | ValidTgts$ Creature.YouCtrl | Gains$ "
            "Choice | Choices$ CardType\n"},
    {"col", "Name:Test Color Ward\nManaCost:W\nTypes:Instant\nA:SP$ Protection | ValidTgts$ Creature.YouCtrl | Gains$ "
            "Choice | Choices$ AnyColor\n"},
    {"bad", "Name:Test Bad Ward\nManaCost:W\nTypes:Instant\nA:SP$ Protection | ValidTgts$ Creature.YouCtrl | Gains$ "
            "Choice | Choices$ AnyColor,Vampire\n"},
    {"opt", "Name:Test Opt Ward\nManaCost:W\nTypes:Instant\nA:SP$ Protection | ValidTgts$ Creature.YouCtrl | "
            "TargetMin$ 0 | TargetMax$ 1 | Gains$ red\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:3/3\n"},
    {"drone", "Name:Test Drone\nManaCost:3\nTypes:Creature Eldrazi\nPT:3/3\n"},
    {"redbolt", "Name:Test Red Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | "
                "TgtPrompt$ Choose a creature\n"},
    {"redsorc", "Name:Test Red Burn\nManaCost:R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | "
                "TgtPrompt$ Choose a creature\n"},
    {"artbolt", "Name:Test Art Bolt\nManaCost:2\nTypes:Artifact Instant\nA:SP$ DealDamage | ValidTgts$ Creature | "
                "NumDmg$ 2 | TgtPrompt$ Choose a creature\n"},
    {"clrbolt", "Name:Test Clear Bolt\nManaCost:2\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | "
                "TgtPrompt$ Choose a creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mix Ward", "Test Mix Ward", "Test Type Ward", "Test Color Ward", "Test Bad Ward",
                             "Test Opt Ward", "Test Bear", "Test Golem", "Test Drone", "Test Red Bolt", "Test Red Burn",
                             "Test Art Bolt", "Test Clear Bolt", "Test Clear Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ProtectionChoicesTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript(
            "b_0_0_zombie_army",
            "Name:Zombie Army Token\nManaCost:no cost\nColors:black\nTypes:Creature Zombie Army\nPT:0/0\nOracle:\n");
        server.library.addTokenScript(
            "b_0_0_orc_army",
            "Name:Orc Army Token\nManaCost:no cost\nColors:black\nTypes:Creature Orc Army\nPT:0/0\nOracle:\n");
        server.library.addTokenScript(
            "b_0_0_army", "Name:Army Token\nManaCost:no cost\nColors:black\nTypes:Creature Army\nPT:0/0\nOracle:\n");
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrowTo(Server_Player *player, const Server_Card *spell, const Server_Card *card)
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

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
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
};

/// Casts @p ward at @p target, resolves it and answers the prompt with the option labelled @p label.
#define WARD(wardName, target, wanted)                                                                                 \
    do {                                                                                                               \
        Server_Card *spell = put(players[1], wardName, ZoneNames::STACK);                                              \
        ASSERT_EQ(arrowTo(players[1], spell, target), Response::RespOk);                                               \
        GameEventStorage ges;                                                                                          \
        ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk);                                                  \
        const Event_PromptRequest req = requestOf(ges);                                                                \
        int pick = -1;                                                                                                 \
        for (int i = 0; i < req.prompt().options_size(); ++i) {                                                        \
            if (req.prompt().options(i).label() == wanted) {                                                           \
                pick = i;                                                                                              \
            }                                                                                                          \
        }                                                                                                              \
        ASSERT_GE(pick, 0) << "no option " << wanted;                                                                  \
        GameEventStorage done;                                                                                         \
        ASSERT_EQ(answer(players[1], req.prompt().prompt_id(), {unsigned(pick)}, done), Response::RespOk);             \
    } while (false)

TEST_F(ProtectionChoicesTest, PromptListsExactlyTheCardsOptions)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[1], "Test Mix Ward", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    QStringList labels;
    for (int i = 0; i < req.prompt().options_size(); ++i) {
        labels.append(QString::fromStdString(req.prompt().options(i).label()));
    }
    EXPECT_EQ(labels, (QStringList{"White", "Blue", "Black", "Red", "Green", "Artifact", "Colorless"}));
}

TEST_F(ProtectionChoicesTest, ChoosingArtifactStopsArtifactSourcesOnly)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/4");
    Server_Card *golem = put(players[0], "Test Golem", ZoneNames::TABLE);
    Server_Card *drone = put(players[0], "Test Drone", ZoneNames::TABLE);
    WARD("Test Mix Ward", bear, "Artifact");
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs()[0].addKeywords, QStringList{"Protection:Artifact"});
    EXPECT_EQ(protectedFrom(server.library, bear, golem), rules::Match::Yes);
    EXPECT_EQ(protectedFrom(server.library, bear, drone), rules::Match::No);
    // Targeting: a non-artifact spell can target it and damages it; an artifact spell can't target it.
    Server_Card *clearBolt = put(players[1], "Test Clear Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[1], clearBolt, bear), Response::RespOk);
    GameEventStorage g2;
    EXPECT_EQ(resolve(players[1], clearBolt, g2), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 2);
    Server_Card *artBolt = put(players[1], "Test Art Bolt", ZoneNames::STACK);
    arrowTo(players[1], artBolt, bear);
    GameEventStorage g1;
    EXPECT_NE(resolve(players[1], artBolt, g1), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 2);
}

TEST_F(ProtectionChoicesTest, ArtifactSpellDamageIsPrevented)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    WARD("Test Mix Ward", bear, "Artifact");
    Server_Card *artBolt = put(players[1], "Test Art Bolt", ZoneNames::STACK);
    // Even forced past the targeting check by the owner of the spell, the artifact never damages it.
    EXPECT_EQ(protectedFrom(server.library, bear, artBolt), rules::Match::Yes);
}

TEST_F(ProtectionChoicesTest, ChoosingColorlessStopsColorlessSourcesOnly)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *drone = put(players[0], "Test Drone", ZoneNames::TABLE);
    Server_Card *golem = put(players[0], "Test Golem", ZoneNames::TABLE);
    Server_Card *red = put(players[0], "Test Red Bolt", ZoneNames::STACK);
    WARD("Test Mix Ward", bear, "Colorless");
    EXPECT_EQ(game->getEotBuffs()[0].addKeywords, QStringList{"Protection:Card.Colorless"});
    EXPECT_EQ(protectedFrom(server.library, bear, drone), rules::Match::Yes);
    EXPECT_EQ(protectedFrom(server.library, bear, golem), rules::Match::Yes); // an artifact creature is colorless too
    EXPECT_EQ(protectedFrom(server.library, bear, red), rules::Match::No);
}

TEST_F(ProtectionChoicesTest, ChoosingACardTypeFromCardType)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *instant = put(players[0], "Test Red Bolt", ZoneNames::STACK);
    Server_Card *sorcery = put(players[0], "Test Red Burn", ZoneNames::STACK);
    Server_Card *spell = put(players[1], "Test Type Ward", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().options_size(), 9);
    int pick = -1;
    for (int i = 0; i < 9; ++i) {
        if (req.prompt().options(i).label() == "Instant") {
            pick = i;
        }
    }
    ASSERT_GE(pick, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], req.prompt().prompt_id(), {unsigned(pick)}, done), Response::RespOk);
    EXPECT_EQ(game->getEotBuffs()[0].addKeywords, QStringList{"Protection:Instant"});
    EXPECT_EQ(protectedFrom(server.library, bear, instant), rules::Match::Yes);
    EXPECT_EQ(protectedFrom(server.library, bear, sorcery), rules::Match::No);
}

TEST_F(ProtectionChoicesTest, AnyColorIsUnchanged)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[1], "Test Color Ward", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    EXPECT_EQ(req.prompt().options_size(), 5);
    EXPECT_NE(QString::fromStdString(req.prompt().text()).indexOf("Choose a color for protection"), -1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], req.prompt().prompt_id(), {3}, done), Response::RespOk);
    EXPECT_EQ(game->getEotBuffs()[0].addKeywords, QStringList{"Protection:Card.Red"});
    Server_Card *red = put(players[0], "Test Red Bolt", ZoneNames::STACK);
    EXPECT_EQ(protectedFrom(server.library, bear, red), rules::Match::Yes);
}

TEST_F(ProtectionChoicesTest, AnUnreadableListIsLeftToThePlayer)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[1], "Test Bad Ward", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[1], spell, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ProtectionChoicesTest, TheGrantEndsAtCleanupAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[0], "Test Golem", ZoneNames::TABLE);
    WARD("Test Mix Ward", bear, "Artifact");
    ASSERT_EQ(protectedFrom(server.library, bear, golem), rules::Match::Yes);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(protectedFrom(server.library, bear, golem), rules::Match::No);

    Server_Card *bear2 = put(players[1], "Test Bear", ZoneNames::TABLE);
    WARD("Test Mix Ward", bear2, "Artifact");
    ASSERT_EQ(protectedFrom(server.library, bear2, golem), rules::Match::Yes);
    game->nextTurn();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(protectedFrom(server.library, bear2, golem), rules::Match::No);
}

// TargetMin$ 0: resolving with no target chosen does nothing instead of refusing.
TEST_F(ProtectionChoicesTest, NoTargetResolvesDoingNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Opt Ward", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

} // namespace
