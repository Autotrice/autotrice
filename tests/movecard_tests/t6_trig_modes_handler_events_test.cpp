/**
 * @file t6_trig_modes_handler_events_test.cpp
 * @brief T6 handler events: Destroyed, ManifestDread and SearchedLibrary are noted by the handler that already
 *        performs the action, so the mode is offered when it happens. Made-up cards in Forge syntax.
 * @ingroup Tests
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library; the fixture points it at its test RNG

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
    {"host", "Name:Test Host\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    // Destroyed: watches creatures destroyed from the battlefield.
    {"leaver", "Name:Test Leaver\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Destroyed | ValidCard$ Creature.Other | TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // The ability destroys a target creature.
    {"ruin", "Name:Test Ruin\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ Destroy | Cost$ 0 | ValidTgts$ Creature | TgtPrompt$ Select target creature\n"},
    // #2269: the ability deals 2 damage to a target creature (lethal to a 2/2: destroyed, CR 704.5g).
    {"zapper", "Name:Test Zapper\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ DealDamage | Cost$ 0 | ValidTgts$ Creature | NumDmg$ 2\n"},
    // #2269: the ability makes you sacrifice a creature (not a destruction, CR 701.21).
    {"sacker", "Name:Test Sacker\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Sacrifice | Cost$ 0 | Defined$ You | SacValid$ Creature | Amount$ 1\n"},
    // #2269: a 0/0 is put into its owner's graveyard by the zero-toughness check (CR 704.5f), not destroyed.
    {"zero", "Name:Test Zero\nManaCost:0\nTypes:Creature Spirit\nPT:0/0\n"},
    // ManifestDread: the ability manifests dread; the trigger watches the manifesting player.
    {"dreader", "Name:Test Dreader\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ ManifestDread | Cost$ 0\n"
                "T:Mode$ ManifestDread | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // SearchedLibrary: the ability searches the library; the trigger watches the searching player.
    {"searcher", "Name:Test Searcher\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ ChangeZone | Cost$ 0 | Origin$ Library | Destination$ Hand | ChangeType$ Creature | "
                 "ChangeNum$ 1\n"
                 "T:Mode$ SearchedLibrary | ValidPlayer$ You | SearchOwnLibrary$ True | TriggerZones$ Battlefield | "
                 "Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Host", "Test Host", "Test Leaver", "Test Ruin", "Test Dreader", "Test Searcher",
                             "Test Zapper", "Test Sacker", "Test Zero"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrigModesHandlerEventsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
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
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p card from @p from to @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    /// Activates ability @p index of @p card, draws its arrow at @p target (if given) and resolves it.
    void activateAndResolve(Server_Player *player, Server_Card *card, int index, Server_Card *target = nullptr)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        ASSERT_EQ(send(player, command), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        if (target) {
            GameCommand arrow;
            auto *create = arrow.MutableExtension(Command_CreateArrow::ext);
            create->set_start_player_id(player->getPlayerId());
            create->set_start_zone(ZoneNames::STACK);
            create->set_start_card_id(ability->getId());
            create->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            create->set_target_zone(target->getZone()->getName().toStdString());
            create->set_target_card_id(target->getId());
            ASSERT_EQ(send(player, arrow), Response::RespOk);
        }
        ASSERT_EQ(resolveCmd(player, ability), Response::RespOk);
    }

    /// Answers the open prompt with option positions @p options.
    void answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(game->getPendingResolve()->promptId);
        for (unsigned option : options) {
            cmd->add_option(option);
        }
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }
};

TEST_F(TrigModesHandlerEventsTest, DestroyedOffersWhenACreatureIsDestroyed)
{
    startGame();
    place(players[0], "Test Leaver", ZoneNames::TABLE);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Host", ZoneNames::TABLE);
    ASSERT_NE(ruin, nullptr);
    ASSERT_NE(bear, nullptr);
    activateAndResolve(players[0], ruin, 0, bear);
    EXPECT_EQ(bear->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TrigModesHandlerEventsTest, DestroyedDoesNotOfferForABounceOrAnExile)
{
    startGame();
    place(players[0], "Test Leaver", ZoneNames::TABLE);
    Server_Card *bounced = place(players[0], "Test Host", ZoneNames::TABLE);
    ASSERT_NE(bounced, nullptr);
    ASSERT_EQ(moveCmd(players[0], bounced, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a creature returned to hand was not destroyed";
    Server_Card *exiled = place(players[0], "Test Host", ZoneNames::TABLE);
    ASSERT_NE(exiled, nullptr);
    ASSERT_EQ(moveCmd(players[0], exiled, ZoneNames::TABLE, ZoneNames::EXILE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a creature exiled from the battlefield was not destroyed";
}

// #2269: lethal damage destroys (CR 704.5g), so Mode$ Destroyed is offered.
TEST_F(TrigModesHandlerEventsTest, DestroyedOffersForLethalDamage)
{
    startGame();
    place(players[0], "Test Leaver", ZoneNames::TABLE);
    Server_Card *zapper = place(players[0], "Test Zapper", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Host", ZoneNames::TABLE);
    ASSERT_NE(zapper, nullptr);
    ASSERT_NE(bear, nullptr);
    activateAndResolve(players[0], zapper, 0, bear);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Host"), 1) << "the 2/2 died to lethal damage";
    EXPECT_EQ(offers(players[0]).size(), 1);
}

// #2269: a sacrifice is not a destruction (CR 701.21), so Mode$ Destroyed is not offered.
TEST_F(TrigModesHandlerEventsTest, DestroyedDoesNotOfferForASacrifice)
{
    startGame();
    place(players[0], "Test Leaver", ZoneNames::TABLE);
    Server_Card *sacker = place(players[0], "Test Sacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Host", ZoneNames::TABLE);
    ASSERT_NE(sacker, nullptr);
    ASSERT_NE(bear, nullptr);
    activateAndResolve(players[0], sacker, 0);
    if (game->getPendingResolve() != nullptr) {
        answer(players[0], {0}); // the only creature
    }
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Host"), 1) << "the creature was sacrificed";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a sacrificed creature was not destroyed";
}

// #2269: zero toughness puts a creature into the graveyard without destroying it (CR 704.5f).
TEST_F(TrigModesHandlerEventsTest, DestroyedDoesNotOfferForZeroToughness)
{
    startGame();
    place(players[0], "Test Leaver", ZoneNames::TABLE);
    Server_Card *zero = place(players[0], "Test Zero", ZoneNames::HAND);
    ASSERT_NE(zero, nullptr);
    ASSERT_EQ(moveCmd(players[0], zero, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Zero"), 1) << "the 0/0 died to the state-based action";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a creature with zero toughness was not destroyed";
}

// #2269: a permanent put into the graveyard by hand (as the server leaves the legend rule, CR 704.5j, to the player)
// is not known to be destroyed.
TEST_F(TrigModesHandlerEventsTest, DestroyedDoesNotOfferForAPutIntoTheGraveyardByHand)
{
    startGame();
    place(players[0], "Test Leaver", ZoneNames::TABLE);
    Server_Card *duplicate = place(players[0], "Test Host", ZoneNames::TABLE);
    ASSERT_NE(duplicate, nullptr);
    ASSERT_EQ(moveCmd(players[0], duplicate, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Host"), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a creature put into the graveyard by hand was not destroyed";
}

TEST_F(TrigModesHandlerEventsTest, ManifestDreadOffersForTheManifestingPlayer)
{
    startGame();
    Server_Card *dreader = place(players[0], "Test Dreader", ZoneNames::TABLE);
    ASSERT_NE(dreader, nullptr);
    activateAndResolve(players[0], dreader, 0);
    answer(players[0], {0}); // choose which of the top two cards to manifest
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TrigModesHandlerEventsTest, SearchedLibraryOffersForTheSearchingPlayer)
{
    startGame();
    Server_Card *searcher = place(players[0], "Test Searcher", ZoneNames::TABLE);
    ASSERT_NE(searcher, nullptr);
    activateAndResolve(players[0], searcher, 0);
    answer(players[0], {0}); // pick the found creature
    EXPECT_EQ(offers(players[0]).size(), 1);
}

} // namespace
