/** @file damage_source_test.cpp
 *  @brief Tests for DAMAGE-SOURCE: DealDamage's DamageSource$ names the permanent that set an Entered trigger off
 *         (TriggeredCard / TriggeredCardLKICopy); its power and keywords, not the trigger source's, decide the damage.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"snake", "Name:Test Snake\nManaCost:1 G\nTypes:Creature Snake\nPT:1/1\nK:Deathtouch\n"},
    {"leech", "Name:Test Leech\nManaCost:2 G\nTypes:Creature Leech\nPT:2/2\nK:Lifelink\n"},
    // T8-914: "another creature you control dies: it deals damage equal to its power to target player".
    {"avenger",
     "Name:Test Avenger\nManaCost:5 R R\nTypes:Creature Avatar\nPT:5/5\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl+Other | "
     "TriggerZones$ Battlefield | Execute$ TrigDamage\n"
     "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Player,Planeswalker | NumDmg$ X | "
     "DamageSource$ TriggeredCardLKICopy\nSVar:X:TriggeredCard$CardPower\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 G\nTypes:Creature Wolf\nPT:3/3\n"},
    {"pinger", "Name:Test Pinger\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
               "TriggerZones$ Battlefield | Execute$ TrigDmg\n"
               "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | DamageSource$ TriggeredCard\n"},
    // J5e: `Any.!<Type>` keeps the players and filters the cards.
    {"anypinger", "Name:Test Any Pinger\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                  "TriggerZones$ Battlefield | Execute$ TrigDmg\n"
                  "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any.!Golem | NumDmg$ 2 | DamageSource$ TriggeredCard\n"},
};

/// Real Forge scripts (FORGE_CARDSFOLDER), by file; the tests skip when it is unset.
const char *kRealCards[] = {"w/warstorm_surge.txt", "s/scourge_of_valkas.txt", "d/dragon_tempest.txt"};
const char *kRealNames[] = {"Warstorm Surge", "Scourge of Valkas", "Dragon Tempest"};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        for (const char *name : {"Test Bear", "Test Golem", "Test Snake", "Test Wolf", "Test Leech", "Test Avenger",
                                 "Test Pinger", "Test Any Pinger"}) {
            deck.addCard(name, "main");
        }
    }
    if (!realScript(kRealCards[0]).isEmpty()) {
        for (const char *name : kRealNames) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class DamageSourceTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const char *file : kRealCards) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(file, text);
            }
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
        ResponseContainer rc(0);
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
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
};

} // namespace

namespace
{
class DamageSourceFlowTest : public DamageSourceTest
{
protected:
    /// A client's move of @p card from hand to the battlefield (offers the Entered triggers).
    Response::ResponseCode enter(Server_Player *player, Server_Card *card)
    {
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
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }
    static Server_Card *offer(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
    bool haveReal() const
    {
        return !realScript(kRealCards[0]).isEmpty();
    }
};
} // namespace

TEST_F(DamageSourceFlowTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    rules::TriggerScope entered;
    entered.hasTriggeredCard = true;
    const auto link = [&](const char *text, const rules::TriggerScope &scope) {
        return checkAbilityLink(ScriptAbility::parse(text), false, nullptr, scope);
    };
    EXPECT_EQ(link("DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | DamageSource$ TriggeredCard", entered),
              QStringList{});
    EXPECT_EQ(link("DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | DamageSource$ TriggeredCardLKICopy", entered),
              QStringList{});
    EXPECT_EQ(link("DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | DamageSource$ Self", {}), QStringList{});
    EXPECT_TRUE(link("DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | DamageSource$ TriggeredCard", {})
                    .contains("param:DealDamage.DamageSource"));
    EXPECT_TRUE(link("DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | DamageSource$ ParentTarget", entered)
                    .contains("param:DealDamage.DamageSource"));
    EXPECT_TRUE(link("DB$ DamageAll | ValidCards$ Creature | NumDmg$ 2 | DamageSource$ Targeted", entered)
                    .contains("param:DamageAll.DamageSource"));
}

TEST_F(DamageSourceFlowTest, J5eAnyAndSpellFormsAreSupported)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto link = [&](const char *text) {
        return checkAbilityLink(ScriptAbility::parse(text), false, nullptr, {});
    };
    EXPECT_EQ(link("DB$ DealDamage | ValidTgts$ Any.!Dinosaur | NumDmg$ 2"), QStringList{});
    EXPECT_EQ(link("DB$ DealDamage | ValidTgts$ Any.!EnchantedBy | NumDmg$ 2"), QStringList{});
    // A property only a card answers would drop the players: refused with its reason.
    EXPECT_TRUE(link("DB$ DealDamage | ValidTgts$ Any.dealtDamageThisTurn | NumDmg$ 1")
                    .contains("valid:ValidTgts.Any.dealtDamageThisTurn"));
    EXPECT_EQ(link("DB$ Counter | TargetType$ Spell | ValidTgts$ Card | ConditionDefined$ Targeted | "
                   "ConditionPresent$ Spell.Blue"),
              QStringList{});
    EXPECT_EQ(link("DB$ Counter | TargetType$ Spell | ValidTgts$ Card | ConditionDefined$ Targeted | "
                   "ConditionPresent$ Spell.kicked"),
              QStringList{});
    EXPECT_EQ(link("DB$ Scry | ScryNum$ 2 | ConditionDefined$ Targeted | ConditionPresent$ Spell.Jace+Planeswalker"),
              QStringList{});
}

TEST_F(DamageSourceFlowTest, EnteringCreatureIsTheSourceAndUndoRestores)
{
    startGame();
    put(players[0], "Test Pinger", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(enter(players[0], bear), Response::RespOk);
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(DamageSourceFlowTest, AnyNotATypeRefusesThatTypeAndKeepsEverythingElseLegal)
{
    startGame();
    put(players[0], "Test Any Pinger", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(enter(players[0], bear), Response::RespOk);
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    // A Golem is not a legal target: the arrow or the resolve is refused, and nothing is damaged.
    if (arrow(players[0], trigger, golem) == Response::RespOk) {
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], trigger, ges), Response::RespOk);
    }
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(DamageSourceFlowTest, AnyNotATypeStillTargetsPlayersAndUndoRestores)
{
    startGame();
    put(players[0], "Test Any Pinger", ZoneNames::TABLE);
    Server_Card *wolf = put(players[1], "Test Wolf", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(enter(players[0], bear), Response::RespOk);
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    const int before = life(players[1]);
    ASSERT_EQ(arrow(players[0], trigger, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), before - 2);
    EXPECT_EQ(wolf->getDamage(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(DamageSourceFlowTest, DeathtouchOfTheEnteringCreatureIsLethal)
{
    startGame();
    put(players[0], "Test Pinger", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *snake = put(players[0], "Test Snake", ZoneNames::HAND);
    ASSERT_EQ(enter(players[0], snake), Response::RespOk);
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 0); // 2 deathtouch damage (CR 702.2b)
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
}

TEST_F(DamageSourceFlowTest, AutomationOffOffersNothing)
{
    startGame(false);
    put(players[0], "Test Pinger", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(enter(players[0], bear), Response::RespOk);
    EXPECT_EQ(offer(players[0]), nullptr);
}

TEST_F(DamageSourceFlowTest, RealWarstormSurgeDealsTheEnteringCreaturesPower)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[0], "Warstorm Surge", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *wolf = put(players[0], "Test Wolf", ZoneNames::HAND);
    ASSERT_EQ(enter(players[0], wolf), Response::RespOk);
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(DamageSourceFlowTest, RealCardsNoLongerReportDamageSource)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *name : kRealNames) {
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(lookup) << name;
        for (const auto &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            for (const QString &reason : ability.reasons) {
                EXPECT_FALSE(reason.contains("DamageSource")) << name << " " << reason.toStdString();
            }
        }
    }
}

namespace
{
class DamageSourceDiesTest : public DamageSourceFlowTest
{
protected:
    /// Sends @p card from the battlefield to its owner's graveyard (offers the Dies triggers).
    void kill(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
};
} // namespace

TEST_F(DamageSourceDiesTest, SupportCheckAcceptsTheDeadCreatureOnlyForADiesTrigger)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto link = [&](const char *text, rules::TriggerSpec::Event event) {
        return checkAbilityLink(ScriptAbility::parse(text), false, nullptr, rules::triggerScopeFor(event));
    };
    const char *text = "DB$ DealDamage | ValidTgts$ Player | NumDmg$ 2 | DamageSource$ TriggeredCardLKICopy";
    EXPECT_EQ(link(text, rules::TriggerSpec::Event::Dies), QStringList{});
    EXPECT_TRUE(link(text, rules::TriggerSpec::Event::SpellCast).contains("param:DealDamage.DamageSource"));
    // The plain TriggeredCard of a death is the new graveyard object, not the creature that dealt damage.
    EXPECT_TRUE(link("DB$ DealDamage | ValidTgts$ Player | NumDmg$ 2 | DamageSource$ TriggeredCard",
                     rules::TriggerSpec::Event::Dies)
                    .contains("param:DealDamage.DamageSource"));
}

TEST_F(DamageSourceDiesTest, DeadCreatureDealsItsPowerAndUndoRestores)
{
    startGame();
    put(players[0], "Test Avenger", ZoneNames::TABLE);
    Server_Card *wolf = put(players[0], "Test Wolf", ZoneNames::TABLE);
    const int before = life(players[1]);
    kill(players[0], wolf);
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), before - 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(DamageSourceDiesTest, DeadLifelinkCreatureDealsItsDamageAndGainsLife)
{
    startGame();
    put(players[0], "Test Avenger", ZoneNames::TABLE);
    Server_Card *leech = put(players[0], "Test Leech", ZoneNames::TABLE);
    const int before = life(players[1]);
    const int mine = life(players[0]);
    kill(players[0], leech);
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), before - 2);
    EXPECT_EQ(life(players[0]), mine + 2) << "the dead 2/2 had Lifelink as it last was";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
    EXPECT_EQ(life(players[0]), mine);
}

TEST_F(DamageSourceDiesTest, RealStalkingVengeanceVivienAndThorinNoLongerReportDamageSource)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *file : {"s/stalking_vengeance.txt", "v/viviens_invocation.txt", "t/thorin_mountain_king.txt"}) {
        const QString text = realScript(file);
        ASSERT_FALSE(text.isEmpty());
        server.library.addScript(file, text);
        const auto lookup = server.library.find(text.section('\n', 0, 0).mid(5).trimmed());
        ASSERT_TRUE(lookup) << file;
        for (const auto &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            for (const QString &reason : ability.reasons) {
                EXPECT_FALSE(reason.contains("DamageSource")) << file << " " << reason.toStdString();
            }
        }
    }
}
