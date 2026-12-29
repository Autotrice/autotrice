/** @file t8_471_destroy_all_and_tap_all_relative_to_test.cpp
 *  @brief DestroyAll relative to a target: a card target (`AttachedTo Targeted`, and `powerGTX` reading
 *         `Targeted$CardPower`). TapAll's card target (Feint) stays manual: its later Pump reads
 *         `Defined$ Valid Creature.blockingRemembered`, which the defined-card scan does not fill.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library (this test builds standalone)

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
    // Strip Bare: destroy all Auras and Equipment attached to target creature.
    {"stripbare", "Name:Test Strip Bare\nManaCost:W\nTypes:Creature Spirit\nPT:1/1\n"
                  "A:AB$ DestroyAll | Cost$ 0 | ValidCards$ Aura.AttachedTo Targeted,Equipment.AttachedTo Targeted | "
                  "ValidTgts$ Creature\n"},
    // Street Sweeper: destroy all Auras attached to target land.
    {"sweeper", "Name:Test Sweeper\nManaCost:6\nTypes:Artifact Creature Construct\nPT:4/6\n"
                "A:AB$ DestroyAll | Cost$ 0 | ValidCards$ Card.Aura+AttachedTo Targeted | ValidTgts$ Land\n"},
    // Fell the Mighty: destroy all creatures with power greater than target creature's power.
    {"fell", "Name:Test Fell\nManaCost:4 W\nTypes:Creature Giant\nPT:2/2\n"
             "A:AB$ DestroyAll | Cost$ 0 | ValidCards$ Creature.powerGTX | ValidTgts$ Creature\n"
             "SVar:X:Targeted$CardPower\n"},
    // Steel Hellkite: destroy nonland permanents with mana value X controlled by a player it dealt combat damage.
    {"hellkite", "Name:Test Hellkite\nManaCost:6\nTypes:Artifact Creature Dragon\nPT:5/5\n"
                 "A:AB$ DestroyAll | Cost$ X | ValidCards$ Permanent.nonLand+cmcEQX+ControlledBy "
                 "Player.wasDealtCombatDamageThisTurnBySource | ActivationLimit$ 1 | Hidden$ True\n"
                 "SVar:X:Count$xPaid\n"},
    {"three", "Name:Test Three\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:3/3\n"},
    {"aura", "Name:Test Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"sword", "Name:Test Sword\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:2\n"},
    {"landaura", "Name:Test Land Aura\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Land\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Strip Bare", "Test Sweeper", "Test Fell", "Test Bear", "Test Giant", "Test Aura",
                             "Test Sword", "Test Land Aura", "Test Meadow", "Test Hellkite", "Test Three"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class DestroyAllRelativeToTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p zoneName.
    static Server_Card *put(Server_Player *player, const QString &name, const QString &zoneName)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *target = player->getZones().value(zoneName);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, target, 0, 0), Response::RespOk);
                return target->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void attach(Server_Player *owner, Server_Card *attachment, Server_Card *host)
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

    /// Activates ability 0 of @p source, aims it at @p target when non-null, and resolves it.
    static Response::ResponseCode
    runAbility(Server_Player *player, Server_Card *source, Server_Card *target, bool *aimed)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto activated = player->cmdActivateAbility(cmd, rc, ges);
        if (activated != Response::RespOk) {
            return activated;
        }
        const QList<Server_Card *> stack = player->getZones().value(ZoneNames::STACK)->getCards();
        if (stack.isEmpty()) {
            return Response::RespContextError;
        }
        Server_Card *token = stack.last();
        if (target) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(player->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(token->getId());
            arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(target->getId());
            GameEventStorage arrowEvents;
            const auto made = player->cmdCreateArrow(arrow, rc, arrowEvents);
            if (aimed) {
                *aimed = made == Response::RespOk;
            }
        }
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(token->getId());
        GameEventStorage done;
        return player->cmdResolveCard(resolveCmd, rc, done);
    }

    /// Records @p amount combat damage from @p source to @p victim in this turn's history.
    void recordCombatDamage(Server_Card *source, Server_Player *victim, int amount = 5)
    {
        rules::TurnDamageEvent event;
        event.source = qMakePair(source->getSerial(), source->getZoneChanges());
        event.recipientPlayerId = victim->getPlayerId();
        event.combat = true;
        event.amount = amount;
        auto history = std::make_shared<rules::TurnHistory>(*game->getTurnHistory());
        history->damageEvents.append(event);
        game->restoreTurnHistory(history, game->getTurnHistoryEpoch());
    }

    /// Activates the Hellkite with X paid from the green pool and resolves it.
    static Response::ResponseCode
    runHellkite(Server_Player *player, Server_Card *source, int x, bool sourceLeavesFirst = false)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String("g")) {
                c->setCount(x);
            }
        }
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        cmd.set_x(x);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto activated = player->cmdActivateAbility(cmd, rc, ges);
        if (activated != Response::RespOk) {
            return activated;
        }
        const QList<Server_Card *> stack = player->getZones().value(ZoneNames::STACK)->getCards();
        if (stack.isEmpty()) {
            return Response::RespContextError;
        }
        if (sourceLeavesFirst) {
            // In response, the Hellkite dies: the ability resolves on its last known information (CR 608.2h).
            Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
            CardToMove move;
            move.set_card_id(source->getId());
            GameEventStorage leaves;
            EXPECT_EQ(player->moveCard(leaves, table, {&move}, player->getZones().value(ZoneNames::GRAVE), 0, 0),
                      Response::RespOk);
        }
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(stack.last()->getId());
        GameEventStorage done;
        return player->cmdResolveCard(resolveCmd, rc, done);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static bool onTable(Server_Player *p, const Server_Card *card)
    {
        return p->getZones().value(ZoneNames::TABLE)->getCards().contains(const_cast<Server_Card *>(card));
    }

    static int count(Server_Player *player, const QString &zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }
};

TEST(DestroyAllRelativeToSupport, DestroyAllReadsATargetedCard)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto reasons = [](const char *line, const QMap<QString, QString> *svars = nullptr) {
        return checkAbilityLink(ScriptAbility::parse(line), false, svars);
    };
    // Strip Bare: both spellings of the attachment host, and a comma list.
    EXPECT_TRUE(reasons("SP$ DestroyAll | ValidCards$ Aura.AttachedTo Targeted | ValidTgts$ Creature").isEmpty());
    EXPECT_TRUE(reasons("SP$ DestroyAll | ValidCards$ Card.Aura+AttachedTo Targeted | ValidTgts$ Creature").isEmpty());
    EXPECT_TRUE(reasons("SP$ DestroyAll | ValidCards$ Aura.AttachedTo Targeted,Equipment.AttachedTo Targeted | "
                        "ValidTgts$ Creature")
                    .isEmpty());
    // Fell the Mighty: X is the target's power, bound when the sweep resolves.
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Targeted$CardPower")}};
    EXPECT_TRUE(reasons("SP$ DestroyAll | ValidCards$ Creature.powerGTX | ValidTgts$ Creature", &svars).isEmpty());
    // A list of a player and a card is not one target.
    EXPECT_FALSE(reasons("SP$ DestroyAll | ValidCards$ Creature | ValidTgts$ Creature,Player").isEmpty());
}

TEST(DestroyAllRelativeToSupport, TapAllCardTargetStaysManual)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // t8-471: Feint's TapAll would work, but its second Pump reads `Defined$ Valid Creature.blockingRemembered`
    // and the defined-card scan fills no remembered combat relations (defined_resolver.cpp, claimed elsewhere).
    // The whole chain stays manual rather than tapping only.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ TapAll | ValidCards$ Creature.blockingRemembered | "
                                                       "ValidTgts$ Creature.attacking | RememberTargets$ True"))
                     .isEmpty());
    // A TapAll limited to a player keeps working.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ TapAll | ValidCards$ Creature | ValidTgts$ Player")).isEmpty());
}

TEST(DestroyAllRelativeToSupport, SteelHellkiteScriptIsSupported)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$xPaid")}};
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ DestroyAll | Cost$ X | ValidCards$ "
                                                      "Permanent.nonLand+cmcEQX+ControlledBy "
                                                      "Player.wasDealtCombatDamageThisTurnBySource | "
                                                      "ActivationLimit$ 1 | Hidden$ True"),
                                 false, &svars)
                    .isEmpty());
}

TEST_F(DestroyAllRelativeToTest, SteelHellkiteDestroysOnlyTheDamagedPlayersPermanentsOfValueX)
{
    startGame();
    Server_Card *hellkite = put(players[0], "Test Hellkite", ZoneNames::TABLE);
    Server_Card *hitBear = put(players[1], "Test Bear", ZoneNames::TABLE);   // mana value 2
    Server_Card *hitThree = put(players[1], "Test Three", ZoneNames::TABLE); // mana value 3
    Server_Card *hitLand = put(players[1], "Test Meadow", ZoneNames::TABLE);
    Server_Card *ownBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(hellkite && hitBear && hitThree && hitLand && ownBear);
    recordCombatDamage(hellkite, players[1]);
    ASSERT_EQ(runHellkite(players[0], hellkite, 2), Response::RespOk);
    EXPECT_FALSE(onTable(players[1], hitBear));
    EXPECT_TRUE(onTable(players[1], hitThree));
    EXPECT_TRUE(onTable(players[1], hitLand));
    EXPECT_TRUE(onTable(players[0], ownBear)); // its controller was not dealt damage
}

TEST_F(DestroyAllRelativeToTest, SteelHellkiteStillDestroysAfterItLeavesInResponse)
{
    startGame();
    Server_Card *hellkite = put(players[0], "Test Hellkite", ZoneNames::TABLE);
    Server_Card *hitBear = put(players[1], "Test Bear", ZoneNames::TABLE); // mana value 2
    ASSERT_TRUE(hellkite && hitBear);
    recordCombatDamage(hellkite, players[1]);
    ASSERT_EQ(runHellkite(players[0], hellkite, 2, true), Response::RespOk);
    EXPECT_FALSE(onTable(players[0], hellkite));
    EXPECT_FALSE(onTable(players[1], hitBear)); // the damage was dealt by that object before it left
}

TEST_F(DestroyAllRelativeToTest, SteelHellkiteDestroysNothingWithoutCombatDamage)
{
    startGame();
    Server_Card *hellkite = put(players[0], "Test Hellkite", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ownBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(hellkite && bear && ownBear);
    ASSERT_EQ(runHellkite(players[0], hellkite, 2), Response::RespOk);
    EXPECT_TRUE(onTable(players[1], bear));
    EXPECT_TRUE(onTable(players[0], ownBear));
}

TEST_F(DestroyAllRelativeToTest, StripBareDestroysOnlyWhatIsAttachedToTheTargetAndUndoes)
{
    startGame();
    Server_Card *target = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bystander = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *onTarget = put(players[0], "Test Aura", ZoneNames::TABLE);
    Server_Card *sword = put(players[0], "Test Sword", ZoneNames::TABLE);
    Server_Card *onBystander = put(players[1], "Test Aura", ZoneNames::TABLE);
    Server_Card *caster = put(players[0], "Test Strip Bare", ZoneNames::TABLE);
    ASSERT_TRUE(target && bystander && onTarget && sword && onBystander && caster);
    attach(players[0], onTarget, target);
    attach(players[0], sword, target);
    attach(players[1], onBystander, bystander);
    bool aimed = false;
    ASSERT_EQ(runAbility(players[0], caster, target, &aimed), Response::RespOk);
    EXPECT_TRUE(aimed);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Aura"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Sword"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Aura"), 1); // attached to another creature: kept
    EXPECT_TRUE(onTable(players[0], target));
    EXPECT_TRUE(onTable(players[1], bystander));
    // All of it comes back in one undo, attachments included.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Aura"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Sword"), 1);
    EXPECT_EQ(onTarget->getParentCard(), target);
    EXPECT_EQ(sword->getParentCard(), target);
}

TEST_F(DestroyAllRelativeToTest, StreetSweeperDestroysAurasOnTheTargetLandOnly)
{
    startGame();
    Server_Card *land = put(players[1], "Test Meadow", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *onLand = put(players[1], "Test Land Aura", ZoneNames::TABLE);
    Server_Card *onBear = put(players[1], "Test Aura", ZoneNames::TABLE);
    Server_Card *sweeper = put(players[0], "Test Sweeper", ZoneNames::TABLE);
    ASSERT_TRUE(land && bear && onLand && onBear && sweeper);
    attach(players[1], onLand, land);
    attach(players[1], onBear, bear);
    bool aimed = false;
    ASSERT_EQ(runAbility(players[0], sweeper, land, &aimed), Response::RespOk);
    EXPECT_TRUE(aimed);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Land Aura"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Aura"), 1); // its host is no land
    EXPECT_TRUE(onTable(players[1], land));
    EXPECT_TRUE(onTable(players[1], bear));
}

TEST_F(DestroyAllRelativeToTest, FellTheMightyDestroysCreaturesStrongerThanTheTarget)
{
    startGame();
    Server_Card *target = put(players[0], "Test Bear", ZoneNames::TABLE); // 2/2
    Server_Card *big = put(players[1], "Test Giant", ZoneNames::TABLE);   // 3/3
    Server_Card *peer = put(players[1], "Test Bear", ZoneNames::TABLE);   // 2/2
    Server_Card *caster = put(players[0], "Test Fell", ZoneNames::TABLE);
    ASSERT_TRUE(target && big && peer && caster);
    bool aimed = false;
    ASSERT_EQ(runAbility(players[0], caster, target, &aimed), Response::RespOk);
    EXPECT_TRUE(aimed);
    EXPECT_FALSE(onTable(players[1], big));
    EXPECT_TRUE(onTable(players[1], peer));
    EXPECT_TRUE(onTable(players[0], target));
    EXPECT_TRUE(onTable(players[0], caster));
}

} // namespace
