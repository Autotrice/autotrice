/** @file t5_api_airbend_test.cpp
 *  @brief Airbend: the target is exiled and its owner may cast it from exile for {2}.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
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
    {"airbend", "Name:Test Airbend\nManaCost:U\nTypes:Instant\n"
                "A:SP$ Airbend | ValidTgts$ Creature | TgtPrompt$ Select target creature\n"},
    {"sweep", "Name:Test Sweep\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ Airbend | Defined$ Valid Creature.OppCtrl\n"},
    {"bendspell", "Name:Test Bend Spell\nManaCost:U\nTypes:Instant\n"
                  "A:SP$ Airbend | ValidTgts$ Creature,Card.inZoneStack | TgtZone$ Battlefield,Stack\n"},
    {"study", "Name:Test Study\nManaCost:U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Test Airbend", "Test Sweep", "Test Study", "Test Bend Spell"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Ogre", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ApiAirbendTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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

    /// Moves the first card called @p name from the library or hand to @p to (a zone name).
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        // The server learns P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {{"Test Bear", "2/2"}, {"Test Ogre", "4/4"}};
                        card->setPT(pts.value(name));
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK) : Response::RespNameNotFound;
    }

    /// A spell of @p spell on @p player's stack aimed at @p target.
    static Response::ResponseCode aim(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *spell, ResponseContainer &rc)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// The stored grants on @p card, now in @p zone.
    QList<serverrules::PlayPermission> grantsFor(const Server_Card *card, const char *zone)
    {
        QList<serverrules::PlayPermission> out;
        for (const serverrules::PlayPermission &grant : game->getPlayBook().all()) {
            if (grant.card.data() == card && grant.zone == QLatin1String(zone)) {
                out.append(grant);
            }
        }
        return out;
    }
};

TEST_F(ApiAirbendTest, ExilesTheTargetAndItsOwnerMayCastItFromExileForTwo)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Airbend", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell, rc), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::EXILE));

    const QList<serverrules::PlayPermission> grants = grantsFor(bear, ZoneNames::EXILE);
    ASSERT_EQ(grants.size(), 1);
    EXPECT_EQ(grants.first().playerId, players[1]->getPlayerId());
    EXPECT_EQ(grants.first().altManaCost, QStringLiteral("2"));
    // The owner can see it in their play state.
    ServerInfo_PlayerProperties props;
    serverrules::fillPlayState(game, players[1]->getPlayerId(), props);
    bool listed = false;
    for (const ServerInfo_PlayPermission &permission : props.play_state().permissions()) {
        listed = listed || (permission.card_id() == bear->getId() && permission.zone() == ZoneNames::EXILE);
    }
    EXPECT_TRUE(listed);
}

TEST_F(ApiAirbendTest, TheExiledCardIsPricedAtTwoWhenCastFromExile)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Airbend", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell, rc), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::EXILE));

    // Its owner casts it from exile (the move onto the stack is the cast).
    ASSERT_EQ(moveCmd(players[1], bear, ZoneNames::EXILE, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(bear->getCastFromZone(), QLatin1String(ZoneNames::EXILE));
    const serverrules::CastPrice price =
        serverrules::castPriceThroughStatic(game, server.library, players[1]->getPlayerId(), bear);
    EXPECT_EQ(price.altMana, QStringLiteral("2"));
}

TEST_F(ApiAirbendTest, UndoReturnsTheCardAndTakesBackThePermission)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Airbend", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell, rc), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::EXILE));
    ASSERT_EQ(grantsFor(bear, ZoneNames::EXILE).size(), 1);

    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::TABLE));
    EXPECT_TRUE(grantsFor(bear, ZoneNames::EXILE).isEmpty());
}

TEST_F(ApiAirbendTest, DefinedCardsAreExiledAndEachGetsItsOwnPermission)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[1], "Test Ogre", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Sweep", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(ogre, nullptr);
    ASSERT_EQ(resolve(players[0], spell, rc), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::EXILE));
    EXPECT_EQ(ogre->getZone()->getName(), QLatin1String(ZoneNames::EXILE));
    EXPECT_EQ(grantsFor(bear, ZoneNames::EXILE).size(), 1);
    EXPECT_EQ(grantsFor(ogre, ZoneNames::EXILE).size(), 1);
}

TEST_F(ApiAirbendTest, ASpellOnTheStackIsAirbentIntoExileToo)
{
    startGame();
    Server_Card *study = place(players[1], "Test Study", ZoneNames::STACK);
    Server_Card *spell = place(players[0], "Test Bend Spell", ZoneNames::STACK);
    ASSERT_NE(study, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aim(players[0], spell, study), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell, rc), Response::RespOk);
    ASSERT_EQ(study->getZone()->getName(), QLatin1String(ZoneNames::EXILE));
    EXPECT_EQ(grantsFor(study, ZoneNames::EXILE).size(), 1);
}

} // namespace
