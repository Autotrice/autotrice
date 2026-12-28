/** @file train_t5a_defcard_stack_objects_test.cpp
 *  @brief STACK-OBJECTS: Counter and CopySpellAbility act on the spell or ability Defined$ names
 *         (TriggeredSourceSA, ValidStack, Remembered, Parent), and undo takes it back.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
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
    // A BecomesTarget watcher that counters the targeting spell (Kira's shape).
    {"counterer", "Name:Test Counterer\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:1/1\n"
                  "T:Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ Spell | TriggerZones$ Battlefield | "
                  "Execute$ TrigCounter\n"
                  "SVar:TrigCounter:DB$ Counter | Defined$ TriggeredSourceSA\n"},
    // A BecomesTarget watcher that copies the targeting spell.
    {"copyer", "Name:Test Copyer\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:1/1\n"
               "T:Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ Spell | TriggerZones$ Battlefield | "
               "Execute$ TrigCopy\n"
               "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSourceSA\n"},
    // A SpellCast watcher that counters every other spell on the stacks.
    {"stacker", "Name:Test Stacker\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:1/1\n"
                "T:Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigCounter\n"
                "SVar:TrigCounter:DB$ Counter | Defined$ ValidStack Spell.Other\n"},
    // An AbilityCast watcher that counters the activated ability with a ValidStack scan.
    {"abilityStacker", "Name:Test Ability Stacker\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:1/1\n"
                       "T:Mode$ AbilityCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigCounter\n"
                       "SVar:TrigCounter:DB$ Counter | Defined$ ValidStack Activated\n"},
    // Counters its target, remembering it, then copies the remembered spell.
    {"copier", "Name:Test Copier\nManaCost:U U\nTypes:Instant\n"
               "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberTargets$ True | SubAbility$ DBCopy\n"
               "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Remembered\n"},
    // Its own target is also what Defined$ Targeted names.
    {"retargeter", "Name:Test Retargeter\nManaCost:U U\nTypes:Instant\n"
                   "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | Defined$ Targeted\n"},
    // Copies itself: the resolving spell is the parent of its own sub-ability.
    {"forker", "Name:Test Forker\nManaCost:U\nTypes:Instant\n"
               "A:SP$ CopySpellAbility | Defined$ Parent\n"},
    // Exiles a permanent it targets, remembering it, then copies the remembered card: a remembered permanent is
    // not a spell, so the copy is refused.
    {"exiler", "Name:Test Exiler\nManaCost:U U\nTypes:Instant\n"
               "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
               "RememberChanged$ True | SubAbility$ DBCopy\n"
               "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Remembered\n"},
    // Hits its target, then counters Defined$ Targeted: a permanent target is no stack object.
    {"targetedCounter", "Name:Test Targeted Counter\nManaCost:1 R\nTypes:Instant\n"
                        "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | SubAbility$ DBCounter\n"
                        "SVar:DBCounter:DB$ Counter | Defined$ Targeted\n"},
    // Watches any activated ability and counters it as Defined$ TriggeredSourceSA.
    {"abilityCounterer", "Name:Test Ability Counterer\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:1/1\n"
                         "T:Mode$ AbilityCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigCounter\n"
                         "SVar:TrigCounter:DB$ Counter | Defined$ TriggeredSourceSA\n"},
    // A plain activated ability for the counter above.
    {"lifegiver", "Name:Test Lifegiver\nManaCost:1 W\nTypes:Creature Cleric\nPT:1/1\n"
                  "A:AB$ GainLife | Cost$ T | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Counterer", "Test Copyer", "Test Stacker", "Test Ability Stacker", "Test Copier",
                             "Test Retargeter", "Test Forker", "Test Exiler", "Test Targeted Counter",
                             "Test Ability Counterer", "Test Lifegiver", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T5DefcardStackObjectsMoveTest : public ::testing::Test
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

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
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

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    /// An arrow from @p source on @p from's stack to @p target (on whatever zone it is in).
    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(target->getZone()->getName().toStdString());
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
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

    static QList<Server_Card *> copiesOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static bool onStack(Server_Player *player, const Server_Card *card)
    {
        return card && card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
               card->getZone()->getPlayer() == player;
    }
};

TEST_F(T5DefcardStackObjectsMoveTest, CounterOfTriggeredSourceSaCountersTheTargetingSpellAndUndoes)
{
    startGame();
    Server_Card *counterer = place(players[0], "Test Counterer", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[1], bear, players[0], counterer), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], bear)) << "the spell that targeted the counterer is countered";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(onStack(players[1], bear)) << "the countered spell is back on the stack";
}

TEST_F(T5DefcardStackObjectsMoveTest, CounterOfValidStackCountersTheOtherSpell)
{
    startGame();
    place(players[0], "Test Stacker", ZoneNames::TABLE);
    Server_Card *cast = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], cast, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], cast)) << "Spell.Other matched the cast spell, not the resolving trigger";

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(onStack(players[1], cast));
}

TEST_F(T5DefcardStackObjectsMoveTest, CounterOfTargetedWithItsOwnArrowCounters)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *retargeter = place(players[0], "Test Retargeter", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], retargeter, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], retargeter, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], retargeter), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], victim));

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(onStack(players[1], victim));
}

TEST_F(T5DefcardStackObjectsMoveTest, CopyOfRememberedSpellAndUndo)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *copier = place(players[0], "Test Copier", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], copier, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], copier, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], copier), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], victim)) << "the remembered spell was countered";
    ASSERT_EQ(copiesOn(players[0]).size(), 1) << "and copied";
    const QString copied = copiesOn(players[0]).first()->getName();
    EXPECT_EQ(copied, QStringLiteral("Test Bear"));

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(onStack(players[1], victim));
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
}

TEST_F(T5DefcardStackObjectsMoveTest, CopyOfTriggeredSourceSaCopiesTheTargetingSpell)
{
    startGame();
    Server_Card *copyer = place(players[0], "Test Copyer", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[1], bear, players[0], copyer), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_EQ(copiesOn(players[0]).size(), 1);
    EXPECT_EQ(copiesOn(players[0]).first()->getName(), QStringLiteral("Test Bear"));
    EXPECT_TRUE(onStack(players[1], bear)) << "the original is not countered";

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
}

TEST_F(T5DefcardStackObjectsMoveTest, CopyOfParentCopiesTheResolvingSpell)
{
    startGame();
    Server_Card *forker = place(players[0], "Test Forker", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], forker, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], forker), Response::RespOk);
    ASSERT_EQ(copiesOn(players[0]).size(), 1) << "the parent spell is copied";
    EXPECT_EQ(copiesOn(players[0]).first()->getName(), QStringLiteral("Test Forker"));

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
}

TEST_F(T5DefcardStackObjectsMoveTest, CopyOfRememberedPermanentRefuses)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *exiler = place(players[0], "Test Exiler", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], exiler, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], exiler, players[1], bear), Response::RespOk);
    // The exiling link remembers the permanent; the copy link refuses it: only a stack object or a card that can
    // only have been a spell (an instant or sorcery) is copied.
    EXPECT_EQ(resolveCmd(players[0], exiler), Response::RespContextError);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().contains(bear)) << "a refusal changes nothing";
}

TEST_F(T5DefcardStackObjectsMoveTest, CounterOfTargetedDoesNothingForANonStackTarget)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Targeted Counter", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], spell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], spell, players[1], bear), Response::RespOk);
    // The earlier link's target is a permanent, not a spell on the stack: the counter link does nothing (CR
    // 608.2b) and the damage still happens.
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 1);
}

TEST_F(T5DefcardStackObjectsMoveTest, CounterOfTriggeredSourceSaCountersAnActivatedAbility)
{
    startGame();
    place(players[0], "Test Ability Counterer", ZoneNames::TABLE);
    Server_Card *lifegiver = place(players[1], "Test Lifegiver", ZoneNames::TABLE);
    ASSERT_EQ(activateCmd(players[1], lifegiver, 0), Response::RespOk);
    Server_Card *ability = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility()) {
            ability = card;
        }
    }
    ASSERT_NE(ability, nullptr);
    // A countered ability token ceases to exist (the pointer dangles), so it is looked up by id afterwards.
    const int abilityId = ability->getId();
    ASSERT_EQ(offers(players[0]).size(), 1);
    // TriggeredSourceSA names the activated ability: the counter may counter an ability, not only a spell.
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCard(abilityId), nullptr) << "the activated ability is countered";
}

TEST_F(T5DefcardStackObjectsMoveTest, CounterOfValidStackCountersAnActivatedAbility)
{
    startGame();
    place(players[0], "Test Ability Stacker", ZoneNames::TABLE);
    Server_Card *lifegiver = place(players[1], "Test Lifegiver", ZoneNames::TABLE);
    ASSERT_EQ(activateCmd(players[1], lifegiver, 0), Response::RespOk);
    Server_Card *ability = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility()) {
            ability = card;
        }
    }
    ASSERT_NE(ability, nullptr);
    // A countered ability token ceases to exist (the pointer dangles), so it is looked up by id afterwards.
    const int abilityId = ability->getId();
    ASSERT_EQ(offers(players[0]).size(), 1);
    // ValidStack Activated names the ability token: the counter takes it, not only spells.
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCard(abilityId), nullptr) << "the activated ability is countered";
}

} // namespace
