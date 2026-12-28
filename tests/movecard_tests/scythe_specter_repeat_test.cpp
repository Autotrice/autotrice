/** @file scythe_specter_repeat_test.cpp
 *  @brief #2586: `RepeatEach | RepeatCards$ Card.greatestRememberedCMC` runs on the cards an earlier Discard of the
 *         same resolve remembered. Plays Scythe Specter's trigger from the combat damage to the life loss.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
    // The real script (forge-gui/res/cardsfolder/s/scythe_specter.txt).
    {"specter",
     "Name:Scythe Specter\nManaCost:4 B B\nTypes:Creature Specter\nPT:4/4\nK:Flying\n"
     "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ TrigDiscard | "
     "TriggerZones$ Battlefield | TriggerDescription$ Whenever CARDNAME deals combat damage to a player, each opponent "
     "discards a card.\n"
     "SVar:TrigDiscard:DB$ Discard | Mode$ TgtChoose | NumCards$ 1 | Defined$ Player.Opponent | "
     "RememberDiscarded$ True | SubAbility$ DBRepeatLoseLife\n"
     "SVar:DBRepeatLoseLife:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Card.greatestRememberedCMC | "
     "Zone$ Battlefield,Graveyard,Exile,Library,Hand | RepeatSubAbility$ DBLoseLife | SubAbility$ DBCleanup\n"
     "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ X | Defined$ ImprintedController\n"
     "SVar:X:Imprinted$CardManaCost\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"all",
     "Name:Test All\nManaCost:4 B B\nTypes:Creature Specter\nPT:4/4\n"
     "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ TrigDiscard | "
     "TriggerZones$ Battlefield\n"
     "SVar:TrigDiscard:DB$ Discard | Mode$ TgtChoose | NumCards$ 1 | Defined$ Player.Opponent | "
     "RememberDiscarded$ True | SubAbility$ DBRepeat\n"
     "SVar:DBRepeat:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Card.IsRemembered | Zone$ "
     "Battlefield,Graveyard,Exile,Library,Hand | "
     "RepeatSubAbility$ DBLoseLife | SubAbility$ DBCleanup\n"
     "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ X | Defined$ ImprintedController\n"
     "SVar:X:Imprinted$CardManaCost\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"grave", "Name:Test Grave\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ Discard | Mode$ TgtChoose | NumCards$ 1 | Defined$ Player.Opponent | RememberDiscarded$ True | "
              "SubAbility$ DBRepeat\n"
              "SVar:DBRepeat:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Card.IsRemembered | Zone$ Graveyard | "
              "RepeatSubAbility$ DBLoseLife | SubAbility$ DBCleanup\n"
              "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ X | Defined$ ImprintedController\n"
              "SVar:X:Imprinted$CardManaCost\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:3 R R\nTypes:Creature Giant\nPT:5/5\n"},
    {"titan", "Name:Test Titan\nManaCost:7\nTypes:Artifact Creature Titan\nPT:7/7\n"},
    {"madman", "Name:Test Madman\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\nK:Madness:B\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // "Test Mystery" has no script on purpose: its mana value is unknown to the server.
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Scythe Specter", "Test All", "Test Grave", "Test Madman", "Test Mystery"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Test Bear", "Test Giant", "Test Titan"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ScytheSpecterRepeatTest : public ::testing::Test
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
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
                        if (name == QLatin1String("Scythe Specter") || name == QLatin1String("Test All")) {
                            card->setPT("4/4"); // the server only knows P/T from the client's card database
                        }
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    /// Puts @p name on player 0's battlefield and declares it against player @p defender.
    Server_Card *attack(const QString &name, int defender = 1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(players[defender]->getPlayerId());
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        return card;
    }

    /// Confirms the attackers, optionally blocks @p attacker with @p blocker, confirms the blockers.
    void toDamage(Server_Card *attacker = nullptr, Server_Card *blocker = nullptr, int defender = 1)
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attacker->getId());
            GameEventStorage g2;
            ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, g2), Response::RespOk);
        }
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g3;
        ASSERT_EQ(players[defender]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
    }

    Response::ResponseCode deal()
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdDealCombatDamage(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer response(0);
        GameEventStorage ges;
        return player->processGameCommand(command, response, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return run(player, command);
    }

    /// Answers the open question with the option for the card called @p name, as the player it is put to.
    Response::ResponseCode discard(Server_Player *player, const QString &name)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending || pending->responderId != player->getPlayerId()) {
            ADD_FAILURE() << "that player is not asked anything";
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].label == name) {
                cmd->add_option(i);
                return run(player, command);
            }
        }
        ADD_FAILURE() << name.toStdString() << " is not an option";
        return Response::RespContextError;
    }

    /// Player 0's @p attacker hits player 1 for 4; returns its trigger on the stack.
    Server_Card *hit(const QString &attacker = "Scythe Specter")
    {
        game->setActivePhase(kDeclareAttackers);
        attack(attacker);
        toDamage();
        EXPECT_EQ(deal(), Response::RespOk);
        EXPECT_EQ(players[1]->getLifeTotal(), 36);
        const QList<Server_Card *> mine = offers(players[0]);
        EXPECT_EQ(mine.size(), 1);
        return mine.value(0);
    }

    static QStringList names(Server_Player *player, const char *in)
    {
        QStringList result;
        for (const Server_Card *card : zone(player, in)->getCards()) {
            result.append(card->getName());
        }
        result.sort();
        return result;
    }
};

TEST_F(ScytheSpecterRepeatTest, TheGreatestDiscardCostsItsPlayerThatMuchLifeAndUndoRestores)
{
    startGame();
    // Greater mana values that were not discarded this way: on a battlefield, in a graveyard, and kept in a hand.
    place(players[2], "Test Titan", ZoneNames::TABLE);
    place(players[2], "Test Titan", ZoneNames::GRAVE);
    place(players[0], "Test Titan", ZoneNames::HAND);
    for (const char *name : {"Test Giant", "Test Titan"}) {
        place(players[1], name, ZoneNames::HAND);
    }
    for (const char *name : {"Test Bear", "Test Titan"}) {
        place(players[2], name, ZoneNames::HAND);
    }
    Server_Card *trigger = hit();
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolve(players[0], trigger), Response::RespOk);
    ASSERT_EQ(discard(players[1], "Test Giant"), Response::RespOk);
    ASSERT_EQ(discard(players[2], "Test Bear"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Giant"});
    EXPECT_EQ(names(players[2], ZoneNames::GRAVE), (QStringList{"Test Bear", "Test Titan"}));
    EXPECT_EQ(names(players[0], ZoneNames::HAND), QStringList{"Test Titan"}) << "the controller is no opponent";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 31) << "4 combat damage, then 5 for the giant";
    EXPECT_EQ(players[2]->getLifeTotal(), 40) << "the bear is not the greatest";

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), (QStringList{"Test Giant", "Test Titan"}));
    EXPECT_EQ(names(players[2], ZoneNames::HAND), (QStringList{"Test Bear", "Test Titan"}));
    EXPECT_TRUE(names(players[1], ZoneNames::GRAVE).isEmpty());
}

TEST_F(ScytheSpecterRepeatTest, EveryPlayerTiedForTheGreatestLosesLife)
{
    startGame();
    place(players[1], "Test Giant", ZoneNames::HAND);
    place(players[2], "Test Giant", ZoneNames::HAND);
    Server_Card *trigger = hit();
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolve(players[0], trigger), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 31);
    EXPECT_EQ(players[2]->getLifeTotal(), 35);
}

TEST_F(ScytheSpecterRepeatTest, APlayerWithNoHandIsSkipped)
{
    startGame();
    place(players[2], "Test Bear", ZoneNames::HAND);
    Server_Card *trigger = hit();
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolve(players[0], trigger), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(players[2]->getLifeTotal(), 38);
}

TEST_F(ScytheSpecterRepeatTest, LandsCostNoLife)
{
    startGame();
    place(players[1], "Forest", ZoneNames::HAND);
    place(players[2], "Forest", ZoneNames::HAND);
    Server_Card *trigger = hit();
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolve(players[0], trigger), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Forest"});
    EXPECT_EQ(names(players[2], ZoneNames::GRAVE), QStringList{"Forest"});
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(ScytheSpecterRepeatTest, NobodyDiscardsNobodyLosesLife)
{
    startGame();
    Server_Card *trigger = hit();
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolve(players[0], trigger), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(ScytheSpecterRepeatTest, ADiscardExiledForMadnessStillCounts)
{
    startGame();
    place(players[1], "Test Bear", ZoneNames::HAND);
    place(players[2], "Test Madman", ZoneNames::HAND);
    Server_Card *trigger = hit();
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolve(players[0], trigger), Response::RespOk);
    EXPECT_EQ(names(players[2], ZoneNames::EXILE), QStringList{"Test Madman"});
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(players[2]->getLifeTotal(), 36);
}

TEST_F(ScytheSpecterRepeatTest, AnUnknownManaValueIsRefusedAndChangesNothing)
{
    startGame();
    place(players[1], "Test Mystery", ZoneNames::HAND);
    place(players[2], "Test Bear", ZoneNames::HAND);
    Server_Card *trigger = hit();
    ASSERT_NE(trigger, nullptr);
    EXPECT_NE(resolve(players[0], trigger), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Mystery"});
    EXPECT_EQ(names(players[2], ZoneNames::HAND), QStringList{"Test Bear"});
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(ScytheSpecterRepeatTest, ALoopOverEveryRememberedCardRunsOncePerCard)
{
    startGame();
    place(players[1], "Test Giant", ZoneNames::HAND);
    place(players[2], "Test Bear", ZoneNames::HAND);
    Server_Card *trigger = hit("Test All");
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolve(players[0], trigger), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 31);
    EXPECT_EQ(players[2]->getLifeTotal(), 38);
}

TEST_F(ScytheSpecterRepeatTest, ALoopThatLooksInOneZoneIsLeftToThePlayers)
{
    startGame();
    place(players[1], "Test Giant", ZoneNames::HAND);
    place(players[2], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Grave", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    // The discard runs; the loop is left to finish by hand.
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Giant"});
    EXPECT_EQ(names(players[2], ZoneNames::GRAVE), QStringList{"Test Bear"});
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

} // namespace
