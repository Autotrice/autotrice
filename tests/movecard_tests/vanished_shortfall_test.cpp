/** @file vanished_shortfall_test.cpp
 *  @brief CR 608.2b: a targeted link (one, or several in one spell) whose TargetMin is not met because targets
 *  left while the spell waited.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
#include <tuple>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"pair_tapper",
     "Name:Pair Tapper\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
     "A:AB$ Tap | Cost$ T | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | TgtPrompt$ Select two creatures\n"},
    // Two links: exactly three creatures, then up to two artifacts. A relic arrow can only ever fit the second link.
    {"trio_tapper", "Name:Trio Tapper\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
                    "A:AB$ Tap | Cost$ T | ValidTgts$ Creature | TargetMin$ 3 | TargetMax$ 3 | SubAbility$ DBTapRelic\n"
                    "SVar:DBTapRelic:DB$ Tap | ValidTgts$ Artifact | TargetMin$ 0 | TargetMax$ 2\n"},
    // An optional link first (taps up to two creatures), then a mandatory one (untaps exactly two). One creature
    // fits both links; the mandatory link must have it.
    {"opt_first_tapper",
     "Name:Opt First Tapper\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
     "A:AB$ Tap | Cost$ T | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2 | SubAbility$ DBUntapTwo\n"
     "SVar:DBUntapTwo:DB$ Untap | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2\n"},
    // Artifacts first (one or two), then exactly two creatures: the last link is the mandatory one with the larger
    // minimum, so nothing in the per-link accounting before it can see its shortfall.
    {"rev_tapper", "Name:Rev Tapper\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
                   "A:AB$ Tap | Cost$ T | ValidTgts$ Artifact | TargetMin$ 1 | TargetMax$ 2 | SubAbility$ DBTapTwo\n"
                   "SVar:DBTapTwo:DB$ Tap | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2\n"},
    // The same two links with exact counts: the fallback split can only give the artifact link a creature arrow.
    {"rev_tapper_exact",
     "Name:Rev Tapper Exact\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
     "A:AB$ Tap | Cost$ T | ValidTgts$ Artifact | TargetMin$ 1 | TargetMax$ 1 | SubAbility$ DBTapTwo\n"
     "SVar:DBTapTwo:DB$ Tap | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2\n"},
    // Welder shape: exactly one creature, then one or two artifacts. A vanished artifact can excuse only the artifact
    // link; the creature link's minimum is its own.
    {"link_pair_tapper",
     "Name:Link Pair Tapper\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
     "A:AB$ Tap | Cost$ T | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 1 | SubAbility$ DBTapRelics\n"
     "SVar:DBTapRelics:DB$ Tap | ValidTgts$ Artifact | TargetMin$ 1 | TargetMax$ 2\n"},
    // Welder shape: one artifact, then one artifact controlled by the first target's controller.
    {"same_side_tapper",
     "Name:Same Side Tapper\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
     "A:AB$ Tap | Cost$ T | ValidTgts$ Artifact | TargetMin$ 1 | TargetMax$ 1 | SubAbility$ DBTapSide\n"
     "SVar:DBTapSide:DB$ Tap | ValidTgts$ Artifact | TargetsWithDefinedController$ ParentTargetedController\n"},
    // Links that accept the same objects and do different things: the counters on a creature name the link that had it.
    {"triple_boon", "Name:Triple Boon\nManaCost:3 G\nTypes:Sorcery\n"
                    "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBTwo\n"
                    "SVar:DBTwo:DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2 | "
                    "SubAbility$ DBFour\n"
                    "SVar:DBFour:DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 4\n"},
    {"triple_adept",
     "Name:Triple Adept\nManaCost:3 G\nTypes:Artifact\n"
     "A:AB$ PutCounter | Cost$ T | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBTwo\n"
     "SVar:DBTwo:DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2 | SubAbility$ DBFour\n"
     "SVar:DBFour:DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 4\n"},
    {"twin_herald", "Name:Twin Herald\nManaCost:2 G\nTypes:Creature Herald\nPT:2/2\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                    "Execute$ TrigOne | TriggerDescription$ When CARDNAME enters, two counters.\n"
                    "SVar:TrigOne:DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | "
                    "SubAbility$ DBTwo\n"
                    "SVar:DBTwo:DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"split_bolt", "Name:Split Bolt\nManaCost:R\nTypes:Sorcery\n"
                   "A:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1 | SubAbility$ DBThree\n"
                   "SVar:DBThree:DB$ DealDamage | ValidTgts$ Player | NumDmg$ 3\n"},
    // Burning Sun's Avatar: a trigger with one required target and one "up to one", of different kinds.
    {"sun_avatar", "Name:Sun Avatar\nManaCost:3 R\nTypes:Creature Avatar\nPT:6/6\n"
                   "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                   "Execute$ TrigHit | TriggerDescription$ When CARDNAME enters, damage and a counter.\n"
                   "SVar:TrigHit:DB$ DealDamage | ValidTgts$ Opponent,Planeswalker | NumDmg$ 3 | SubAbility$ DBMore\n"
                   "SVar:DBMore:DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | "
                   "TargetMin$ 0 | TargetMax$ 1\n"},
    // Decimate: one target of each of four kinds, destroyed together.
    {"four_ruin", "Name:Four Ruin\nManaCost:2 R G\nTypes:Sorcery\n"
                  "A:SP$ TargetOnly | ValidTgts$ Artifact | SubAbility$ DBCreature\n"
                  "SVar:DBCreature:DB$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBEnch\n"
                  "SVar:DBEnch:DB$ TargetOnly | ValidTgts$ Enchantment | SubAbility$ DBLand\n"
                  "SVar:DBLand:DB$ TargetOnly | ValidTgts$ Land | SubAbility$ DBDestroy\n"
                  "SVar:DBDestroy:DB$ Destroy | Defined$ Targeted\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"shrine", "Name:Test Shrine\nManaCost:1 W\nTypes:Enchantment\n"},
    {"field", "Name:Test Field\nTypes:Land\n"},
    {"veil", "Name:Test Veil\nManaCost:1 G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Hexproof\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Pair Tapper", "main");
        deck.addCard("Trio Tapper", "main");
        deck.addCard("Opt First Tapper", "main");
        deck.addCard("Rev Tapper", "main");
        deck.addCard("Rev Tapper Exact", "main");
        deck.addCard("Link Pair Tapper", "main");
        deck.addCard("Same Side Tapper", "main");
        deck.addCard("Triple Boon", "main");
        deck.addCard("Triple Adept", "main");
        deck.addCard("Twin Herald", "main");
        deck.addCard("Split Bolt", "main");
        deck.addCard("Test Veil", "main");
        deck.addCard("Sun Avatar", "main");
        deck.addCard("Four Ruin", "main");
        deck.addCard("Test Golem", "main");
        deck.addCard("Test Shrine", "main");
        deck.addCard("Test Field", "main");
        deck.addCard("Test Relic", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class VanishedShortfallTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *card)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(card->getZone()->getName().toStdString());
        cmd.set_target_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Activates the Tapper's ability with one arrow per target; returns the stack token.
    Server_Card *activate(Server_Card *source, const QList<Server_Card *> &targets)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        Server_Card *token = stack.isEmpty() ? nullptr : stack.last();
        if (token) {
            for (const Server_Card *target : targets) {
                EXPECT_EQ(arrow(players[0], token, target), Response::RespOk);
            }
        }
        return token;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int plusCounters(const Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("P1P1")), 0);
    }

    /// Moves @p card from its own controller's battlefield. Card ids are per player: moving it by id from another
    /// player's battlefield would take whichever card has that id there.
    static void toGraveyard(Server_Card *card)
    {
        auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(holder->moveCard(ges, zone(holder, ZoneNames::TABLE), {&move}, zone(holder, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    /// The first player plays @p name from their hand; returns the enters trigger it put on the stack.
    Server_Card *triggerOfEntering(const QString &name)
    {
        Server_Card *entering = put(players[0], name, ZoneNames::HAND);
        if (!entering) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(entering->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(players[0], ZoneNames::STACK)->getCards().value(0);
    }

    static void gainsHexproof(Server_Card *card)
    {
        auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        Server_Card *veil = put(holder, "Test Veil", ZoneNames::STACK);
        ASSERT_NE(veil, nullptr);
        ASSERT_EQ(arrow(holder, veil, card), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(holder, veil, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }

    /// The reason of the RESOLVE_REFUSED notice the command raised, empty when it raised none.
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

    static bool contains(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(const_cast<Server_Card *>(card));
    }
};

TEST_F(VanishedShortfallTest, OneOfTwoTargetsGoneResolvesAndDoesWhatItCan)
{
    startGame();
    Server_Card *source = put(players[0], "Pair Tapper");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    ASSERT_TRUE(source && a && b);
    Server_Card *token = activate(source, {a, b});
    ASSERT_NE(token, nullptr);
    toGraveyard(b);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_TRUE(a->getTapped()); // the target that is left is still tapped; the gone one does nothing
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(a->getTapped());
}

TEST_F(VanishedShortfallTest, AllTargetsGoneFizzlesWithoutRefusing)
{
    startGame();
    Server_Card *source = put(players[0], "Pair Tapper");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    ASSERT_TRUE(source && a && b);
    Server_Card *token = activate(source, {a, b});
    ASSERT_NE(token, nullptr);
    toGraveyard(a);
    toGraveyard(b);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_FALSE(contains(players[0], ZoneNames::TABLE, a)); // nothing was touched: both are still in the graveyard
    EXPECT_TRUE(contains(players[0], ZoneNames::GRAVE, a));
    EXPECT_TRUE(contains(players[0], ZoneNames::GRAVE, b));
}

TEST_F(VanishedShortfallTest, AMissingArrowThatNeverVanishedStaysRefused)
{
    startGame();
    Server_Card *source = put(players[0], "Pair Tapper");
    Server_Card *a = put(players[0], "Test Bear");
    ASSERT_TRUE(source && a);
    Server_Card *token = activate(source, {a});
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_FALSE(a->getTapped());
    EXPECT_TRUE(contains(players[0], ZoneNames::STACK, token)); // a refusal leaves the spell on the stack
}

// Two links, the only arrow left fits only the second: the first link (3 creatures, all gone) must not take it.
TEST_F(VanishedShortfallTest, MultiLinkShortfallNeverGivesALinkAnArrowThatOnlyFitsAnother)
{
    startGame();
    Server_Card *source = put(players[0], "Trio Tapper");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *c = put(players[0], "Test Bear");
    Server_Card *relic = put(players[0], "Test Relic");
    ASSERT_TRUE(source && a && b && c && relic);
    Server_Card *token = activate(source, {a, b, c, relic});
    ASSERT_NE(token, nullptr);
    toGraveyard(a);
    toGraveyard(b);
    toGraveyard(c);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_TRUE(relic->getTapped()); // the artifact link got its own arrow; the creature link did nothing
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(relic->getTapped());
}

// The same spell with one creature left: each link keeps the arrow that fits it.
TEST_F(VanishedShortfallTest, MultiLinkShortfallKeepsEachArrowOnItsOwnLink)
{
    startGame();
    Server_Card *source = put(players[0], "Trio Tapper");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *c = put(players[0], "Test Bear");
    Server_Card *relic = put(players[0], "Test Relic");
    ASSERT_TRUE(source && a && b && c && relic);
    Server_Card *token = activate(source, {a, b, c, relic});
    ASSERT_NE(token, nullptr);
    toGraveyard(b);
    toGraveyard(c);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_TRUE(a->getTapped());
    EXPECT_TRUE(relic->getTapped());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(a->getTapped());
    EXPECT_FALSE(relic->getTapped());
}

// An optional link ahead of a mandatory one must not keep the only arrow left: the mandatory link (min 2, one target
// gone) is owed it, and the optional link does nothing.
TEST_F(VanishedShortfallTest, OptionalLinkFirstYieldsTheLastArrowToTheMandatoryLink)
{
    startGame();
    Server_Card *source = put(players[0], "Opt First Tapper");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    ASSERT_TRUE(source && a && b);
    a->setTapped(true);
    Server_Card *token = activate(source, {a, b});
    ASSERT_NE(token, nullptr);
    toGraveyard(b);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_FALSE(a->getTapped()); // the untap link (mandatory) took it; the optional tap link took nothing
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(a->getTapped());
}

// Pins the `hi` cap. The creature link needs 3; one creature plus the relic arrow remain, and only one target left
// (the third creature arrow was never drawn). The relic arrow fits only the artifact link, so the creature link has
// one arrow for a minimum of 3: two short with one vanished, a missing arrow, so the spell is refused.
TEST_F(VanishedShortfallTest, MultiLinkShortfallBeyondTheVanishedCountStaysRefused)
{
    startGame();
    Server_Card *source = put(players[0], "Trio Tapper");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *relic = put(players[0], "Test Relic");
    ASSERT_TRUE(source && a && b && relic);
    Server_Card *token = activate(source, {a, b, relic});
    ASSERT_NE(token, nullptr);
    toGraveyard(b);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_FALSE(a->getTapped());
    EXPECT_FALSE(relic->getTapped());
    EXPECT_TRUE(contains(players[0], ZoneNames::STACK, token));
}

// Pins the final unmet check. Rev Tapper has three arrows (two relics, one creature); the creature leaves, so one
// target vanished against a summed minimum of 3. The artifact link takes both relics (its maximum), leaving the last
// link, which needs two creatures, with none: two targets unmet with only one vanished, a missing arrow, so refused.
// No earlier check sees it: the last link takes what is left with no minimum check of its own.
TEST_F(VanishedShortfallTest, LastLinkLeftShortOfItsMinimumBeyondTheVanishedCountStaysRefused)
{
    startGame();
    Server_Card *source = put(players[0], "Rev Tapper");
    Server_Card *r1 = put(players[0], "Test Relic");
    Server_Card *r2 = put(players[0], "Test Relic");
    Server_Card *c = put(players[0], "Test Bear");
    ASSERT_TRUE(source && r1 && r2 && c);
    Server_Card *token = activate(source, {r1, r2, c});
    ASSERT_NE(token, nullptr);
    toGraveyard(c);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QStringLiteral("this spell needs 3 targets across its effects, but has 2 usable arrows; "
                                             "draw or remove arrows"));
    EXPECT_FALSE(r1->getTapped());
    EXPECT_FALSE(r2->getTapped());
    EXPECT_TRUE(contains(players[0], ZoneNames::STACK, token));
}

// A target that vanished excuses only the link it fit. The creature link (exactly one) has no arrow; the only
// target that left was an artifact, which the creature link could never have taken, so its minimum is a missing
// arrow and the spell is refused rather than resolving with no creature targeted (CR 601.2c, 608.2b).
TEST_F(VanishedShortfallTest, AVanishedTargetOfOneLinkNeverExcusesAnotherLinksMinimum)
{
    startGame();
    Server_Card *source = put(players[0], "Link Pair Tapper");
    Server_Card *r1 = put(players[0], "Test Relic");
    Server_Card *r2 = put(players[0], "Test Relic");
    ASSERT_TRUE(source && r1 && r2);
    Server_Card *token = activate(source, {r1, r2});
    ASSERT_NE(token, nullptr);
    toGraveyard(r2);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_NE(refusalOf(ges).indexOf(QStringLiteral("usable arrows")), -1);
    EXPECT_FALSE(r1->getTapped());
    EXPECT_TRUE(contains(players[0], ZoneNames::STACK, token));
}

// Guard for the same rule: a link's own vanished target still excuses its own shortfall. Rev Tapper takes one or two
// artifacts, then exactly two creatures; one creature left, so the creature link is one short with a creature gone.
TEST_F(VanishedShortfallTest, AVanishedTargetExcusesItsOwnLinksShortfallInAMultiLinkSpell)
{
    startGame();
    Server_Card *source = put(players[0], "Rev Tapper");
    Server_Card *relic = put(players[0], "Test Relic");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    ASSERT_TRUE(source && relic && a && b);
    Server_Card *token = activate(source, {relic, a, b});
    ASSERT_NE(token, nullptr);
    toGraveyard(b);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_TRUE(relic->getTapped());
    EXPECT_TRUE(a->getTapped());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(relic->getTapped());
    EXPECT_FALSE(a->getTapped());
}

// A vanished target excuses a constrained link only if the link could have taken it: the second target must be
// controlled by the first target's controller (TargetsWithDefinedController). The opponent's relic that left could
// never have been that target, so its absence is a missing arrow and the spell is refused (CR 601.2c, 608.2b).
TEST_F(VanishedShortfallTest, AVanishedTargetOfTheWrongControllerNeverExcusesAControllerConstrainedLink)
{
    startGame();
    Server_Card *source = put(players[0], "Same Side Tapper");
    Server_Card *mine = put(players[0], "Test Relic");
    Server_Card *theirs = put(players[1], "Test Relic");
    ASSERT_TRUE(source && mine && theirs);
    Server_Card *token = activate(source, {mine, theirs});
    ASSERT_NE(token, nullptr);
    toGraveyard(theirs);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_NE(refusalOf(ges).indexOf(QStringLiteral("usable arrows")), -1);
    EXPECT_FALSE(mine->getTapped());
    EXPECT_TRUE(contains(players[0], ZoneNames::STACK, token));
}

// Guard: the target of the named controller that left does excuse the constrained link.
TEST_F(VanishedShortfallTest, AVanishedTargetOfTheNamedControllerExcusesAControllerConstrainedLink)
{
    startGame();
    Server_Card *source = put(players[0], "Same Side Tapper");
    Server_Card *mine = put(players[0], "Test Relic");
    Server_Card *also = put(players[0], "Test Relic");
    ASSERT_TRUE(source && mine && also);
    Server_Card *token = activate(source, {mine, also});
    ASSERT_NE(token, nullptr);
    toGraveyard(also);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_TRUE(mine->getTapped());
}

// No target vanished: Rev Tapper's exact split falls back to giving the artifact link a creature arrow, which
// dropIllegal drops. The mandatory artifact link's minimum is then unmet, so the spell must be refused rather than
// resolving with the creature link alone (CR 601.2c).
TEST_F(VanishedShortfallTest, MandatoryLinkShortAfterDropIllegalStaysRefused)
{
    startGame();
    Server_Card *source = put(players[0], "Rev Tapper Exact");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *c = put(players[0], "Test Bear");
    ASSERT_TRUE(source && a && b && c);
    Server_Card *token = activate(source, {a, b, c});
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_FALSE(a->getTapped());
    EXPECT_FALSE(b->getTapped());
    EXPECT_FALSE(c->getTapped());
    EXPECT_TRUE(contains(players[0], ZoneNames::STACK, token));
}

// The same shape with a variable artifact count: the PickMode prompt for the artifact link cannot offer any arrow
// that fits it, so the link is acknowledged as short and the spell is refused instead of asking or resolving.
TEST_F(VanishedShortfallTest, RevTapperThreeCreatureArrowsStaysRefused)
{
    startGame();
    Server_Card *source = put(players[0], "Rev Tapper");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *c = put(players[0], "Test Bear");
    ASSERT_TRUE(source && a && b && c);
    Server_Card *token = activate(source, {a, b, c});
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(a->getTapped());
    EXPECT_FALSE(b->getTapped());
    EXPECT_FALSE(c->getTapped());
    EXPECT_TRUE(contains(players[0], ZoneNames::STACK, token));
}

// Guard: with a legal artifact target for link 1 and two creatures for link 2, the exact split resolves and taps
// every chosen target.
TEST_F(VanishedShortfallTest, MandatoryLinkWithLegalTargetsResolves)
{
    startGame();
    Server_Card *source = put(players[0], "Rev Tapper Exact");
    Server_Card *relic = put(players[0], "Test Relic");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    ASSERT_TRUE(source && relic && a && b);
    Server_Card *token = activate(source, {relic, a, b});
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_TRUE(relic->getTapped());
    EXPECT_TRUE(a->getTapped());
    EXPECT_TRUE(b->getTapped());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(relic->getTapped());
    EXPECT_FALSE(a->getTapped());
    EXPECT_FALSE(b->getTapped());
}

// The PickMode prompt for the variable-count artifact link offers only the arrow that can legally be assigned to it,
// not the two creature arrows meant for the second link; answering it resolves the spell.
TEST_F(VanishedShortfallTest, PickModePromptOffersOnlyArrowsThatFitTheLink)
{
    startGame();
    Server_Card *source = put(players[0], "Rev Tapper");
    Server_Card *relic = put(players[0], "Test Relic");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    ASSERT_TRUE(source && relic && a && b);
    Server_Card *token = activate(source, {relic, a, b});
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk); // opens the pick prompt
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.kind, PromptSpec::PickMode);
    ASSERT_EQ(pending->spec.options.size(), 1);
    EXPECT_EQ(pending->spec.options.first().label, QStringLiteral("Test Relic"));
    Command_PromptResponse reply;
    reply.set_prompt_id(pending->promptId);
    reply.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage answerGes;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, answerGes), Response::RespOk);
    EXPECT_TRUE(relic->getTapped());
    EXPECT_TRUE(a->getTapped());
    EXPECT_TRUE(b->getTapped());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(relic->getTapped());
    EXPECT_FALSE(a->getTapped());
    EXPECT_FALSE(b->getTapped());
}

// #4692, CR 608.2b: whichever target is lost, and however, each of the others gets the effect it was chosen for.
class LostTargetLinkTest : public VanishedShortfallTest,
                           public ::testing::WithParamInterface<std::tuple<int, bool, bool>>
{
};

TEST_P(LostTargetLinkTest, TheOtherLinksKeepTheirTargets)
{
    const auto [lost, leaves, ability] = GetParam();
    startGame();
    QList<Server_Card *> bears;
    for (int i = 0; i < 3; ++i) {
        bears.append(put(players[1], "Test Bear"));
        ASSERT_NE(bears.last(), nullptr);
    }
    Server_Card *object = nullptr;
    if (ability) {
        object = activate(put(players[0], "Triple Adept"), bears);
    } else {
        object = put(players[0], "Triple Boon", ZoneNames::STACK);
        for (const Server_Card *bear : bears) {
            ASSERT_EQ(arrow(players[0], object, bear), Response::RespOk);
        }
    }
    ASSERT_NE(object, nullptr);
    if (leaves) {
        toGraveyard(bears[lost]);
    } else {
        gainsHexproof(bears[lost]);
    }
    // Resolve, undo, resolve again: the undo gives the lost target back to the object with its place.
    for (int round = 0; round < 2; ++round) {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], object, ges), Response::RespOk) << refusalOf(ges).toStdString();
        for (int i = 0; i < 3; ++i) {
            EXPECT_EQ(plusCounters(bears[i]), i == lost ? 0 : 1 << i) << "target " << i << ", round " << round;
        }
        GameEventStorage undo;
        ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
        for (int i = 0; i < 3; ++i) {
            EXPECT_EQ(plusCounters(bears[i]), 0) << "target " << i << ", round " << round;
        }
        object = zone(players[0], ZoneNames::STACK)->getCards().value(0);
        ASSERT_NE(object, nullptr);
    }
}

INSTANTIATE_TEST_SUITE_P(EveryLink,
                         LostTargetLinkTest,
                         ::testing::Combine(::testing::Range(0, 3), ::testing::Bool(), ::testing::Bool()));

TEST_F(VanishedShortfallTest, TwoLostTargetsLeaveTheThirdItsOwnEffect)
{
    startGame();
    Server_Card *a = put(players[1], "Test Bear");
    Server_Card *b = put(players[1], "Test Bear");
    Server_Card *c = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Triple Boon", ZoneNames::STACK);
    for (const Server_Card *each : {a, b, c}) {
        ASSERT_EQ(arrow(players[0], spell, each), Response::RespOk);
    }
    toGraveyard(a); // one left, one illegal
    gainsHexproof(b);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(plusCounters(b), 0);
    EXPECT_EQ(plusCounters(c), 4);
}

// A trigger's arrows are not judged as they are drawn: what the target was says which links it fits.
TEST_F(VanishedShortfallTest, ATriggersLostFirstTargetLeavesTheSecondItsOwnEffect)
{
    for (const bool leaves : {true, false}) {
        delete game;
        game = nullptr;
        startGame();
        Server_Card *a = put(players[1], "Test Bear");
        Server_Card *b = put(players[1], "Test Bear");
        ASSERT_TRUE(a && b);
        Server_Card *trigger = triggerOfEntering("Twin Herald");
        ASSERT_NE(trigger, nullptr);
        ASSERT_EQ(arrow(players[0], trigger, a), Response::RespOk);
        ASSERT_EQ(arrow(players[0], trigger, b), Response::RespOk);
        if (leaves) {
            toGraveyard(a);
        } else {
            gainsHexproof(a);
        }
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(plusCounters(a), 0);
        EXPECT_EQ(plusCounters(b), 2);
    }
}

TEST_F(VanishedShortfallTest, APlayerWhoLeavesTheGameLeavesTheOtherPlayerTheirOwnDamage)
{
    startGame();
    Server_Card *spell = put(players[0], "Split Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameCommand leave;
    leave.MutableExtension(Command_Concede::ext);
    ResponseContainer rc(0);
    GameEventStorage leaveGes;
    ASSERT_EQ(players[1]->processGameCommand(leave, rc, leaveGes), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[2]), 37);
}

// A new arrow drawn for a target that left takes that target's place, not the last one.
TEST_F(VanishedShortfallTest, ARedrawnTargetTakesTheLostOnesPlace)
{
    startGame();
    Server_Card *a = put(players[1], "Test Bear");
    Server_Card *b = put(players[1], "Test Bear");
    Server_Card *c = put(players[1], "Test Bear");
    Server_Card *d = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Triple Boon", ZoneNames::STACK);
    for (const Server_Card *each : {a, b, c}) {
        ASSERT_EQ(arrow(players[0], spell, each), Response::RespOk);
    }
    toGraveyard(a);
    ASSERT_EQ(arrow(players[0], spell, d), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(plusCounters(d), 1);
    EXPECT_EQ(plusCounters(b), 2);
    EXPECT_EQ(plusCounters(c), 4);
}

// Two targets lost and two drawn for them: they take the lost ones' places in the order drawn.
TEST_F(VanishedShortfallTest, TwoRedrawnTargetsTakeTheLostOnesPlacesInOrder)
{
    startGame();
    Server_Card *a = put(players[1], "Test Bear");
    Server_Card *b = put(players[1], "Test Bear");
    Server_Card *c = put(players[1], "Test Bear");
    Server_Card *d = put(players[1], "Test Bear");
    Server_Card *e = put(players[1], "Test Bear");
    ASSERT_TRUE(a && b && c && d && e);
    Server_Card *spell = put(players[0], "Triple Boon", ZoneNames::STACK);
    for (const Server_Card *each : {a, b, c}) {
        ASSERT_EQ(arrow(players[0], spell, each), Response::RespOk);
    }
    toGraveyard(a);
    toGraveyard(b);
    ASSERT_EQ(arrow(players[0], spell, d), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, e), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(plusCounters(d), 1);
    EXPECT_EQ(plusCounters(e), 2);
    EXPECT_EQ(plusCounters(c), 4);
}

// Two targets lost and one drawn: nothing says whose place it takes, so the spell waits.
TEST_F(VanishedShortfallTest, OneRedrawnTargetForTwoLostOnesIsNotGuessed)
{
    startGame();
    Server_Card *a = put(players[1], "Test Bear");
    Server_Card *b = put(players[1], "Test Bear");
    Server_Card *c = put(players[1], "Test Bear");
    Server_Card *d = put(players[1], "Test Bear");
    ASSERT_TRUE(a && b && c && d);
    Server_Card *spell = put(players[0], "Triple Boon", ZoneNames::STACK);
    for (const Server_Card *each : {a, b, c}) {
        ASSERT_EQ(arrow(players[0], spell, each), Response::RespOk);
    }
    toGraveyard(a);
    toGraveyard(b);
    ASSERT_EQ(arrow(players[0], spell, d), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(refusalOf(ges).indexOf(QStringLiteral("which lost target")), -1) << refusalOf(ges).toStdString();
    EXPECT_EQ(plusCounters(c), 0);
    EXPECT_EQ(plusCounters(d), 0);
    EXPECT_TRUE(contains(players[0], ZoneNames::STACK, spell));
}

// Burning Sun's Avatar with both targets still legal: the required one can't be left out.
TEST_F(VanishedShortfallTest, ATriggersRequiredTargetStaysRequiredWhenNothingIsLost)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *trigger = triggerOfEntering("Sun Avatar");
    ASSERT_TRUE(bear && trigger);
    ASSERT_EQ(arrow(players[0], trigger, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.min, 1);
    EXPECT_EQ(pending->spec.max, 1);
    EXPECT_EQ(pending->spec.options.size(), 1);
    EXPECT_FALSE(pending->spec.text.contains(QStringLiteral("leave out"))) << pending->spec.text.toStdString();
    Command_PromptResponse reply;
    reply.set_prompt_id(pending->promptId);
    reply.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage answerGes;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, answerGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(plusCounters(bear), 1);
}

// The same trigger after its optional target was lost: the required one still gets its effect, with nothing to ask.
TEST_F(VanishedShortfallTest, ATriggersLostOptionalTargetLeavesTheRequiredOne)
{
    for (const bool leaves : {true, false}) {
        delete game;
        game = nullptr;
        startGame();
        Server_Card *bear = put(players[1], "Test Bear");
        Server_Card *trigger = triggerOfEntering("Sun Avatar");
        ASSERT_TRUE(bear && trigger);
        ASSERT_EQ(arrow(players[0], trigger, players[1]), Response::RespOk);
        ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
        if (leaves) {
            toGraveyard(bear);
        } else {
            gainsHexproof(bear);
        }
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(life(players[1]), 37);
        EXPECT_EQ(plusCounters(bear), 0);
    }
}

// Decimate loses its artifact and its creature; an artifact creature and a plain creature are drawn for them. Only one
// way fits, whichever is drawn first.
TEST_F(VanishedShortfallTest, RedrawnTargetsOfDifferentKindsTakeThePlacesTheyFit)
{
    for (const bool golemFirst : {true, false}) {
        delete game;
        game = nullptr;
        startGame();
        Server_Card *relic = put(players[1], "Test Relic");
        Server_Card *bear = put(players[1], "Test Bear");
        Server_Card *shrine = put(players[1], "Test Shrine");
        Server_Card *field = put(players[1], "Test Field");
        Server_Card *golem = put(players[1], "Test Golem");
        Server_Card *other = put(players[1], "Test Bear");
        Server_Card *spell = put(players[0], "Four Ruin", ZoneNames::STACK);
        ASSERT_TRUE(relic && bear && shrine && field && golem && other && spell);
        for (const Server_Card *each : {relic, bear, shrine, field}) {
            ASSERT_EQ(arrow(players[0], spell, each), Response::RespOk);
        }
        toGraveyard(relic);
        toGraveyard(bear);
        ASSERT_EQ(arrow(players[0], spell, golemFirst ? golem : other), Response::RespOk);
        ASSERT_EQ(arrow(players[0], spell, golemFirst ? other : golem), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        for (Server_Card *each : {shrine, field, golem, other}) {
            EXPECT_TRUE(contains(players[1], ZoneNames::GRAVE, each)) << each->getName().toStdString();
        }
    }
}

// One object chosen for two links can't be drawn (a second arrow to it is refused), so the server never guesses: with
// one arrow too few the spell waits, and losing that target doesn't hand its links to anyone else.
TEST_F(VanishedShortfallTest, OneTargetChosenForTwoLinksStaysManual)
{
    startGame();
    Server_Card *spell = put(players[0], "Split Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    EXPECT_NE(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);

    Server_Card *a = put(players[1], "Test Bear");
    Server_Card *b = put(players[1], "Test Bear");
    Server_Card *boon = put(players[0], "Triple Boon", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], boon, a), Response::RespOk);
    ASSERT_EQ(arrow(players[0], boon, b), Response::RespOk); // b for two links, drawn once
    toGraveyard(b);
    GameEventStorage boonGes;
    EXPECT_NE(resolve(players[0], boon, boonGes), Response::RespOk);
    EXPECT_EQ(plusCounters(a), 0);
}

} // namespace
