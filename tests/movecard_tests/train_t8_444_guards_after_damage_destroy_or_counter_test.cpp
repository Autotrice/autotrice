/** @file train_t8_444_guards_after_damage_destroy_or_counter_test.cpp
 *  @brief t8-444: a gated link after damage, destroy or counter is planned with a guard that is measured when the
 *         step runs. Made-up scripts only: the card scripts are the same shape as the blocked cards
 *         (`DB$ DealDamage | Defined$ ParentTargetedController | NumDmg$ 3 | ConditionPresent$ Artifact.YouCtrl`).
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// Made-up scripts: a link that changes the board, then a gated link whose condition may read that change. The spell
// shapes are the ones the blocked cards use (kept verbatim apart from the card names).
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wurm", "Name:Test Wurm\nManaCost:5 G\nTypes:Creature Wurm\nPT:6/6\n"},
    {"elephant", "Name:Test Elephant\nManaCost:3 G\nTypes:Creature Elephant\nPT:3/3\n"},
    {"blight", "Name:Test Blight\nManaCost:2 B\nTypes:Creature Zombie\nPT:2/2\nK:Infect\n"},
    {"trinket", "Name:Test Trinket\nManaCost:1\nTypes:Artifact\n"},
    // after-dealdamage: a DealDamage link, then a gated DealDamage on its controller (Burn the Impure).
    {"impure",
     "Name:Test Impure\nManaCost:1 R\nTypes:Instant\n"
     "A:SP$ DealDamage | NumDmg$ 3 | ValidTgts$ Creature | SubAbility$ DBDamage | "
     "SpellDescription$ Deal 3 damage to target creature. If it has infect, deal 3 damage to its controller.\n"
     "SVar:DBDamage:DB$ DealDamage | Defined$ TargetedController | NumDmg$ 3 | ConditionDefined$ Targeted | "
     "ConditionPresent$ Creature.withInfect\n"},
    // after-dealdamage: a DealDamage link, then a gated DamageAll (Flames of the Raze-Boar, kept verbatim).
    {"flames",
     "Name:Test Flames\nManaCost:5 R\nTypes:Instant\n"
     "A:SP$ DealDamage | NumDmg$ 4 | ValidTgts$ Creature.OppCtrl | SubAbility$ DBDealDamage | "
     "SpellDescription$ Deal 4 damage to target creature an opponent controls. If you control a creature with power "
     "4 or greater, deal 2 damage to each other creature that player controls.\n"
     "SVar:DBDealDamage:DB$ DamageAll | NumDmg$ 2 | "
     "ValidCards$ Creature.NotDefinedTargeted+ControlledBy TargetedController | "
     "ConditionPresent$ Creature.powerGE4+YouCtrl\n"},
    // The same guard on a plain DamageAll, which the server can resolve today (the selector above is a separate gap).
    {"flamesplain", "Name:Test Flames Plain\nManaCost:2 R\nTypes:Sorcery\n"
                    "A:SP$ DamageAll | NumDmg$ 1 | ValidCards$ Creature | SubAbility$ DBDealDamage\n"
                    "SVar:DBDealDamage:DB$ DamageAll | NumDmg$ 1 | ValidCards$ Creature | "
                    "ConditionPresent$ Creature.powerGE4+YouCtrl | ConditionCompare$ GE1\n"},
    // after-dealdamage: the gate counts damage the first link deals, so it can only be read late.
    {"marker", "Name:Test Marker\nManaCost:1 R\nTypes:Instant\n"
               "A:SP$ DealDamage | NumDmg$ 1 | ValidTgts$ Creature | SubAbility$ DBExecute\n"
               "SVar:DBExecute:DB$ DealDamage | Defined$ TargetedController | NumDmg$ 5 | "
               "ConditionPresent$ Creature.wasDealtDamageThisTurn\n"},
    {"markerneg", "Name:Test Marker Negated\nManaCost:1 R\nTypes:Instant\n"
                  "A:SP$ DealDamage | NumDmg$ 1 | ValidTgts$ Creature | SubAbility$ DBExecute\n"
                  "SVar:DBExecute:DB$ DealDamage | Defined$ TargetedController | NumDmg$ 5 | "
                  "ConditionPresent$ Creature.!wasDealtDamageThisTurn\n"},
    // after-destroy: a Destroy link, then a gated DealDamage to a player (the Unlicensed Disintegration shape; its
    // real link names ParentTargetedController, which the server's player resolver does not read yet).
    {"disintegration",
     "Name:Test Disintegration\nManaCost:1 R B\nTypes:Instant\n"
     "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBDamageController | "
     "SpellDescription$ Destroy target creature. If you control an artifact, deal 3 damage to an opponent.\n"
     "SVar:DBDamageController:DB$ DealDamage | Defined$ Opponent | NumDmg$ 3 | "
     "ConditionPresent$ Artifact.YouCtrl\n"},
    // after-counter: a Counter link, then a gated Counter (Stubborn Denial).
    {"denial",
     "Name:Test Denial\nManaCost:U\nTypes:Instant\n"
     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card.nonCreature | UnlessCost$ 1 | "
     "ConditionPresent$ Creature.YouCtrl+powerGE4 | ConditionCompare$ EQ0 | SubAbility$ DBCounter | "
     "SpellDescription$ Counter target noncreature spell unless its controller pays 1. If you control a creature "
     "with power 4 or greater, counter it instead.\n"
     "SVar:DBCounter:DB$ Counter | Defined$ Targeted | ConditionPresent$ Creature.YouCtrl+powerGE4 | "
     "ConditionCompare$ GE1\n"},
    // Still manual: a gated damage link that asks has no guard.
    {"optional", "Name:Test Optional Damage\nManaCost:1 R\nTypes:Instant\n"
                 "A:SP$ DealDamage | Defined$ Targeted | NumDmg$ 2 | ValidTgts$ Creature | SubAbility$ DBMaybe\n"
                 "SVar:DBMaybe:DB$ DealDamage | Defined$ Targeted | NumDmg$ 1 | Optional$ True | "
                 "ConditionPresent$ Creature.powerGE4+YouCtrl | ConditionCompare$ GE1\n"},
    // param:Amass.RememberAmass: the Army amass makes or grows is remembered, and the next link attaches to it.
    {"platemail",
     "Name:Test Plate Mail\nManaCost:1\nTypes:Artifact Equipment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigAmass | "
     "TriggerDescription$ When this enters, amass Goblins 1, then attach this to that Army.\n"
     "SVar:TrigAmass:DB$ Amass | Type$ Goblin | Num$ 1 | RememberAmass$ True | SubAbility$ DBAttach\n"
     "SVar:DBAttach:DB$ Attach | Defined$ Remembered\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Impure", "Test Flames", "Test Flames Plain", "Test Marker", "Test Marker Negated",
                             "Test Disintegration", "Test Denial", "Test Optional Damage", "Test Plate Mail"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (const char *name : {"Test Bear", "Test Wurm", "Test Elephant", "Test Blight", "Test Trinket"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class GuardsAfterDamageTest : public ::testing::Test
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
        server.library.addTokenScript("b_0_0_army", "Name:Army Token\nManaCost:no cost\nTypes:Creature Army\nPT:0/0\n");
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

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

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

QStringList reasonsOf(const rules::CardScriptLibrary &library, const char *name)
{
    QStringList all;
    const auto found = library.find(QString::fromLatin1(name));
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

} // namespace

// The parser hands a gated DamageAll behind another DamageAll to the resolver (it was condition:after-damageall).
TEST_F(GuardsAfterDamageTest, ParserAcceptsAGatedDamageAllAfterDamage)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Flames").isEmpty())
        << reasonsOf(server.library, "Test Flames").join(' ').toStdString();
}

// The same for a DealDamage link gated after a Destroy (the Unlicensed Disintegration shape).
TEST_F(GuardsAfterDamageTest, ParserAcceptsAGatedDealDamageAfterDestroy)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Disintegration").isEmpty())
        << reasonsOf(server.library, "Test Disintegration").join(' ').toStdString();
}

// And for a Counter link gated after another Counter (the Stubborn Denial shape).
TEST_F(GuardsAfterDamageTest, ParserAcceptsAGatedCounterAfterCounter)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Denial").isEmpty())
        << reasonsOf(server.library, "Test Denial").join(' ').toStdString();
}

// A gated damage link that asks (Optional$) still has no guard.
TEST_F(GuardsAfterDamageTest, ParserStillRefusesAGatedDamageLinkThatAsks)
{
    EXPECT_TRUE(
        reasonsOf(server.library, "Test Optional Damage").contains(QStringLiteral("condition:after-dealdamage")))
        << reasonsOf(server.library, "Test Optional Damage").join(' ').toStdString();
}

// The gate reads the target as it is when the step runs: after the first damage it is still an infect creature, so
// the second link damages its controller too.
TEST_F(GuardsAfterDamageTest, GatedDealDamageAfterDamageRunsWhenTheGateHolds)
{
    startGame();
    Server_Card *blight = put(players[1], "Test Blight", ZoneNames::TABLE); // 2/2 infect
    ASSERT_NE(blight, nullptr);
    Server_Card *spell = put(players[0], "Test Impure", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, blight), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), before - 3) << "the gate saw the infect creature before the lethal check";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Blight"), 0) << "3 damage on a 2/2";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Blight"), 1);
}

TEST_F(GuardsAfterDamageTest, GatedDealDamageAfterDamageSkipsWhenTheGateFails)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE); // no infect
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Impure", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), before) << "only the ungated link";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
}

// The gate counts a fact the first damage link changes: "was dealt damage this turn" is false when the chain is
// planned and true when the guarded step runs, so the 5 damage happens only if the guard is measured late.
TEST_F(GuardsAfterDamageTest, GatedDealDamageAfterDamageReadsTheGateAfterTheDamage)
{
    startGame();
    Server_Card *elephant = put(players[1], "Test Elephant", ZoneNames::TABLE);
    ASSERT_NE(elephant, nullptr);
    Server_Card *spell = put(players[0], "Test Marker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, elephant), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), before - 5) << "the gate was true only after the first damage";
}

TEST_F(GuardsAfterDamageTest, GatedDealDamageAfterDamageSkipsWhenTheGateTurnsFalse)
{
    startGame();
    Server_Card *elephant = put(players[1], "Test Elephant", ZoneNames::TABLE);
    ASSERT_NE(elephant, nullptr);
    Server_Card *spell = put(players[0], "Test Marker Negated", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, elephant), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), before) << "the gate was true when planned and false when reached";
}

// The DamageAll guard runs for every step the link plans, once, when the board has the power it counts.
TEST_F(GuardsAfterDamageTest, GatedDamageAllAfterDamageRunsWhenTheGateHolds)
{
    startGame();
    Server_Card *wurm = put(players[0], "Test Wurm", ZoneNames::TABLE);
    Server_Card *elephant = put(players[1], "Test Elephant", ZoneNames::TABLE);
    ASSERT_NE(wurm, nullptr);
    ASSERT_NE(elephant, nullptr);
    Server_Card *spell = put(players[0], "Test Flames Plain", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(wurm->getDamage(), 2);
    EXPECT_EQ(elephant->getDamage(), 2);
}

TEST_F(GuardsAfterDamageTest, GatedDamageAllAfterDamageSkipsWhenTheGateFails)
{
    startGame();
    Server_Card *elephant = put(players[1], "Test Elephant", ZoneNames::TABLE); // nobody has power 4
    ASSERT_NE(elephant, nullptr);
    Server_Card *spell = put(players[0], "Test Flames Plain", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(elephant->getDamage(), 1);
}

// The destroy link's target is gone when the gate is measured; the artifact that the gate counts is not.
TEST_F(GuardsAfterDamageTest, GatedDealDamageAfterDestroyDamagesTheControllerWhenAnArtifactIsThere)
{
    startGame();
    put(players[0], "Test Trinket", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Disintegration", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(life(players[1]), before - 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(GuardsAfterDamageTest, GatedDealDamageAfterDestroySkipsWithoutAnArtifact)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Disintegration", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(life(players[1]), before) << "the gate fails: no damage";
}

// param:Amass.RememberAmass: the parser accepts the True form (and only it), so the Attach after the Amass is planned.
TEST_F(GuardsAfterDamageTest, ParserAcceptsAmassThatRemembersTheArmy)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Plate Mail").isEmpty())
        << reasonsOf(server.library, "Test Plate Mail").join(' ').toStdString();
}

// The Army is a token made while the plan runs: it is filed under the amass's token group, and the Attach that
// follows finds it there.
TEST_F(GuardsAfterDamageTest, AmassRemembersTheTokenItMakesForTheAttach)
{
    startGame();
    Server_Card *equipment = enter(players[0], "Test Plate Mail");
    ASSERT_NE(equipment, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *army = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Army Token")) {
            army = card;
        }
    }
    ASSERT_NE(army, nullptr) << "amass made the Army token";
    EXPECT_EQ(equipment->getParentCard(), army);
}

// An Army already on the board is remembered as a card, and the Attach finds it there too.
TEST_F(GuardsAfterDamageTest, AmassRemembersAnExistingArmyForTheAttach)
{
    startGame();
    Server_Card *first = enter(players[0], "Test Plate Mail");
    ASSERT_NE(first, nullptr);
    Server_Card *firstOffer = offerOn(players[0]);
    ASSERT_NE(firstOffer, nullptr);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], firstOffer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }
    Server_Card *second = enter(players[0], "Test Plate Mail");
    ASSERT_NE(second, nullptr);
    Server_Card *secondOffer = offerOn(players[0]);
    ASSERT_NE(secondOffer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], secondOffer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *army = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Army Token")) {
            army = card;
        }
    }
    ASSERT_NE(army, nullptr);
    EXPECT_EQ(first->getParentCard(), army);
    EXPECT_EQ(second->getParentCard(), army) << "the second amass grew the same Army";
}
