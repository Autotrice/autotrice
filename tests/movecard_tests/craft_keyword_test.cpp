/** @file craft_keyword_test.cpp
 *  @brief KW-CRAFT: `K:Craft` is the synthetic ability `AB$ Craft`; resolving it asks for the materials, exiles
 *         them with the source recorded as their exiled-with source, and turns the source to its back face, whose
 *         `ExiledWith` reads then see them. Undo restores the front face and returns every exiled card.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
// The back face's power reads the cards exiled with the source, as Altar of the Wretched's does.
const char *kForge =
    R"(Name:Test Forge
ManaCost:2
Types:Artifact
K:Craft:0 ExileCtrlOrGrave<1/Creature.Other>
AlternateMode:DoubleFaced

ALTERNATE

Name:Test Forge Back
ManaCost:no cost
Types:Artifact Creature Golem
PT:0/0
S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X
SVar:X:ExiledWith$CardPower
)";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Forge", "Test Bear", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CraftKeywordTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("forge", kForge);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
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

    static Server_Card *exiled(const Server_Player *player, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::EXILE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }
};

#define ASK_CRAFT(forge, prompt)                                                                                       \
    GameEventStorage act;                                                                                              \
    ASSERT_EQ(activate(players[0], forge, 0, act), Response::RespOk);                                                  \
    Server_Card *abilityToken = stackTop(players[0]);                                                                  \
    ASSERT_NE(abilityToken, nullptr);                                                                                  \
    GameEventStorage asked;                                                                                            \
    ASSERT_EQ(resolve(players[0], abilityToken, asked), Response::RespOk);                                             \
    const Event_PromptRequest prompt = requestOf(asked)

TEST_F(CraftKeywordTest, ExilesTheMaterialAndTurnsTheBackFaceUp)
{
    startGame();
    Server_Card *forge = put(players[0], "Test Forge", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(forge && bear);
    ASK_CRAFT(forge, prompt);
    EXPECT_EQ(prompt.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(prompt.prompt().options_size(), 1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_NE(exiled(players[0], "Test Bear"), nullptr);
    bool bearOnTable = false;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        bearOnTable = bearOnTable || card->getName() == QStringLiteral("Test Bear");
    }
    EXPECT_FALSE(bearOnTable);
    EXPECT_EQ(forge->getActiveFace(), QStringLiteral("Test Forge Back"));
    // The source is recorded as the exiled-with source of the material, which the back face's ExiledWith reads.
    Server_Card *inExile = exiled(players[0], "Test Bear");
    ASSERT_NE(inExile, nullptr);
    bool recorded = false;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        recorded = recorded || (entry.exiledWith && entry.sourceCard == forge && !entry.remembered.isEmpty() &&
                                entry.remembered.first().card == inExile);
    }
    EXPECT_TRUE(recorded);
}

TEST_F(CraftKeywordTest, TakesAMaterialFromTheGraveyard)
{
    startGame();
    Server_Card *forge = put(players[0], "Test Forge", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_TRUE(forge && bear);
    ASK_CRAFT(forge, prompt);
    ASSERT_EQ(prompt.prompt().options_size(), 1);
    EXPECT_EQ(prompt.prompt().options(0).zone_name(), ZoneNames::GRAVE);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_NE(exiled(players[0], "Test Bear"), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(forge->getActiveFace(), QStringLiteral("Test Forge Back"));
}

TEST_F(CraftKeywordTest, UndoRestoresTheFrontFaceAndReturnsTheExiledCard)
{
    startGame();
    Server_Card *forge = put(players[0], "Test Forge", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(forge && bear);
    ASK_CRAFT(forge, prompt);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    ASSERT_EQ(forge->getActiveFace(), QStringLiteral("Test Forge Back"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(forge->getActiveFace().isEmpty() || forge->getActiveFace() == QStringLiteral("Test Forge"));
    EXPECT_EQ(exiled(players[0], "Test Bear"), nullptr);
    bool onTable = false;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        onTable = onTable || card->getName() == QStringLiteral("Test Bear");
    }
    EXPECT_TRUE(onTable);
}

TEST_F(CraftKeywordTest, NoMaterialRefusesAndChangesNothing)
{
    startGame();
    Server_Card *forge = put(players[0], "Test Forge", ZoneNames::TABLE);
    ASSERT_TRUE(forge);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], forge, 0, act), Response::RespOk);
    GameEventStorage asked;
    EXPECT_NE(resolve(players[0], stackTop(players[0]), asked), Response::RespOk);
    EXPECT_TRUE(forge->getActiveFace().isEmpty() || forge->getActiveFace() == QStringLiteral("Test Forge"));
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
}

} // namespace
