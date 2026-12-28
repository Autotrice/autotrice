/** @file target_only_test.cpp
 *  @brief Tests for TargetOnly: it chooses targets, the next link acts on them through Defined$ ParentTarget, a chain
 *         of only TargetOnly links resolves as a no-op (Indicate), an illegal target is refused, and the chain undoes
 *         as one. Made-up cards plus the real Indicate script when FORGE_CARDSFOLDER is set.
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// The global `RNG_Abstract *rng` this file assigns below is defined by the grouped movecard test build.
class LowestRng : public RNG_Abstract
{
public:
    bool high = false; ///< true: every roll is the top of its range (a lost coin flip)
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(high ? max : min);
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

/// The real Forge script of @p file ("i/indicate.txt"), or empty when FORGE_CARDSFOLDER is unset.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    QFile f(folder + QStringLiteral("/") + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kScripts[][2] = {
    {"pick", "Name:Test Pick\nManaCost:1 B\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | "
             "SubAbility$ Hit\nSVar:Hit:DB$ Destroy | Defined$ ParentTarget\n"},
    {"yard",
     "Name:Test Yard\nManaCost:1 B\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard "
     "| SubAbility$ Back\nSVar:Back:DB$ ChangeZone | Defined$ ParentTarget | Origin$ Graveyard | Destination$ Hand\n"},
    {"alone", "Name:Test Alone\nManaCost:1 B\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Creature\n"},
    {"chain", "Name:Test Chain\nManaCost:1 B\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ "
              "Next\nSVar:Next:DB$ TargetOnly | ValidTgts$ Artifact\n"},
    {"blocked", "Name:Test Blocked\nManaCost:1 B\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ "
                "Bad\nSVar:Bad:DB$ Destroy | Defined$ ParentTarget | NotARealKey$ True\n"},
    {"indicate_trigger",
     "Name:Test Indicate Trigger\nManaCost:1\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigIndicate\n"
     "SVar:TrigIndicate:DB$ TargetOnly | ValidTgts$ Permanent\n"},
    {"recall", "Name:Test Recall\nManaCost:1 B\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Creature | "
               "RememberObjects$ ThisTargetedCard | SubAbility$ Hit\nSVar:Hit:DB$ Destroy | Defined$ Remembered\n"},
    {"sweep", "Name:Test Sweep\nManaCost:2 R\nTypes:Sorcery\nA:SP$ DamageAll | ValidTgts$ Opponent | NumDmg$ 3 | "
              "ValidCards$ Creature | ValidDescription$ each creature target opponent controls.\n"},
    {"raze", "Name:Test Raze\nManaCost:2 B\nTypes:Sorcery\nA:SP$ DestroyAll | ValidTgts$ Player | ValidCards$ Creature "
             "| ValidDescription$ all creatures target player controls\n"},
    {"flip", "Name:Test Flip\nManaCost:1 R\nTypes:Instant\nA:SP$ FlipCoin | ValidTgts$ Creature | WinSubAbility$ "
             "FlipWin | LoseSubAbility$ FlipLose\nSVar:FlipWin:DB$ Destroy | Defined$ Targeted\nSVar:FlipLose:DB$ "
             "GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"idol", "Name:Test Idol\nManaCost:1 W\nTypes:Enchantment\n"},
    {"field", "Name:Test Field\nTypes:Land\n"},
    // Decimate: four targeting links, then one effect that reads every one of them through `Defined$ Targeted`.
    {"quad", "Name:Test Quad\nManaCost:2 R G\nTypes:Sorcery\n"
             "A:SP$ TargetOnly | ValidTgts$ Artifact | SubAbility$ QCreature\n"
             "SVar:QCreature:DB$ TargetOnly | ValidTgts$ Creature | SubAbility$ QEnchant\n"
             "SVar:QEnchant:DB$ TargetOnly | ValidTgts$ Enchantment | SubAbility$ QLand\n"
             "SVar:QLand:DB$ TargetOnly | ValidTgts$ Land | SubAbility$ QHit\n"
             "SVar:QHit:DB$ Destroy | Defined$ Targeted\n"},
    // An optional second target with no arrow: the first link's target must stay readable.
    {"pair", "Name:Test Pair\nManaCost:1 B\nTypes:Instant\n"
             "A:SP$ TargetOnly | ValidTgts$ Artifact | SubAbility$ POpt\n"
             "SVar:POpt:DB$ TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1 | SubAbility$ PHit\n"
             "SVar:PHit:DB$ Destroy | Defined$ Targeted\n"},
    {"toptomb", "Name:Test Top Tomb\nManaCost:1 B\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ "
                "Creature.TopGraveyardCreature | TgtZone$ Graveyard | SubAbility$ Back\nSVar:Back:DB$ ChangeZone | "
                "Defined$ ParentTarget | Origin$ Graveyard | Destination$ Hand\n"},
    {"lead", "Name:Test Lead\nManaCost:1 B\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Creature.ActivePlayerCtrl | "
             "SubAbility$ Hit\nSVar:Hit:DB$ Destroy | Defined$ ParentTarget\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Pick", "main");
    deck.addCard("Test Alone", "main");
    deck.addCard("Test Chain", "main");
    deck.addCard("Test Blocked", "main");
    deck.addCard("Test Indicate Trigger", "main");
    deck.addCard("Indicate", "main");
    deck.addCard("Test Yard", "main");
    deck.addCard("Test Recall", "main");
    deck.addCard("Test Sweep", "main");
    deck.addCard("Test Raze", "main");
    deck.addCard("Test Flip", "main");
    deck.addCard("Test Top Tomb", "main");
    deck.addCard("Test Lead", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Relic", "main");
        deck.addCard("Test Idol", "main");
        deck.addCard("Test Field", "main");
    }
    deck.addCard("Test Quad", "main");
    deck.addCard("Test Pair", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TargetOnlyTest : public ::testing::Test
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
        const QString indicate = realScript(QStringLiteral("i/indicate.txt"));
        if (!indicate.isEmpty()) {
            server.library.addScript(QStringLiteral("Indicate"), indicate);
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
                return cards[i];
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p name from @p player's library to their hand, then onto the battlefield by a game command so its
    /// enters trigger is offered.
    Server_Card *enterFromHand(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = put(player, name, ZoneNames::HAND);
        EXPECT_NE(inHand, nullptr);
        if (!inHand) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " on the battlefield";
        return nullptr;
    }

    static Server_Card *offeredTriggerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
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

TEST_F(TargetOnlyTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Creature.YouCtrl")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Opponent | IsCurse$ True")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2")),
        QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Creature | TgtZone$ Graveyard")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Artifact | TgtZone$ Battlefield")),
              QStringList{});
    // S1a1: Stack and Exile are read by the shared TgtZone$ reader; other zones stay manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Creature | TgtZone$ Stack")),
              QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Creature | TgtZone$ Hand")).isEmpty());
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Creature | RememberObjects$ Targeted")),
        QStringList{});
    // T8-331: the targeted card's controller and a targeted player are remembered as players (the runtime proof is
    // EffectStaticProhibitBTest.TargetOnlyRemembered*, where an Effect reads them as Player.IsRemembered).
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Creature | RememberObjects$ TargetedController")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Opponent | RememberObjects$ Targeted")),
        QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Player | RememberObjects$ Targeted")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Creature,Opponent | RememberObjects$ Targeted")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ You | RememberObjects$ Targeted"))
                     .isEmpty());
    // A value naming objects the link doesn't hold, and a TargetedController with no target, stay manual.
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Creature | RememberObjects$ TriggeredPlayer")),
              QStringList{QStringLiteral("param:TargetOnly.RememberObjects")});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | Defined$ Self | RememberObjects$ TargetedController")),
        QStringList{QStringLiteral("param:TargetOnly.RememberObjects")});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ TargetOnly | ValidTgts$ Creature | Origin$ Graveyard")).isEmpty());
}

TEST_F(TargetOnlyTest, NextLinkActsOnTheChosenTargetAndUndoIsOneUnit)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pick", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST_F(TargetOnlyTest, IllegalTargetIsRefusedOnResolve)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE); // not the caster's: ValidTgts$ Creature.YouCtrl
    Server_Card *spell = put(players[0], "Test Pick", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, GraveyardTargetIsListedChosenAndActedOn)
{
    startGame();
    Server_Card *table = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::GRAVE); // not owned by the caster
    Server_Card *spell = put(players[0], "Test Yard", ZoneNames::STACK);
    Command_QueryValidTargets query;
    query.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage qges;
    ASSERT_EQ(players[0]->cmdQueryValidTargets(query, rc, qges), Response::RespOk);
    const auto *valid = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
    ASSERT_NE(valid, nullptr);
    ASSERT_EQ(valid->legal_cards_size(), 1); // neither the battlefield card nor the opponent's graveyard card
    EXPECT_EQ(valid->legal_cards(0).card_id(), mine->getId());
    EXPECT_EQ(valid->legal_cards(0).zone(), std::string(ZoneNames::GRAVE));
    (void)table;
    // An opponent's graveyard card fails YouOwn.
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage bad;
    resolve(players[0], spell, bad);
    EXPECT_FALSE(refusalOf(bad).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, GraveyardTargetResolvesAndUndoes)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Yard", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, OnlyTheTopGraveyardCreatureIsATarget)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *top = put(players[0], "Test Bear", ZoneNames::GRAVE); // the most recently moved card is the top
    Server_Card *spell = put(players[0], "Test Top Tomb", ZoneNames::STACK);
    Command_QueryValidTargets query;
    query.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage qges;
    ASSERT_EQ(players[0]->cmdQueryValidTargets(query, rc, qges), Response::RespOk);
    const auto *valid = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
    ASSERT_NE(valid, nullptr);
    ASSERT_EQ(valid->legal_cards_size(), 1); // not the Bear below it
    EXPECT_EQ(valid->legal_cards(0).card_id(), top->getId());
    EXPECT_EQ(valid->legal_cards(0).zone(), std::string(ZoneNames::GRAVE));
    // It resolves and moves the top card to its owner's hand.
    ASSERT_EQ(arrow(players[0], spell, top), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, TopGraveyardCreatureLiesUnderALand)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Field", ZoneNames::GRAVE); // a land on top: the Bear is still the topmost creature
    Server_Card *spell = put(players[0], "Test Top Tomb", ZoneNames::STACK);
    Command_QueryValidTargets query;
    query.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage qges;
    ASSERT_EQ(players[0]->cmdQueryValidTargets(query, rc, qges), Response::RespOk);
    const auto *valid = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
    ASSERT_NE(valid, nullptr);
    ASSERT_EQ(valid->legal_cards_size(), 1);
    EXPECT_EQ(valid->legal_cards(0).card_id(), bear->getId());
}

TEST_F(TargetOnlyTest, ActivePlayerCtrlTargetsOnlyTheTurnPlayersPermanents)
{
    startGame();
    Server_Card *bears[3] = {};
    for (int i = 0; i < 3; ++i) {
        bears[i] = put(players[i], "Test Bear", ZoneNames::TABLE);
    }
    Server_Card *spell = put(players[0], "Test Lead", ZoneNames::STACK);
    Command_QueryValidTargets query;
    query.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage qges;
    ASSERT_EQ(players[0]->cmdQueryValidTargets(query, rc, qges), Response::RespOk);
    const auto *valid = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
    ASSERT_NE(valid, nullptr);
    ASSERT_EQ(valid->legal_cards_size(), 1); // only the active player's Bear
    int active = 0;
    while (active < 3 && players[active]->getPlayerId() != game->getActivePlayer()) {
        ++active;
    }
    ASSERT_LT(active, 3);
    EXPECT_EQ(valid->legal_cards(0).card_id(), bears[active]->getId());
}

TEST_F(TargetOnlyTest, RememberObjectsCarriesTheTargetToTheNextLink)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, BattlefieldCardIsNotAGraveyardTarget)
{
    startGame();
    Server_Card *table = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Yard", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, table), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, LoneTargetOnlyResolvesAsANoOpAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Alone", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Alone"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Alone"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Alone"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, ChainOfOnlyTargetOnlyLinksResolvesAsANoOp)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *relic = put(players[0], "Test Relic", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chain", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, relic), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Chain"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Relic"), 1);
}

// The choice is needed by a later link that is unsupported: the chain is refused with that link's reason, not
// treated as a no-op or refused with an empty "not automated yet ()".
TEST_F(TargetOnlyTest, TargetOnlyBeforeUnsupportedLinkNamesThatLink)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Blocked", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    const QString refusal = refusalOf(ges);
    EXPECT_FALSE(refusal.isEmpty());
    EXPECT_FALSE(refusal.contains(QStringLiteral("not automated yet ()"))) << refusal.toStdString();
    EXPECT_TRUE(refusal.contains(QStringLiteral("NotARealKey"))) << refusal.toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Blocked"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, RealIndicateResolvesWithNoRefusalAndUndoes)
{
    if (realScript(QStringLiteral("i/indicate.txt")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *field = put(players[0], "Test Field", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Indicate", ZoneNames::STACK);
    ASSERT_NE(field, nullptr);
    ASSERT_NE(spell, nullptr);
    const int spellId = spell->getId();
    ASSERT_EQ(arrow(players[0], spell, field), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Indicate"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Field"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Indicate"), 0);
    ASSERT_EQ(count(players[0], ZoneNames::STACK, "Indicate"), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::STACK)->getCards().first()->getId(), spellId);
    ASSERT_EQ(players[0]->getArrows().size(), 1);
    EXPECT_EQ(dynamic_cast<Server_Card *>(players[0]->getArrows().first()->getTargetItem()), field);
}

// Indicate's TargetOnly effect on an offered trigger: no arrow is drawn, the target comes from the prompt, and its
// answer is consumed by the pick so the no-op does not trip hasUnusedAnswers().
TEST_F(TargetOnlyTest, IndicateTriggerAnswersTheTargetPromptAndResolvesAsANoOp)
{
    startGame();
    Server_Card *field = put(players[0], "Test Field", ZoneNames::TABLE);
    ASSERT_NE(field, nullptr);
    ASSERT_NE(enterFromHand(players[0], "Test Indicate Trigger"), nullptr);
    Server_Card *offer = offeredTriggerOn(players[0]);
    ASSERT_NE(offer, nullptr) << "entering offered no trigger";

    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], offer, asked), Response::RespOk) << refusalOf(asked).toStdString();
    EXPECT_TRUE(refusalOf(asked).isEmpty());
    EXPECT_TRUE(players[0]->getArrows().isEmpty()) << "the target is picked from the prompt, not drawn";

    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "no target prompt opened";
    ASSERT_EQ(pending->spec.kind, PromptSpec::PickCards);
    int option = -1;
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].cardId == field->getId()) {
            option = i;
            break;
        }
    }
    ASSERT_GE(option, 0) << "the legal permanent was not offered";
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    answer.add_option(option);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_TRUE(refusalOf(done).isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Field"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Indicate Trigger"), 1);
    EXPECT_EQ(offeredTriggerOn(players[0]), nullptr);
    EXPECT_TRUE(players[0]->getArrows().isEmpty());
}

TEST_F(TargetOnlyTest, SupportCheckForTargetedSweepsAndFlips)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("SP$ DamageAll | ValidTgts$ Opponent | NumDmg$ 3 | ValidCards$ Creature")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ DamageAll | ValidTgts$ Player | NumDmg$ 2 | ValidPlayers$ "
                                                    "Targeted | ValidCards$ Creature.TargetedPlayerCtrl")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ DestroyAll | ValidTgts$ Player | ValidCards$ Land")),
              QStringList{});
    // A card target is read on DestroyAll (#2759), but not with an X nothing defines; on DamageAll it stays manual.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ DestroyAll | ValidTgts$ Creature | ValidCards$ Creature.powerGTX"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ DamageAll | ValidTgts$ Creature | NumDmg$ 1 | ValidCards$ Creature"))
            .isEmpty());
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("SP$ FlipCoin | ValidTgts$ Creature | WinSubAbility$ A | LoseSubAbility$ B")),
              QStringList{});
    // T8-361: a combat relation in the target is read (the arrow check fills the combat state).
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ FlipCoin | ValidTgts$ Creature.blockingEquipped | WinSubAbility$ A"))
            .isEmpty());
}

TEST_F(TargetOnlyTest, DamageAllHurtsOnlyTheTargetedPlayersCreaturesAndUndoes)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[2], "Test Bear", ZoneNames::TABLE);
    (void)mine;
    (void)other;
    Server_Card *spell = put(players[0], "Test Sweep", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
    (void)theirs;
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, DestroyAllTakesOnlyTheTargetedPlayersCreaturesAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Raze", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST_F(TargetOnlyTest, DestroyAllAimedAtACardIsRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Raze", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, WonFlipActsOnTheFlipsTarget)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Flip", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(life(players[0]), 40);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(TargetOnlyTest, LostFlipRunsTheOtherBranchAndLeavesTheTargetAlone)
{
    testRng.high = true;
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Flip", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(life(players[0]), 45);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
}

// Decimate: the last link's `Defined$ Targeted` reads every target the four TargetOnly links chose, and the whole
// chain undoes as one unit.
TEST_F(TargetOnlyTest, ChainedTargetOnlyLinksAllFeedDefinedTargeted)
{
    startGame();
    Server_Card *targets[] = {
        put(players[0], "Test Relic", ZoneNames::TABLE), put(players[0], "Test Bear", ZoneNames::TABLE),
        put(players[0], "Test Idol", ZoneNames::TABLE), put(players[0], "Test Field", ZoneNames::TABLE)};
    Server_Card *spell = put(players[0], "Test Quad", ZoneNames::STACK);
    for (Server_Card *each : targets) {
        ASSERT_NE(each, nullptr);
        ASSERT_EQ(arrow(players[0], spell, each), Response::RespOk);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    for (const char *name : {"Test Relic", "Test Bear", "Test Idol", "Test Field"}) {
        EXPECT_EQ(count(players[0], ZoneNames::GRAVE, name), 1) << name;
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Relic"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Idol"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Field"), 1);
}

// The caster draws the arrows in any order; each one goes to the link that can take it instead of being dropped
// because it landed on the wrong link of a positional split.
TEST_F(TargetOnlyTest, ArrowsAreMatchedToTheLinkThatCanTakeThem)
{
    startGame();
    Server_Card *relic = put(players[0], "Test Relic", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::TABLE);
    Server_Card *field = put(players[0], "Test Field", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Quad", ZoneNames::STACK);
    // Reversed against the link order (artifact, creature, enchantment, land).
    for (Server_Card *each : {field, idol, bear, relic}) {
        ASSERT_NE(each, nullptr);
        ASSERT_EQ(arrow(players[0], spell, each), Response::RespOk);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    for (const char *name : {"Test Relic", "Test Bear", "Test Idol", "Test Field"}) {
        EXPECT_EQ(count(players[0], ZoneNames::GRAVE, name), 1) << name;
    }
}

// A targeted link that ends up with no target (an optional second target, no arrow) must not wipe the targets
// the earlier links chose.
TEST_F(TargetOnlyTest, EmptyOptionalLinkKeepsTheEarlierTargetForDefinedTargeted)
{
    startGame();
    Server_Card *relic = put(players[0], "Test Relic", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pair", ZoneNames::STACK);
    ASSERT_NE(relic, nullptr);
    ASSERT_EQ(arrow(players[0], spell, relic), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Relic"), 1);
}

} // namespace
