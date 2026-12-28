/** @file train_t5b_trig_combat_params_attackers_declared_test.cpp
 *  @brief AttackersDeclared / AttackersDeclaredOneTarget: AttackedTarget$ (the enchanted player, a poisoned player,
 *         the initiative, a planeswalker of the enchanted player) and AttackingPlayer$ forms offered by the server.
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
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
    // AttackedTarget$ Player.EnchantedBy: the Aura watches its enchanted player being attacked.
    {"curse", "Name:Test Curse\nManaCost:1 B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"
              "T:Mode$ AttackersDeclared | AttackedTarget$ Player.EnchantedBy | TriggerZones$ Battlefield | Execute$ "
              "TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // AttackedTarget$ Player.IsPoisoned: the attacked player has poison counters.
    {"sentry", "Name:Test Sentry\nManaCost:1\nTypes:Artifact\n"
               "T:Mode$ AttackersDeclared | AttackedTarget$ Player.IsPoisoned | TriggerZones$ Battlefield | Execute$ "
               "TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // AttackedTarget$ Player.hasInitiative: the attacked player holds the initiative.
    {"initiate", "Name:Test Initiate\nManaCost:1\nTypes:Artifact\n"
                 "T:Mode$ AttackersDeclared | AttackedTarget$ Player.hasInitiative | TriggerZones$ Battlefield | "
                 "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // AttackingPlayer$ Player.Other: another player attacks, not the watcher's controller.
    {"bystander", "Name:Test Bystander\nManaCost:1\nTypes:Artifact\n"
                  "T:Mode$ AttackersDeclared | AttackingPlayer$ Player.Other | TriggerZones$ Battlefield | Execute$ "
                  "TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // AttackingPlayer$ Player.EnchantedBy: the Aura watches the player it enchants attacking.
    {"truce", "Name:Test Truce\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Player\n"
              "T:Mode$ AttackersDeclared | AttackingPlayer$ Player.EnchantedBy | TriggerZones$ Battlefield | Execute$ "
              "TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // AttackedTarget$ Planeswalker.EnchantedPlayerCtrl: a planeswalker of the player the Aura enchants is attacked.
    {"warden", "Name:Test Warden\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Player\n"
               "T:Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Planeswalker.EnchantedPlayerCtrl | TriggerZones$ "
               "Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"trapper", "Name:Test Trapper\nTypes:Creature Elf\nPT:2/2\n"
                "T:Mode$ AttackersDeclared | IsPresent$ Creature.attackingYou+ControlledBy TriggeredAttackingPlayer | "
                "PresentCompare$ EQ0 | TriggerZones$ Battlefield | Execute$ TrigGain\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Planeswalker Jace\nLoyalty:3\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Trapper", "Test Curse", "Test Sentry", "Test Initiate", "Test Bystander", "Test Truce",
                             "Test Warden", "Test Bear", "Test Walker"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrigCombatParamsAttackersDeclaredTest : public ::testing::Test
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
    bool commanderRules = false; ///< Poison needs the poison counter a Commander game makes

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
                          .commanderRules = commanderRules,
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

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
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

    static int offeredNamed(const QList<Server_Card *> &list, const char *name)
    {
        int n = 0;
        for (const Server_Card *card : list) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    void addPoison(Server_Player *player, int amount = 1)
    {
        GameEventStorage ges;
        ASSERT_TRUE(player->changeCounter(player->getPoisonCounterId(), amount, ges));
    }

    void giveInitiative(Server_Player *player)
    {
        GameEventStorage ges;
        game->setDesignationHolder(Command_SetDesignation::INITIATIVE, player->getPlayerId(), ges);
        ges.sendToGame(game);
        ASSERT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), player->getPlayerId());
    }
};

TEST_F(TrigCombatParamsAttackersDeclaredTest, EnchantedPlayerTargetOffersOnlyForTheEnchantedPlayer)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *curse = place(players[2], "Test Curse", ZoneNames::TABLE);
    ASSERT_NE(curse, nullptr);
    curse->setEnchantedPlayerId(players[1]->getPlayerId());
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Curse"), 1) << "player 1, the enchanted player, was attacked";

    // The same attacker now hits the Aura's own controller: the enchanted player was not attacked.
    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, 2), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Curse"), 0);
}

TEST_F(TrigCombatParamsAttackersDeclaredTest, PoisonedTargetNeedsPoisonOnTheDefender)
{
    commanderRules = true; // the poison counter is a commander-rules counter
    startGame();
    game->setActivePhase(kDeclareAttackers);
    place(players[2], "Test Sentry", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Sentry"), 0) << "player 1 is not poisoned";

    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    addPoison(players[1]);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Sentry"), 1) << "player 1 has a poison counter now";
}

TEST_F(TrigCombatParamsAttackersDeclaredTest, InitiativeTargetNeedsTheDesignation)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    place(players[2], "Test Initiate", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Initiate"), 0) << "player 1 has no initiative";

    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    giveInitiative(players[1]);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Initiate"), 1) << "player 1 holds the initiative now";
}

TEST_F(TrigCombatParamsAttackersDeclaredTest, AttackingPlayerOtherSkipsTheAttackersController)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    place(players[0], "Test Bystander", ZoneNames::TABLE);
    place(players[1], "Test Bystander", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[0]), "Test Bystander"), 0) << "player 0 is the attacker";
    EXPECT_EQ(offeredNamed(offers(players[1]), "Test Bystander"), 1) << "player 1 is another player";
}

TEST_F(TrigCombatParamsAttackersDeclaredTest, AttackingPlayerEnchantedByFollowsTheAura)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *truce = place(players[2], "Test Truce", ZoneNames::TABLE);
    ASSERT_NE(truce, nullptr);
    truce->setEnchantedPlayerId(players[0]->getPlayerId());
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Truce"), 1) << "the Aura enchants the attacking player";

    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    truce->setEnchantedPlayerId(players[1]->getPlayerId());
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Truce"), 0) << "it enchants player 1, who is not attacking";
}

TEST_F(TrigCombatParamsAttackersDeclaredTest, PlaneswalkerOfTheEnchantedPlayerIsOneTarget)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *warden = place(players[2], "Test Warden", ZoneNames::TABLE);
    ASSERT_NE(warden, nullptr);
    warden->setEnchantedPlayerId(players[1]->getPlayerId());
    Server_Card *walker = place(players[1], "Test Walker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], bear, 1, walker->getId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Warden"), 1)
        << "player 1's planeswalker, and the Aura enchants player 1";

    // The player itself is not a planeswalker.
    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Warden"), 0);
}

TEST_F(TrigCombatParamsAttackersDeclaredTest, ControlledByTheAttackingPlayerCountsOnlyDirectAttackers)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    place(players[2], "Test Trapper", ZoneNames::TABLE);
    Server_Card *walker = place(players[2], "Test Walker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], bear, 2), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Trapper"), 0) << "the attacking player's bear attacks you";

    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, 2, walker->getId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[2]), "Test Trapper"), 1) << "your planeswalker is not you";
}

} // namespace
