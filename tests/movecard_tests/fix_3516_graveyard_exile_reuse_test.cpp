/** @file fix_3516_graveyard_exile_reuse_test.cpp
 *  @brief #3516: a card an ability exiles from a graveyard can still be used by a later link of the same ability
 *         (Dimir Doppelganger becomes a copy of it, a card like Soul Separator makes a token of it), with undo.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"dimir_doppelganger",
     "Name:Dimir Doppelganger\nManaCost:1 U B\nTypes:Creature Shapeshifter\nPT:0/2\n"
     "A:AB$ ChangeZone | Cost$ 1 U B | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Creature | "
     "RememberTargets$ True | ForgetOtherTargets$ True | SubAbility$ DDCopy\n"
     "SVar:DDCopy:DB$ Clone | Defined$ Remembered | GainThisAbility$ True\n"},
    {"separator",
     "Name:Test Separator\nManaCost:3\nTypes:Artifact\n"
     "A:AB$ ChangeZone | Cost$ 5 T Sac<1/CARDNAME> | Origin$ Graveyard | Destination$ Exile | ValidTgts$ "
     "Creature.YouOwn | RememberChanged$ True | SubAbility$ DBCopy\n"
     "SVar:DBCopy:DB$ CopyPermanent | Defined$ Remembered | SetPower$ 1 | SetToughness$ 1 | AddTypes$ Spirit | "
     "AddKeywords$ Flying | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Dimir Doppelganger", "main");
    deck.addCard("Test Separator", "main");
    return deck.writeToString_Native().toStdString();
}

class GraveyardExileReuseTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *activate(Server_Player *player, const Server_Card *source, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        Server_Card *token = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            token = card;
        }
        return token;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The reason the resolve refused, from the game log notice it queued.
    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }
};

TEST_F(GraveyardExileReuseTest, DimirDoppelgangerBecomesACopyOfTheCardItExiles)
{
    startGame();
    Server_Card *doppelganger = put(players[0], "Dimir Doppelganger");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(doppelganger, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    Server_Card *ability = activate(players[0], doppelganger, 0, ges);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges).toStdString(), std::string());
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(doppelganger->getCopyOf().toStdString(), std::string("Test Bear"));

    // The copy keeps the ability, so it can exile and copy again.
    const rules::CardFace *face = serverrules::printedFaceOf(server.library, doppelganger);
    ASSERT_NE(face, nullptr);
    ASSERT_EQ(face->abilities.size(), 1);
    EXPECT_EQ(face->abilities.first().api.toStdString(), std::string("ChangeZone"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(doppelganger->getCopyOf().isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
}

TEST_F(GraveyardExileReuseTest, ASeparatorCopiesTheCardItExiles)
{
    startGame();
    Server_Card *separator = put(players[0], "Test Separator");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(separator, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    Server_Card *ability = activate(players[0], separator, 0, ges);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    const Server_Card *token = find(players[0], ZoneNames::TABLE, "Test Bear");
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getPT().toStdString(), std::string("1/1"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 0);
}

} // namespace
