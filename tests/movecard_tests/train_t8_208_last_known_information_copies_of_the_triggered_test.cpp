/** @file train_t8_208_last_known_information_copies_of_the_triggered_test.cpp
 *  @brief t8-208: `Defined$ AttachedBy TriggerCardLKICopy` names the host of the card that set a leaves trigger off,
 *         read from the record its leaving kept: Parallax Dementia destroys the creature it enchanted and Reality
 *         Acid makes that permanent's controller sacrifice it.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    // Indestructible: only a sacrifice can move it, so the SacrificeAll test proves its own path.
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:3/3\nK:Indestructible\n"},
    // Parallax Dementia: when the Aura leaves, destroy the creature it enchanted.
    {"dementia", "Name:Test Dementia\nManaCost:1 B\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | "
                 "Execute$ TrigDestroy\n"
                 "SVar:TrigDestroy:DB$ Destroy | Defined$ AttachedBy TriggeredCardLKICopy | NoRegen$ True\n"},
    // Reality Acid: when the Aura leaves, the enchanted permanent's controller sacrifices it.
    {"acid", "Name:Test Acid\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | "
             "Execute$ TrigSac\n"
             "SVar:TrigSac:DB$ SacrificeAll | Defined$ AttachedBy TriggeredCardLKICopy\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Dementia", "main");
        deck.addCard("Test Acid", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Golem", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT8208LastKnownInformationCopiesOfTheTriggeredTest : public ::testing::Test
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

    static void attach(Server_Player *owner, Server_Card *attachment, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(attachment->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    /// Moves @p card off the battlefield to the graveyard, as a client's move command does (its leaves trigger is
    /// offered while the command runs).
    static void moveToGrave(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::TABLE);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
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

// Parallax Dementia: the Aura left, and its leaves trigger destroys the creature it was attached to.
TEST_F(TrainT8208LastKnownInformationCopiesOfTheTriggeredTest, LeavingAuraDestroysTheCreatureItEnchanted)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Dementia", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    attach(players[0], aura, bear);
    ASSERT_EQ(aura->getParentCard(), bear);

    moveToGrave(players[0], aura);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(bear->getZone(), zone(players[0], ZoneNames::GRAVE));
}

// Undo of the trigger's resolve puts the destroyed creature back.
TEST_F(TrainT8208LastKnownInformationCopiesOfTheTriggeredTest, UndoRestoresTheDestroyedHost)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Dementia", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    attach(players[0], aura, bear);

    moveToGrave(players[0], aura);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[0], ZoneNames::GRAVE));

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(bear->getZone(), zone(players[0], ZoneNames::TABLE));
}

// Reality Acid: the host is indestructible, so only the SacrificeAll the trigger runs can move it.
TEST_F(TrainT8208LastKnownInformationCopiesOfTheTriggeredTest, LeavingAuraMakesTheHostsControllerSacrificeIt)
{
    startGame();
    Server_Card *golem = put(players[0], "Test Golem", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Acid", ZoneNames::TABLE);
    ASSERT_NE(golem, nullptr);
    ASSERT_NE(aura, nullptr);
    attach(players[0], aura, golem);
    ASSERT_EQ(aura->getParentCard(), golem);

    moveToGrave(players[0], aura);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(golem->getZone(), zone(players[0], ZoneNames::GRAVE));
}

// With automation off nothing is offered: the player resolves the Aura's trigger by hand.
TEST_F(TrainT8208LastKnownInformationCopiesOfTheTriggeredTest, AutomationOffOffersNothing)
{
    startGame(false);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Dementia", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    attach(players[0], aura, bear);

    moveToGrave(players[0], aura);
    EXPECT_EQ(offerOn(players[0]), nullptr);
}

} // namespace
