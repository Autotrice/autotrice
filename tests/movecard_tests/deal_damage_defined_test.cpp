/** @file deal_damage_defined_test.cpp
 *  @brief DAMAGE-DEFINED: DealDamage's card-valued `Defined$` forms besides Targeted/TriggeredTarget (Self,
 *         Enchanted, Equipped, TriggeredCard), resolved by definedresolver::resolveCards
 *         (libcockatrice_network/.../defined_resolver.cpp) through resolvearms::resolveDamageDefinedCards
 *         (effects/deal_damage_arm.cpp). The support-side gating is tests/rules/deal_damage_defined_test.cpp.
 *  @ingroup Tests
 */

#include "game/defined_resolver.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every movecard test links it).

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
    {"selfdmg", "Name:Test Self Shock\nManaCost:R\nTypes:Creature Bear\nPT:2/2\n"
                "A:AB$ DealDamage | Cost$ 0 | Defined$ Self | NumDmg$ 1\n"},
    {"auradmg", "Name:Test Damage Aura\nManaCost:R\nTypes:Enchantment Aura\n"
                "A:AB$ DealDamage | Cost$ 0 | Defined$ Enchanted | NumDmg$ 2\n"},
    {"equipdmg", "Name:Test Damage Equipment\nManaCost:R\nTypes:Artifact Equipment\n"
                 "A:AB$ DealDamage | Cost$ 0 | Defined$ Equipped | NumDmg$ 2\n"},
    {"trigdmg", "Name:Test Damage Watcher\nManaCost:2\nTypes:Creature Knight\nPT:3/3\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | "
                "TriggerZones$ Battlefield | Execute$ TrigDmg\n"
                "SVar:TrigDmg:DB$ DealDamage | Defined$ TriggeredCard | NumDmg$ 1\n"},
    {"visedmg", "Name:Test Damage Vise\nManaCost:1\nTypes:Artifact\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigDmg\n"
                "SVar:TrigDmg:DB$ DealDamage | Defined$ TriggeredPlayer | NumDmg$ X\n"
                "SVar:X:TriggeredPlayer$CardsInHand\n"},
    // Drillworks Mole and U.S.S. Defiant (#2563): the source and up to one target.
    {"mole", "Name:Test Mole\nManaCost:2\nTypes:Creature Mole\nPT:2/2\n"
             "A:AB$ PutCounter | Cost$ 0 | Defined$ Self & Targeted | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ "
             "Creature | CounterType$ P1P1 | CounterNum$ 1\n"
             "A:AB$ Phases | Cost$ 0 | Defined$ Self & Targeted | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ Creature\n"
             "A:AB$ Pump | Cost$ 0 | ThisDefinedAndTgts$ Self | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ Creature | "
             "NumAtt$ +1\n"
             "A:AB$ PutCounter | Cost$ 0 | Defined$ Self & Targeted | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ "
             "Creature.OppCtrl | CounterType$ P1P1 | CounterNum$ 1\n"},
    // Baki's Curse, its own script text.
    {"curse", "Name:Test Curse\nManaCost:2 U U\nTypes:Sorcery\n"
              "A:SP$ RepeatEach | RepeatCards$ Creature | Zone$ Battlefield | RepeatSubAbility$ DBDmg | DamageMap$ "
              "True\n"
              "SVar:DBDmg:DB$ DealDamage | Defined$ Remembered | NumDmg$ X\n"
              "SVar:X:Count$Valid Aura.AttachedTo Creature.IsRemembered/Times.2\n"},
    {"plainaura", "Name:Test Plain Aura\nManaCost:U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"wall", "Name:Test Wall\nManaCost:3\nTypes:Creature Wall\nPT:0/9\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Self Shock", "Test Damage Aura", "Test Damage Equipment", "Test Damage Watcher",
                             "Test Damage Vise", "Test Curse", "Test Plain Aura", "Test Plain Aura", "Test Plain Aura",
                             "Test Wall", "Test Wall", "Test Mole"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class DealDamageDefinedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
        return player->getZones().value(name);
    }

    static Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size() && !inHand; ++i) {
            if (deck[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                           zone(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                    if (!before.contains(moved)) {
                        inHand = moved;
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
        return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
    }

    /// Resolves @p card, whose controller is asked for "up to one" target, and answers with none.
    Response::ResponseCode resolveChoosingNone(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        const Response::ResponseCode asked = resolve(player, card, ges);
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr) << "the controller chooses the targets of an ability with no arrow";
        if (asked != Response::RespOk || !pending) {
            return asked;
        }
        GameCommand command;
        command.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(pending->promptId);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode aim(Server_Player *player, const Server_Card *ability, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(ability->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }
};

TEST_F(DealDamageDefinedTest, SelfDealsDamageToTheSourceAndUndoRemovesIt)
{
    startGame();
    Server_Card *source = put(players[0], "Test Self Shock", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], source, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(source->getDamage(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(source->getDamage(), 0);
}

TEST_F(DealDamageDefinedTest, EnchantedDamagesTheHostAndRefusesWhenUnattached)
{
    startGame();
    Server_Card *aura = put(players[0], "Test Damage Aura", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    {
        Server_Card *token = activate(players[0], aura, 0);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], token, ges), Response::RespContextError); // attached to nothing
        EXPECT_EQ(bear->getDamage(), 0);
        // The harness activates outside a command, so that change lands in the first command's undo entry. Ask
        // again: a refused resolve with nothing else pending must record no undo entry.
        const int entryBefore = game->nextUndoEntryId();
        GameEventStorage againGes;
        EXPECT_EQ(resolve(players[0], token, againGes), Response::RespContextError);
        // #2131 made every command an undo entry, so an undo here would take back an earlier command (or open a
        // rewind vote) rather than be refused. Pin instead that the refused resolve recorded nothing to undo.
        EXPECT_EQ(game->nextUndoEntryId(), entryBefore);
    }
    aura->setParentCard(bear);
    Server_Card *token = activate(players[0], aura, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

int totalCounters(const Server_Card *card)
{
    int total = 0;
    for (const int count : card->getCounters()) {
        total += count;
    }
    return total;
}

TEST_F(DealDamageDefinedTest, SelfAndTargetEachGetTheCounter)
{
    startGame();
    Server_Card *mole = put(players[0], "Test Mole", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(mole, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *token = activate(players[0], mole, 0);
    ASSERT_EQ(aim(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(totalCounters(mole), 1);
    EXPECT_EQ(totalCounters(bear), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(totalCounters(mole), 0);
    EXPECT_EQ(totalCounters(bear), 0);
}

/// Defined$ Self & Targeted names a card once when the source is also the target (Forge's defined list is a set):
/// the source gets one counter, not two.
TEST_F(DealDamageDefinedTest, SelfTargetedByItselfGetsOneCounter)
{
    startGame();
    Server_Card *mole = put(players[0], "Test Mole", ZoneNames::TABLE);
    ASSERT_NE(mole, nullptr);
    Server_Card *token = activate(players[0], mole, 0);
    ASSERT_EQ(aim(players[0], token, mole), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(totalCounters(mole), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(totalCounters(mole), 0);
}

TEST_F(DealDamageDefinedTest, SelfAndTargetBothPhaseOut)
{
    startGame();
    Server_Card *mole = put(players[0], "Test Mole", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(mole, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *token = activate(players[0], mole, 1);
    ASSERT_EQ(aim(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(mole->getPhasedOut());
    EXPECT_TRUE(bear->getPhasedOut());
}

/// "Up to one target" with none chosen: the source is still acted on.
TEST_F(DealDamageDefinedTest, WithNoTargetChosenTheSourceIsStillActedOn)
{
    startGame();
    Server_Card *mole = put(players[0], "Test Mole", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(mole, nullptr);
    ASSERT_NE(bear, nullptr);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolveChoosingNone(players[0], activate(players[0], mole, 0), ges), Response::RespOk)
            << refusalOf(ges).toStdString();
        EXPECT_EQ(totalCounters(mole), 1);
        EXPECT_EQ(totalCounters(bear), 0);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(totalCounters(mole), 0);
    }
    {
        GameEventStorage ges;
        ASSERT_EQ(resolveChoosingNone(players[0], activate(players[0], mole, 2), ges), Response::RespOk)
            << refusalOf(ges).toStdString();
        const auto buffs = game->getEotBuffs();
        ASSERT_EQ(buffs.size(), 1);
        EXPECT_EQ(buffs.first().targetCardId, mole->getId());
        EXPECT_EQ(buffs.first().addPower, 1);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolveChoosingNone(players[0], activate(players[0], mole, 1), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    EXPECT_TRUE(mole->getPhasedOut());
    EXPECT_FALSE(bear->getPhasedOut());
}

/// CR 608.2b: the only target is gone, so the ability does nothing, not even to its source. Ability 3 can only target
/// an opponent's creature, so once the bear is gone there is nothing to ask about.
TEST_F(DealDamageDefinedTest, WithItsOnlyTargetGoneTheSourceIsLeftAlone)
{
    startGame();
    Server_Card *mole = put(players[0], "Test Mole", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(mole, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *token = activate(players[0], mole, 3);
    ASSERT_EQ(aim(players[0], token, bear), Response::RespOk);
    ASSERT_NE(move(players[1], bear, ZoneNames::GRAVE), nullptr);
    {
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(totalCounters(mole), 0);
    }
    // The control: the same ability with no target ever chosen does act on its source.
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], activate(players[0], mole, 3), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(totalCounters(mole), 1);
}

/// The same when another creature could still be picked: choosing none after the target left is not "no target".
TEST_F(DealDamageDefinedTest, WithItsTargetGoneChoosingNoneLeavesTheSourceAlone)
{
    startGame();
    Server_Card *mole = put(players[0], "Test Mole", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(mole, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *token = activate(players[0], mole, 0);
    ASSERT_EQ(aim(players[0], token, bear), Response::RespOk);
    ASSERT_NE(move(players[1], bear, ZoneNames::GRAVE), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveChoosingNone(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(totalCounters(mole), 0);
}

/// #2548: each pass of Baki's Curse counts the Auras on that pass's creature, not on every creature.
TEST_F(DealDamageDefinedTest, EachPassCountsTheAurasOnItsOwnCreatureAndUndoes)
{
    startGame();
    Server_Card *two = put(players[0], "Test Wall", ZoneNames::TABLE);
    Server_Card *one = put(players[1], "Test Wall", ZoneNames::TABLE);
    Server_Card *none = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(two, nullptr);
    ASSERT_NE(one, nullptr);
    ASSERT_NE(none, nullptr);
    for (Server_Card *host : {two, two, one}) {
        Server_Card *aura = put(players[0], "Test Plain Aura", ZoneNames::TABLE);
        ASSERT_NE(aura, nullptr);
        aura->setParentCard(host);
    }
    Server_Card *curse = put(players[0], "Test Curse", ZoneNames::STACK);
    ASSERT_NE(curse, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], curse, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(two->getDamage(), 4);
    EXPECT_EQ(one->getDamage(), 2);
    EXPECT_EQ(none->getDamage(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(two->getDamage(), 0);
    EXPECT_EQ(one->getDamage(), 0);
}

TEST_F(DealDamageDefinedTest, EquippedDamagesTheWearerAndRefusesWhenUnattached)
{
    startGame();
    Server_Card *equipment = put(players[0], "Test Damage Equipment", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    {
        Server_Card *token = activate(players[0], equipment, 0);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], token, ges), Response::RespContextError); // equipped to nothing
        EXPECT_EQ(bear->getDamage(), 0);
    }
    equipment->setParentCard(bear);
    Server_Card *token = activate(players[0], equipment, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(DealDamageDefinedTest, TriggeredCardDamagesTheCardThatEnteredAndUndoRemovesIt)
{
    startGame();
    put(players[0], "Test Damage Watcher", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    QList<Server_Card *> offers;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offers.append(card);
        }
    }
    ASSERT_EQ(offers.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers.first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(DealDamageDefinedTest, TriggeredPlayerTakesDamageEqualToTheirOwnHand)
{
    startGame();
    put(players[1], "Test Damage Vise", ZoneNames::TABLE);
    for (int i = 0; i < 2; ++i) {
        move(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), ZoneNames::HAND);
    }
    const int hand = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    ASSERT_GT(hand, 0);
    // The caster's hand differs, so reading the wrong player's hand would show.
    ASSERT_NE(int(zone(players[1], ZoneNames::HAND)->getCards().size()), hand);
    const auto life = [this] { return players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(); };
    const int before = life();
    game->setActivePhase(1);
    const QList<Server_Card *> stack = zone(players[1], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], stack.first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(), before - hand);
}

} // namespace
