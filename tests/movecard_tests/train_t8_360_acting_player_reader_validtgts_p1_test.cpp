/** @file train_t8_360_acting_player_reader_validtgts_p1_test.cpp
 *  @brief `Effect` links with `ValidTgts$` whose `RememberObjects$` is a `&` set holding `Targeted`
 *         (`ParentTarget & Targeted`, `Self & Targeted`, `Targeted & TriggeredTarget`): the support check no longer
 *         raises `param:Effect.ValidTgts`. Scripts are the Forge lines of the cards named in each test.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList faceReasons(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool raisesValidTgts(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.contains(QLatin1String("ValidTgts"))) {
            return true;
        }
    }
    return false;
}

} // namespace

// Ravener / Dulcet Sirens: the parent's creature and the targeted opponent are remembered together.
TEST(ActingPlayerReaderValidTgtsP1, ParentTargetAndTargetedPlayerIsRead)
{
    const QStringList reasons = faceReasons(
        "A:AB$ TargetOnly | Cost$ U T | ValidTgts$ Creature | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | ValidTgts$ Opponent | RememberObjects$ ParentTarget & Targeted | "
        "StaticAbilities$ MustAttack\n"
        "SVar:MustAttack:Mode$ MustAttack | ValidCreature$ Creature.IsRemembered | MustAttack$ Player.IsRemembered | "
        "Description$ This creature attacks this player this turn if able.\n");
    EXPECT_FALSE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:Player"))) << reasons.join(", ").toStdString();
}

// Martha Jones: the source and up to one other target creature.
TEST(ActingPlayerReaderValidTgtsP1, SelfAndTargetedCreatureIsRead)
{
    const QStringList reasons =
        faceReasons("A:AB$ Effect | Cost$ T | ValidTgts$ Creature.Other+YouCtrl | TargetMin$ 0 | TargetMax$ 1 | "
                    "RememberObjects$ Self & Targeted | ExileOnMoved$ Battlefield | StaticAbilities$ Unblockable\n"
                    "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Creature.IsRemembered | Description$ x\n");
    EXPECT_FALSE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
}

// Silver Surfer, Galactus's Herald: the target creature and the damaged player.
TEST(ActingPlayerReaderValidTgtsP1, TargetedAndTriggeredTargetIsRead)
{
    const QStringList reasons = faceReasons(
        "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ TrigEffect\n"
        "SVar:TrigEffect:DB$ Effect | ValidTgts$ Creature | StaticAbilities$ MustAttack | "
        "RememberObjects$ Targeted & TriggeredTarget | ExileOnMoved$ Battlefield | "
        "Duration$ UntilTheEndOfYourNextTurn\n"
        "SVar:MustAttack:Mode$ MustAttack | ValidCreature$ Creature.IsRemembered | MustAttack$ Player.IsRemembered | "
        "Description$ x\n");
    EXPECT_FALSE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
}

// A target nothing reads still stays manual: no Targeted part in the set.
TEST(ActingPlayerReaderValidTgtsP1, TargetNothingReadsStaysManual)
{
    const QStringList reasons =
        faceReasons("A:AB$ Effect | Cost$ T | ValidTgts$ Creature | RememberObjects$ Self | StaticAbilities$ S\n"
                    "SVar:S:Mode$ CantBlockBy | ValidAttacker$ Creature.IsRemembered | Description$ x\n");
    EXPECT_TRUE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
}

// Dulcet Sirens: `MustAttack$ Remembered` reads the remembered player of a `ParentTarget & Targeted` set.
TEST(ActingPlayerReaderValidTgtsP1, MustAttackRememberedIsRead)
{
    const QStringList reasons = faceReasons(
        "A:AB$ TargetOnly | Cost$ U T | ValidTgts$ Creature | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | ValidTgts$ Opponent | RememberObjects$ ParentTarget & Targeted | "
        "StaticAbilities$ MustAttack\n"
        "SVar:MustAttack:Mode$ MustAttack | ValidCreature$ Creature.IsRemembered | MustAttack$ Remembered | "
        "Description$ x\n");
    EXPECT_FALSE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
}

// Martha Jones / Lockjaw: with "up to one" and none chosen, the Self part must still be acted on, so the link
// has to be one the resolver treats as naming itself beside its targets (no skip on an empty target list).
TEST(ActingPlayerReaderValidTgtsP1, SelfAndTargetedWithTargetMinZeroIsSupported)
{
    const QStringList reasons =
        faceReasons("A:AB$ Effect | Cost$ T | ValidTgts$ Creature.Other | TargetMin$ 0 | TargetMax$ 1 | "
                    "RememberObjects$ Self & Targeted | StaticAbilities$ Unblockable | SubAbility$ DBImm\n"
                    "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigDraw | ConditionDefined$ Self | "
                    "ConditionPresent$ Card | ConditionCompare$ GE1\n"
                    "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"
                    "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Creature.IsRemembered | Description$ x\n");
    EXPECT_FALSE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
}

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
    // Martha Jones / Lockjaw: the source and up to one other creature, until either leaves the battlefield.
    {"hound", "Name:Test Hound\nManaCost:1 G\nTypes:Creature Dog\nPT:2/2\n"
              "A:AB$ Effect | Cost$ 0 | ValidTgts$ Creature.Other | TargetMin$ 0 | TargetMax$ 1 | "
              "RememberObjects$ Self & Targeted | ExileOnMoved$ Battlefield | StaticAbilities$ Unblockable\n"
              "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Creature.IsRemembered | Description$ x\n"},
    // Ravener / Dulcet Sirens: the creature of the parent link and the targeted opponent.
    {"siren", "Name:Test Siren\nManaCost:1 U\nTypes:Creature Siren\nPT:1/1\n"
              "A:AB$ TargetOnly | Cost$ 0 | ValidTgts$ Creature | SubAbility$ DBEffect\n"
              "SVar:DBEffect:DB$ Effect | ValidTgts$ Opponent | RememberObjects$ ParentTarget & Targeted | "
              "StaticAbilities$ MustAttack\n"
              "SVar:MustAttack:Mode$ MustAttack | ValidCreature$ Creature.IsRemembered | MustAttack$ Remembered | "
              "Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 26 ? "Test Bear" : (i < 28 ? "Test Hound" : "Test Siren"), "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ActingPlayerReaderServerTest : public ::testing::Test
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

    /// Activates ability 0 of @p source and returns the token on the stack.
    Server_Card *activate(Server_Card *source)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    /// An arrow from @p token to a card (@p card) or a player (@p player).
    void aim(Server_Card *token, Server_Card *card, Server_Player *player = nullptr)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(token->getId());
        arrow.set_target_player_id(card ? players[0]->getPlayerId() : player->getPlayerId());
        if (card) {
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(card->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    Response::ResponseCode resolve(Server_Card *token)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    static QList<int> rememberedIds(const EffectStatic &entry)
    {
        QList<int> ids;
        for (const RememberedObject &object : entry.remembered) {
            ids.append(object.cardId);
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    }

    void moveToGraveyard(Server_Card *card)
    {
        Server_Player *owner = players[0];
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(owner->moveCard(ges, zone(owner, ZoneNames::TABLE), {&move}, zone(owner, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
        game->pruneEffectStatics(ges);
    }
};

// Self & Targeted with a target chosen: the source and the target are remembered together.
TEST_F(ActingPlayerReaderServerTest, SelfAndTargetedRemembersTheSourceAndTheTarget)
{
    startGame();
    Server_Card *hound = put(players[0], "Test Hound");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(hound, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *token = activate(hound);
    ASSERT_NE(token, nullptr);
    aim(token, bear);
    ASSERT_EQ(resolve(token), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    QList<int> expected{hound->getId(), bear->getId()};
    std::sort(expected.begin(), expected.end());
    EXPECT_EQ(rememberedIds(game->getEffectStatics().first()), expected);
}

// Self & Targeted with "up to one" and none chosen: the effect still acts on its own permanent.
TEST_F(ActingPlayerReaderServerTest, SelfAndTargetedWithNoTargetActsOnTheSourceAlone)
{
    startGame();
    Server_Card *hound = put(players[0], "Test Hound");
    ASSERT_NE(hound, nullptr);
    Server_Card *token = activate(hound);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(resolve(token), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(rememberedIds(game->getEffectStatics().first()), QList<int>{hound->getId()});
}

// Lockjaw: when one of the two remembered cards leaves, the effect stays for the other; it ends with the last one.
TEST_F(ActingPlayerReaderServerTest, OneRememberedCardLeavingKeepsTheEffectForTheOther)
{
    startGame();
    Server_Card *hound = put(players[0], "Test Hound");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(hound, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *token = activate(hound);
    ASSERT_NE(token, nullptr);
    aim(token, bear);
    ASSERT_EQ(resolve(token), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);

    moveToGraveyard(hound);
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "the Bear stays unblockable";
    EXPECT_EQ(rememberedIds(game->getEffectStatics().first()), QList<int>{bear->getId()});

    moveToGraveyard(bear);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

// Ravener / Dulcet Sirens: the parent's creature and the targeted opponent.
TEST_F(ActingPlayerReaderServerTest, ParentTargetAndTargetedOpponentAreRemembered)
{
    startGame();
    Server_Card *siren = put(players[0], "Test Siren");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(siren, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *token = activate(siren);
    ASSERT_NE(token, nullptr);
    aim(token, bear);
    aim(token, nullptr, players[1]);
    ASSERT_EQ(resolve(token), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const EffectStatic &entry = game->getEffectStatics().first();
    EXPECT_EQ(rememberedIds(entry), QList<int>{bear->getId()});
    EXPECT_TRUE(entry.rememberedPlayers.contains(players[1]->getPlayerId()));
}

} // namespace
