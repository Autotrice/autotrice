/** @file t8_401_spawner_defending_player_runtime_test.cpp
 *  @brief `OwnedBy Spawner>TriggeredDefendingPlayer` in a reflexive trigger spawned by a combat-damage trigger
 *         (Memory Vampire's shape): the target must be a card in the damaged player's graveyard, run through real
 *         combat, real trigger offers and a real resolve; undo restores it. Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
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
    // Combat damage to a player, then a reflexive trigger that returns a card from the damaged player's graveyard.
    {"vampire", "Name:Test Vampire\nManaCost:4 U B\nTypes:Creature Vampire\nPT:2/2\n"
                "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
                "Execute$ TrigImm | TriggerZones$ Battlefield\n"
                "SVar:TrigImm:DB$ ImmediateTrigger | Execute$ TrigBack\n"
                "SVar:TrigBack:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | TgtZone$ Graveyard | "
                "ValidTgts$ Card.nonLand+OwnedBy Spawner>TriggeredDefendingPlayer\n"},
    // Memory Vampire's shape: the reflexive trigger is a SubAbility of a Mill.
    {"miller", "Name:Test Miller\nManaCost:4 U B\nTypes:Creature Vampire\nPT:2/2\n"
               "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
               "Execute$ TrigMill | TriggerZones$ Battlefield\n"
               "SVar:TrigMill:DB$ Mill | Defined$ You | NumCards$ X | "
               "SubAbility$ TrigImm\n"
               "SVar:TrigImm:DB$ ImmediateTrigger | Execute$ TrigBack\n"
               "SVar:TrigBack:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | TgtZone$ Graveyard | "
               "ValidTgts$ Card.nonLand+OwnedBy Spawner>TriggeredDefendingPlayer\n"
               "SVar:X:TriggerCount$DamageAmount\n"},
    // Memory Vampire's real shape: the reflexive trigger casts the target with Play.
    {"caster", "Name:Test Caster\nManaCost:4 U B\nTypes:Creature Vampire\nPT:2/2\n"
               "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
               "Execute$ TrigMill | TriggerZones$ Battlefield\n"
               "SVar:TrigMill:DB$ Mill | Defined$ You | NumCards$ X | SubAbility$ TrigImm\n"
               "SVar:TrigImm:DB$ ImmediateTrigger | Execute$ TrigCast\n"
               "SVar:TrigCast:DB$ Play | ValidTgts$ Card.nonLand+OwnedBy Spawner>TriggeredDefendingPlayer | "
               "TgtZone$ Graveyard | ValidSA$ Spell | WithoutManaCost$ True\n"
               "SVar:X:TriggerCount$DamageAmount\n"},
    {"lefty", "Name:Test Lefty\nManaCost:G\nTypes:Creature Elf\nPT:2/2\n"
              "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigKill\n"
              "SVar:TrigKill:DB$ Destroy | ValidTgts$ Creature.ControlledBy NextOpponentToYourLeft\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Vampire", "main");
    deck.addCard("Test Miller", "main");
    deck.addCard("Test Lefty", "main");
    deck.addCard("Test Caster", "main");
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class VampireRuntimeTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first library/hand card called @p name to @p to outside any command.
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
                move.set_card_id(index);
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

    Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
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

    void aim(Server_Player *who, const Server_Card *offer, const Server_Card *target)
    {
        ResponseContainer rc2(0);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(who->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(offer->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        GameEventStorage ges;
        EXPECT_EQ(who->cmdCreateArrow(arrow, rc2, ges), Response::RespOk);
    }

    /// Player 0's vampire hits player @p defender unblocked; returns the reflexive trigger once the first one resolved.
    Server_Card *hitAndSpawn(int defender, const QString &name = QStringLiteral("Test Vampire"))
    {
        game->setActivePhase(5);
        Server_Card *vampire = place(players[0], name, ZoneNames::TABLE);
        vampire->setPT("2/2");
        Command_DeclareAttacker attack;
        attack.set_card_id(vampire->getId());
        attack.set_defender_player_id(players[defender]->getPlayerId());
        attack.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(players[defender]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        Command_DealCombatDamage damage;
        GameEventStorage dealt;
        EXPECT_EQ(players[0]->cmdDealCombatDamage(damage, rc, dealt), Response::RespOk);
        dealt.sendToGame(game);
        if (offers(players[0]).size() != 1) {
            ADD_FAILURE() << "expected one damage trigger, got " << offers(players[0]).size();
            return nullptr;
        }
        EXPECT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
        if (offers(players[0]).size() != 1) {
            ADD_FAILURE() << "the reflexive trigger is not on the stack";
            return nullptr;
        }
        return offers(players[0]).first();
    }
};

} // namespace

// The damaged player's graveyard card is a legal target, resolves to hand, and undo puts it back.
TEST_F(VampireRuntimeTest, TheDamagedPlayersGraveyardCardIsReturnedAndUndoRestoresIt)
{
    startGame();
    Server_Card *theirs = place(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bystander = place(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *reflexive = hitAndSpawn(2);
    ASSERT_NE(reflexive, nullptr);
    EXPECT_EQ(reflexive->getOfferedTrigger(), rules::kImmediateTriggerOffer);
    EXPECT_EQ(reflexive->getOfferedEvent().defendingPlayer, players[2]->getPlayerId());
    aim(players[0], reflexive, theirs);
    ASSERT_EQ(resolveCmd(players[0], reflexive), Response::RespOk);
    EXPECT_EQ(theirs->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(bystander->getZone()->getName(), QString(ZoneNames::GRAVE));
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(theirs->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(theirs->getZone()->getPlayer(), players[2]);
    EXPECT_EQ(bystander->getZone()->getName(), QString(ZoneNames::GRAVE));
}

// A card in another player's graveyard is not a legal target.
TEST_F(VampireRuntimeTest, AnotherPlayersGraveyardCardIsNotLegal)
{
    startGame();
    place(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bystander = place(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *reflexive = hitAndSpawn(2);
    ASSERT_NE(reflexive, nullptr);
    aim(players[0], reflexive, bystander);
    resolveCmd(players[0], reflexive);
    EXPECT_EQ(bystander->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(bystander->getZone()->getPlayer(), players[1]);
}

// The same through a Mill that comes first (the caster mills): the spawner still carries the damaged player.
TEST_F(VampireRuntimeTest, TheReflexiveTriggerBehindAMillStillNamesTheDamagedPlayer)
{
    startGame();
    Server_Card *theirs = place(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bystander = place(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *reflexive = hitAndSpawn(2, QStringLiteral("Test Miller"));
    ASSERT_NE(reflexive, nullptr);
    EXPECT_EQ(reflexive->getOfferedTrigger(), rules::kImmediateTriggerOffer);
    EXPECT_EQ(reflexive->getOfferedEvent().defendingPlayer, players[2]->getPlayerId());
    aim(players[0], reflexive, theirs);
    ASSERT_EQ(resolveCmd(players[0], reflexive), Response::RespOk);
    EXPECT_EQ(theirs->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(bystander->getZone()->getName(), QString(ZoneNames::GRAVE));
}

// Memory Vampire's Play form: the damaged player's nonland graveyard card is a legal target and is cast; another
// player's graveyard card is not.
TEST_F(VampireRuntimeTest, PlayTargetsTheDamagedPlayersGraveyardCard)
{
    startGame();
    Server_Card *theirs = place(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bystander = place(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *reflexive = hitAndSpawn(2, QStringLiteral("Test Caster"));
    ASSERT_NE(reflexive, nullptr);
    EXPECT_EQ(reflexive->getOfferedTrigger(), rules::kImmediateTriggerOffer);
    aim(players[0], reflexive, bystander);
    resolveCmd(players[0], reflexive);
    EXPECT_EQ(bystander->getZone()->getName(), QString(ZoneNames::GRAVE)) << "another player's card is not legal";
    EXPECT_EQ(theirs->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(VampireRuntimeTest, PlayCastsTheDamagedPlayersGraveyardCard)
{
    startGame();
    Server_Card *theirs = place(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bystander = place(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *reflexive = hitAndSpawn(2, QStringLiteral("Test Caster"));
    ASSERT_NE(reflexive, nullptr);
    aim(players[0], reflexive, theirs);
    ASSERT_EQ(resolveCmd(players[0], reflexive), Response::RespOk);
    EXPECT_NE(theirs->getZone()->getName(), QString(ZoneNames::GRAVE)) << "the target was cast out of the graveyard";
    EXPECT_EQ(bystander->getZone()->getName(), QString(ZoneNames::GRAVE));
}

// `ControlledBy NextOpponentToYourLeft`: only the creature of the next seat after the caster is a legal target.
TEST_F(VampireRuntimeTest, NextOpponentToYourLeftIsTheNextSeat)
{
    startGame();
    Server_Card *left = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *far = place(players[2], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(5);
    Server_Card *lefty = place(players[0], "Test Lefty", ZoneNames::TABLE);
    Command_DeclareAttacker attack;
    attack.set_card_id(lefty->getId());
    attack.set_defender_player_id(players[2]->getPlayerId());
    attack.set_defender_card_id(-1);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    aim(players[0], offer, far);
    resolveCmd(players[0], offer);
    EXPECT_EQ(far->getZone()->getName(), QString(ZoneNames::TABLE)) << "the far seat is not a legal target";
    EXPECT_EQ(left->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(VampireRuntimeTest, NextOpponentToYourLeftCreatureIsDestroyedAndUndoRestoresIt)
{
    startGame();
    Server_Card *left = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *far = place(players[2], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(5);
    Server_Card *lefty = place(players[0], "Test Lefty", ZoneNames::TABLE);
    Command_DeclareAttacker attack;
    attack.set_card_id(lefty->getId());
    attack.set_defender_player_id(players[2]->getPlayerId());
    attack.set_defender_card_id(-1);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    aim(players[0], offer, left);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    EXPECT_EQ(left->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(far->getZone()->getName(), QString(ZoneNames::TABLE));
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(left->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(left->getZone()->getPlayer(), players[1]);
}
