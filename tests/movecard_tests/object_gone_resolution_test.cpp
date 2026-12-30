/** @file object_gone_resolution_test.cpp
 *  @brief CR 608.2b / 608.2h / 400.7: an ability whose source or target is gone resolves the rest of its links, reads
 *         last known information for a value it needs, and drops only the part that acts on the gone object.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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
    {"trainer", "Name:Test Trainer\nManaCost:1 W\nTypes:Creature Human Knight\nPT:2/2\n"
                "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigCounter\n"
                "SVar:TrigCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"mover", "Name:Test Mover\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
              "A:AB$ MoveCounter | Cost$ 0 | ValidTgts$ Creature.YouCtrl | TargetMin$ 2 | TargetMax$ 2 | "
              "CounterType$ P1P1 | CounterNum$ 1\n"},
    {"zack",
     "Name:Test Zack\nManaCost:W\nTypes:Creature Human Soldier\nPT:2/2\n"
     "A:AB$ Pump | Cost$ Sac<1/CARDNAME> | ValidTgts$ Creature.YouCtrl | KW$ Indestructible | "
     "SubAbility$ DBPutCounter\n"
     "SVar:DBPutCounter:DB$ PutCounter | Defined$ Targeted | CounterType$ EachFromSource | EachFromSource$ Self\n"},
    {"offer", "Name:Test Offer\nManaCost:1 W\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
              "DefinedPlayer$ TargetedController | Chooser$ TargetedController | Optional$ True | "
              "WithCountersType$ AEGIS\n"},
    // The attack trigger sets up a delayed trigger: gain life, and one that returns the source itself.
    {"herald", "Name:Test Herald\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
               "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigDelay\n"
               "SVar:TrigDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigHeal\n"
               "SVar:TrigHeal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"phoenix", "Name:Test Phoenix\nManaCost:1 R\nTypes:Creature Phoenix\nPT:2/2\n"
                "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigDelay\n"
                "SVar:TrigDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn\n"
                "SVar:TrigReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield\n"},
    {"martyr", "Name:Test Martyr\nManaCost:1 R\nTypes:Creature Human\nPT:2/2\n"
               "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigDelay\n"
               "SVar:TrigDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigSac\n"
               "SVar:TrigSac:DB$ Sacrifice | Defined$ Self\n"},
    {"oracle", "Name:Test Oracle\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
               "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigEffect\n"
               "SVar:TrigEffect:DB$ Effect | Triggers$ TrigUpkeep | Duration$ Permanent\n"
               "SVar:TrigUpkeep:Mode$ Phase | Phase$ Upkeep | Execute$ TrigHeal | TriggerDescription$ Gain 2 life.\n"
               "SVar:TrigHeal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"banner", "Name:Test Banner\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
               "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigEffect\n"
               "SVar:TrigEffect:DB$ Effect | StaticAbilities$ Rally | Duration$ Permanent\n"
               "SVar:Rally:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | Description$ +1/+0.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Trainer", "Test Trainer", "Test Mover", "Test Mover", "Test Zack", "Test Zack",
                             "Test Offer", "Test Offer", "Test Bear", "Test Bear", "Test Bear", "Test Bear",
                             "Test Herald", "Test Phoenix", "Test Martyr", "Test Oracle", "Test Banner"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ObjectGoneResolutionTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    /// A new game with the same two people, for a test that runs once per case.
    void startAgain()
    {
        delete game;
        game = nullptr;
        for (int i = 0; i < 2; ++i) {
            delete uis[i];
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = zone(player, from);
            Server_CardZone *dest = zone(player, to);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(QString::fromLatin1(from) == QLatin1String(ZoneNames::DECK) ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, source, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode moveTo(Server_Card *card, const char *to)
    {
        auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        Server_CardZone *target = holder->getZones().value(to);
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        return holder->moveCard(ges, card->getZone(), {&move}, target, 0, 0);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer local(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, local, ges);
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

    Response::ResponseCode declareAttacker(Server_Player *player, Server_Card *card, int defenderId)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defenderId);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        return player->cmdDeclareAttacker(cmd, rc, ges);
    }

    Response::ResponseCode confirmAttackers()
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        return players[0]->cmdConfirmCombat(cmd, rc, ges);
    }

    Response::ResponseCode arm(Server_Player *player, Server_Card *card, int abilityIndex, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_ability_index(abilityIndex);
        cmd.set_pay_cost(true);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Response::ResponseCode target(Server_Player *caster, Server_Card *spell, Server_Card *card)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(card->getId());
        ResponseContainer local(0);
        GameEventStorage ges;
        return caster->cmdCreateArrow(arrow, local, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    /// @p attacker attacks, so its own attack trigger is on the stack.
    Server_Card *attackTrigger(Server_Card *attacker)
    {
        game->setActivePhase(5);
        EXPECT_EQ(declareAttacker(players[0], attacker, players[1]->getPlayerId()), Response::RespOk);
        EXPECT_EQ(confirmAttackers(), Response::RespOk);
        const QList<Server_Card *> waiting = offers(players[0]);
        EXPECT_EQ(waiting.size(), 1);
        return waiting.isEmpty() ? nullptr : waiting.first();
    }

    Server_Card *tokenOf(const QString &name)
    {
        GameEventStorage ges;
        return players[0]->createTokenCard(zone(players[0], ZoneNames::TABLE), {name, QString()}, 0, 0, QString(), true,
                                           ges);
    }

    static Response::ResponseCode moveAcross(Server_Card *card, Server_CardZone *target)
    {
        auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        const Server_AbstractPlayer::CrossOwnerMoves toItsOwner(holder);
        return holder->moveCard(ges, card->getZone(), {&move}, target, 0, 0);
    }

    /// What the attack trigger of @p name made still does its work.
    void expectStillWorks(const QString &name, const Server_Card *bear)
    {
        if (name == QLatin1String("Test Banner")) {
            EXPECT_EQ(bear->getPT(), QStringLiteral("3/2"));
            return;
        }
        if (name == QLatin1String("Test Oracle")) {
            game->setActivePlayer(players[0]->getPlayerId());
            game->setActivePhase(1);
        } else {
            game->setActivePhase(10);
        }
        const QList<Server_Card *> waiting = offers(players[0]);
        ASSERT_EQ(waiting.size(), 1);
        const int before = lifeOf(players[0]);
        ASSERT_EQ(resolve(players[0], waiting.first()), Response::RespOk);
        EXPECT_EQ(lifeOf(players[0]), before + 2);
    }

    /// The end step comes: resolves the one delayed trigger it sets off.
    void resolveEndStepTrigger()
    {
        game->setActivePhase(10);
        const QList<Server_Card *> waiting = offers(players[0]);
        ASSERT_EQ(waiting.size(), 1);
        ASSERT_EQ(resolve(players[0], waiting.first()), Response::RespOk);
        EXPECT_TRUE(offers(players[0]).isEmpty());
    }

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    void setCounter(Server_Player *player, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
        GameEventStorage recomputeGes;
        game->recomputeStatics(recomputeGes);
    }

    static int counterOf(const Server_Card *card, const char *type)
    {
        const int id = card->counterIdForType(QString::fromLatin1(type));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        QString text;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    text += QString::fromStdString(notice.reason());
                }
            }
        }
        return text;
    }
};

} // namespace

TEST_F(ObjectGoneResolutionTest, ASourceThatLeftIsNotTheTrainingPermanent)
{
    startGame();
    game->setActivePhase(5);
    Server_Card *trainer = put(players[0], QStringLiteral("Test Trainer"));
    ASSERT_NE(trainer, nullptr);
    ASSERT_EQ(declareAttacker(players[0], trainer, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *ability = offers(players[0]).first();
    ASSERT_EQ(moveTo(trainer, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(resolve(players[0], ability), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(ObjectGoneResolutionTest, ABlinkedSourceIsANewObjectAndIsNotGivenTheCounter)
{
    startGame();
    game->setActivePhase(5);
    Server_Card *trainer = put(players[0], QStringLiteral("Test Trainer"));
    ASSERT_NE(trainer, nullptr);
    ASSERT_EQ(declareAttacker(players[0], trainer, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *ability = offers(players[0]).first();
    ASSERT_EQ(moveTo(trainer, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(moveTo(trainer, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(resolve(players[0], ability), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(counterOf(trainer, "P1P1"), 0);
}

TEST_F(ObjectGoneResolutionTest, ACounterMoveWithAVanishedTargetDoesNothing)
{
    startGame();
    Server_Card *mover = put(players[0], QStringLiteral("Test Mover"));
    Server_Card *first = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *second = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(mover, nullptr);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    setCounter(players[0], first, "P1P1", 1);
    GameEventStorage activateGes;
    ASSERT_EQ(arm(players[0], mover, 0, activateGes), Response::RespOk);
    Server_Card *ability = stackTop(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(target(players[0], ability, first), Response::RespOk);
    ASSERT_EQ(target(players[0], ability, second), Response::RespOk);
    ASSERT_EQ(moveTo(first, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(resolve(players[0], ability), Response::RespOk);
    EXPECT_EQ(counterOf(second, "P1P1"), 0);
    EXPECT_EQ(counterOf(mover, "P1P1"), 0);
}

TEST_F(ObjectGoneResolutionTest, AChangeZoneWhoseControllerDecidesIsRefusedWithoutATarget)
{
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    Server_Card *spell = put(players[0], QStringLiteral("Test Offer"), ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer local(0);
    GameEventStorage ges;
    EXPECT_NE(players[0]->cmdResolveCard(cmd, local, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("draw an arrow"))) << refusalOf(ges).toStdString();
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell));
}

TEST_F(ObjectGoneResolutionTest, CountersOfASacrificedSourceAreReadFromItsLastKnownInformation)
{
    startGame();
    Server_Card *zack = put(players[0], QStringLiteral("Test Zack"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(zack, nullptr);
    ASSERT_NE(bear, nullptr);
    setCounter(players[0], zack, "P1P1", 1);
    GameEventStorage activateGes;
    ASSERT_EQ(arm(players[0], zack, 0, activateGes), Response::RespOk);
    Server_Card *ability = stackTop(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(target(players[0], ability, bear), Response::RespOk);
    GameEventStorage resolveGes;
    Command_ResolveCard cmd;
    cmd.set_card_id(ability->getId());
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, resolveGes), Response::RespOk);
    EXPECT_EQ(zack->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(counterOf(bear, "P1P1"), 1);
}

// CR 603.7 / 113.7a: the ability resolves without its source, so its delayed trigger is made (issue #4527).
TEST_F(ObjectGoneResolutionTest, ASourceThatDiedStillMakesItsDelayedTriggerAndUndoTakesItBack)
{
    startGame();
    Server_Card *herald = put(players[0], QStringLiteral("Test Herald"));
    ASSERT_NE(herald, nullptr);
    Server_Card *ability = attackTrigger(herald);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(moveTo(herald, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].delayed);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    const int before = lifeOf(players[0]);
    resolveEndStepTrigger();
    EXPECT_EQ(lifeOf(players[0]), before + 2);
}

TEST_F(ObjectGoneResolutionTest, ADelayedTriggerActsOnItsSourceWhereItWent)
{
    startGame();
    Server_Card *phoenix = put(players[0], QStringLiteral("Test Phoenix"));
    ASSERT_NE(phoenix, nullptr);
    Server_Card *ability = attackTrigger(phoenix);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(moveTo(phoenix, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    resolveEndStepTrigger();
    EXPECT_EQ(phoenix->getZone()->getName(), QString(ZoneNames::TABLE));
}

// CR 400.7: what came back is another permanent, so it isn't sacrificed; before or after the trigger was made.
TEST_F(ObjectGoneResolutionTest, ADelayedTriggerLeavesTheNewObjectItsSourceBecameAlone)
{
    for (const bool backBeforeItResolves : {true, false}) {
        SCOPED_TRACE(backBeforeItResolves);
        startAgain();
        Server_Card *martyr = put(players[0], QStringLiteral("Test Martyr"));
        ASSERT_NE(martyr, nullptr);
        Server_Card *ability = attackTrigger(martyr);
        ASSERT_NE(ability, nullptr);
        ASSERT_EQ(moveTo(martyr, ZoneNames::GRAVE), Response::RespOk);
        if (backBeforeItResolves) {
            ASSERT_EQ(moveTo(martyr, ZoneNames::TABLE), Response::RespOk);
        }
        ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
        ASSERT_EQ(game->getEffectStatics().size(), 1);
        if (!backBeforeItResolves) {
            ASSERT_EQ(moveTo(martyr, ZoneNames::TABLE), Response::RespOk);
        }
        game->setActivePhase(10);
        ASSERT_EQ(offers(players[0]).size(), 1);
        ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
        EXPECT_EQ(martyr->getZone()->getName(), QString(ZoneNames::TABLE));
    }
}

// CR 400.7: a departed source in the graveyard that leaves and returns is a new object, so the delayed trigger leaves
// it there instead of returning it to the battlefield.
TEST_F(ObjectGoneResolutionTest, ADelayedTriggerLeavesAReturnedGraveyardSourceAlone)
{
    startGame();
    Server_Card *phoenix = put(players[0], QStringLiteral("Test Phoenix"));
    ASSERT_NE(phoenix, nullptr);
    Server_Card *ability = attackTrigger(phoenix);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(moveTo(phoenix, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(moveTo(phoenix, ZoneNames::EXILE), Response::RespOk);
    ASSERT_EQ(moveTo(phoenix, ZoneNames::GRAVE), Response::RespOk);
    game->setActivePhase(10);
    const QList<Server_Card *> waiting = offers(players[0]);
    ASSERT_EQ(waiting.size(), 1);
    Command_ResolveCard cmd;
    cmd.set_card_id(waiting.first()->getId());
    GameEventStorage ges;
    const auto resp = players[0]->cmdResolveCard(cmd, rc, ges);
    EXPECT_EQ(resp, Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(phoenix->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(ObjectGoneResolutionTest, ATokenSourceThatCeasedToExistStillMakesItsDelayedTrigger)
{
    startGame();
    Server_Card *token = tokenOf(QStringLiteral("Test Herald"));
    ASSERT_NE(token, nullptr);
    Server_Card *ability = attackTrigger(token);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(moveTo(token, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const int before = lifeOf(players[0]);
    resolveEndStepTrigger();
    EXPECT_EQ(lifeOf(players[0]), before + 2);
}

TEST_F(ObjectGoneResolutionTest, ADelayedTriggerOutlivesTheTokenThatMadeIt)
{
    startGame();
    Server_Card *token = tokenOf(QStringLiteral("Test Herald"));
    ASSERT_NE(token, nullptr);
    Server_Card *ability = attackTrigger(token);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    ASSERT_EQ(moveTo(token, ZoneNames::GRAVE), Response::RespOk);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    const int before = lifeOf(players[0]);
    resolveEndStepTrigger();
    EXPECT_EQ(lifeOf(players[0]), before + 2);
}

TEST_F(ObjectGoneResolutionTest, ASourceThatLeftStillMakesItsEffect)
{
    for (const bool asToken : {false, true}) {
        SCOPED_TRACE(asToken);
        startAgain();
        const QString name = QStringLiteral("Test Oracle");
        Server_Card *oracle = asToken ? tokenOf(name) : put(players[0], name);
        ASSERT_NE(oracle, nullptr);
        Server_Card *ability = attackTrigger(oracle);
        ASSERT_NE(ability, nullptr);
        ASSERT_EQ(moveTo(oracle, ZoneNames::GRAVE), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(ability->getId());
        GameEventStorage resolveGes;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, resolveGes), Response::RespOk)
            << refusalOf(resolveGes).toStdString();
        EXPECT_EQ(game->getEffectStatics().size(), 1);
        Command_UndoResolve undo;
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
        EXPECT_TRUE(game->getEffectStatics().isEmpty());
    }
}

// The card its source has become goes its own way: what the ability made doesn't end or change with it.
TEST_F(ObjectGoneResolutionTest, WhatADepartedSourceMadeLastsWhenItsCardMovesAgain)
{
    for (const char *name : {"Test Herald", "Test Oracle", "Test Banner"}) {
        for (const char *to : {ZoneNames::EXILE, ZoneNames::TABLE, ZoneNames::DECK, ZoneNames::HAND}) {
            SCOPED_TRACE(std::string(name) + " to " + to);
            startAgain();
            Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
            Server_Card *source = put(players[0], QString::fromLatin1(name));
            ASSERT_NE(bear, nullptr);
            ASSERT_NE(source, nullptr);
            Server_Card *ability = attackTrigger(source);
            ASSERT_NE(ability, nullptr);
            ASSERT_EQ(moveTo(source, ZoneNames::GRAVE), Response::RespOk);
            ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
            ASSERT_EQ(moveTo(source, to), Response::RespOk);
            if (QByteArray(to) == ZoneNames::TABLE) {
                source->setCopyOf(QStringLiteral("Test Bear")); // it came back as a copy of something else
            }
            GameEventStorage ges;
            game->recomputeStatics(ges);
            ASSERT_EQ(game->getEffectStatics().size(), 1);
            expectStillWorks(QString::fromLatin1(name), bear);
        }
    }
}

// CR 800.4a: the effect is its controller's, so it goes on when the owner of the source leaves the game.
TEST_F(ObjectGoneResolutionTest, WhatADepartedSourceMadeLastsWhenItsOwnerLeaves)
{
    for (const char *name : {"Test Herald", "Test Oracle"}) {
        SCOPED_TRACE(name);
        startAgain();
        Server_Card *source = put(players[1], QString::fromLatin1(name));
        ASSERT_NE(source, nullptr);
        ASSERT_EQ(moveAcross(source, zone(players[0], ZoneNames::TABLE)), Response::RespOk);
        Server_Card *ability = attackTrigger(source);
        ASSERT_NE(ability, nullptr);
        ASSERT_EQ(moveAcross(source, zone(players[1], ZoneNames::GRAVE)), Response::RespOk);
        ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
        players[1]->setConceded(true);
        GameEventStorage ges;
        game->recomputeStatics(ges);
        ASSERT_EQ(game->getEffectStatics().size(), 1);
        expectStillWorks(QString::fromLatin1(name), nullptr);
    }
}

// The script source is read by effectsupport::scriptSourceOf. A handler's own copy forgets a source that left.
TEST(ScriptSourceGuard, HandlersDoNotLookUpTheScriptSourceThemselves)
{
    const QDir root(QString::fromUtf8(COCKATRICE_SOURCE_DIR));
    QDirIterator it(root.filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game")),
                    {QStringLiteral("*.cpp")}, QDir::Files, QDirIterator::Subdirectories);
    // These read a fact about the spell or a source still in play, not the script the lines come from.
    const QMap<QString, int> allowed = {{QStringLiteral("link_condition_gate.cpp"), 1},
                                        {QStringLiteral("effect_static_handler.cpp"), 1}, // the flashback grant
                                        {QStringLiteral("add_phase_handler.cpp"), 1}};
    int files = 0;
    while (it.hasNext()) {
        QFile file(it.next());
        ASSERT_TRUE(file.open(QIODevice::ReadOnly));
        ++files;
        const QString text = QString::fromUtf8(file.readAll()).simplified();
        const int copies = text.count(QStringLiteral("isOfferedTrigger() ? ctx.spell : ctx.sourcePermanent")) +
                           text.count(QStringLiteral("getOfferedEvent().newCard.data()"));
        EXPECT_EQ(copies, allowed.value(it.fileName())) << it.fileName().toStdString();
    }
    EXPECT_GT(files, 0);
}
