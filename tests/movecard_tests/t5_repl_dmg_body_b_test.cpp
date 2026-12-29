/** @file t5_repl_dmg_body_b_test.cpp
 *  @brief t5b-repl-dmg-body-b: a DamageDone run chain still binds `ReplaceCount$DamageAmount` and now also runs
 *         DealDamage (reflect), ImmediateTrigger, ChangeZone and RemoveCounter links, with undo.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    // Damage to you is dealt back to the controller of the damage's source.
    {"reflector", "Name:Test Reflector\nManaCost:1 R\nTypes:Enchantment\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Back | "
                  "PreventionEffect$ True | AlwaysReplace$ True\n"
                  "SVar:Back:DB$ DealDamage | Defined$ ReplacedSourceController | NumDmg$ X\n"
                  "SVar:X:ReplaceCount$DamageAmount\n"},
    // Damage to you takes that many +1/+1 counters off the holder instead.
    {"drainer", "Name:Test Drainer\nManaCost:1 G\nTypes:Creature Dryad\nPT:0/3\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
                "PreventionEffect$ True\n"
                "SVar:Hit:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
                "SVar:X:ReplaceCount$DamageAmount\n"},
    // Damage to you exiles the holder.
    {"warden", "Name:Test Warden\nManaCost:1 W\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
               "PreventionEffect$ True\n"
               "SVar:Hit:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ Self\n"},
    // Damage to you sets off a reflexive trigger that draws a card.
    {"reflex", "Name:Test Reflex\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
               "PreventionEffect$ True\n"
               "SVar:Hit:DB$ ImmediateTrigger | Execute$ TrigDraw | TriggerAmount$ X\n"
               "SVar:X:ReplaceCount$DamageAmount\n"
               "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Reflector", "Test Drainer", "Test Warden", "Test Reflex"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageBodyChainTest : public ::testing::Test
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

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int countersOn(Server_Card *card, const QString &type)
    {
        const int id = card->counterIdForType(type);
        return id < 0 ? 0 : card->getCounter(id);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                (event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED ||
                 event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COMBAT_REFUSED)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

/// Player 0's @p attackers attack player 1 and deal damage; any refusal is in @p ges.
Response::ResponseCode fight(Server_Game *game,
                             Server_Player *attacker,
                             Server_Player *defender,
                             const QList<Server_Card *> &attackers,
                             GameEventStorage &ges)
{
    ResponseContainer rc(0);
    Command_ConfirmCombat confirm;
    game->setActivePhase(5);
    for (Server_Card *card : attackers) {
        Command_DeclareAttacker attack;
        attack.set_card_id(card->getId());
        attack.set_defender_player_id(defender->getPlayerId());
        attack.set_defender_card_id(-1);
        EXPECT_EQ(attacker->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
    }
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    EXPECT_EQ(attacker->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    game->setActivePhase(6);
    confirm.set_step(Command_ConfirmCombat::BLOCKERS);
    EXPECT_EQ(defender->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    Command_DealCombatDamage deal;
    return attacker->cmdDealCombatDamage(deal, rc, ges);
}

int size(Server_Player *p, const char *name)
{
    return int(p->getZones().value(name)->getCards().size());
}

TEST_F(DamageBodyChainTest, DealDamageLinkReflectsTheDamageToTheSourceControllerAndUndoes)
{
    startGame();
    put(players[1], "Test Reflector");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int life0 = lifeOf(players[0]);
    const int life1 = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), life1); // replaced, not dealt
    EXPECT_EQ(lifeOf(players[0]), life0 - 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life0);
    EXPECT_EQ(lifeOf(players[1]), life1);
}

TEST_F(DamageBodyChainTest, RemoveCounterLinkTakesThatManyOffTheHolderAndUndoes)
{
    startGame();
    Server_Card *drainer = put(players[1], "Test Drainer");
    setCounter(players[1], drainer, "P1P1", 3);
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int life1 = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), life1); // replaced, not dealt
    EXPECT_EQ(countersOn(drainer, QStringLiteral("+1/+1")), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countersOn(drainer, QStringLiteral("+1/+1")), 3);
}

TEST_F(DamageBodyChainTest, ChangeZoneLinkMovesTheHolderAndUndoes)
{
    startGame();
    put(players[1], "Test Warden");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int life1 = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), life1); // replaced, not dealt
    EXPECT_EQ(size(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::TABLE), 1);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), 0);
}

TEST_F(DamageBodyChainTest, ImmediateTriggerLinkOffersAReflexiveTriggerAndUndoWithdrawsIt)
{
    startGame();
    put(players[1], "Test Reflex");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int life1 = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), life1); // replaced, not dealt
    Server_Card *offer = nullptr;
    for (Server_Card *c : zone(players[1], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            offer = c;
        }
    }
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(offer->getOfferedTriggerSvar(), QLatin1String("TrigDraw"));
    EXPECT_EQ(offer->getOfferedEvent().amount, 2); // TriggerAmount$ X bound to the replaced damage
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::STACK), 0);
}

// The rules side: a DamageDone line whose body is a run chain is applied and its body is on the allow-list.
namespace
{
rules::ReplacementSpec parseLine(const QString &line, const QString &svars)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nR:") + line + QLatin1Char('\n') + svars;
    const rules::CardScript script = rules::CardScript::parse(text);
    const rules::CardFace &face = script.faces[0];
    return rules::ReplacementSpec::parse(face, face.replacements.first());
}

bool bodySupported(const QString &line, const QString &svars)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nR:") + line + QLatin1Char('\n') + svars;
    const rules::CardScript script = rules::CardScript::parse(text);
    const rules::CardFace &face = script.faces[0];
    return rules::ReplacementSpec::parse(face, face.replacements.first()).bodySupported(face);
}
} // namespace

TEST(DamageBodyChainSpec, DealDamageReflectLinkIsApplied)
{
    const QString line = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                        "ReplaceWith$ Hit | PreventionEffect$ True");
    const QString body = QStringLiteral("SVar:Hit:DB$ DealDamage | Defined$ ReplacedSourceController | NumDmg$ X\n"
                                        "SVar:X:ReplaceCount$DamageAmount");
    const rules::ReplacementSpec spec = parseLine(line, body);
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_TRUE(bodySupported(line, body));
}

TEST(DamageBodyChainSpec, ImmediateTriggerLinkIsApplied)
{
    const QString line = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                        "ReplaceWith$ Hit | PreventionEffect$ True");
    const QString body = QStringLiteral("SVar:Hit:DB$ ImmediateTrigger | Execute$ TrigDraw | TriggerAmount$ X\n"
                                        "SVar:X:ReplaceCount$DamageAmount\n"
                                        "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1");
    const rules::ReplacementSpec spec = parseLine(line, body);
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(bodySupported(line, body));
}

TEST(DamageBodyChainSpec, ChangeZoneLinkIsApplied)
{
    const QString line = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                        "ReplaceWith$ Hit | PreventionEffect$ True");
    const QString body = QStringLiteral("SVar:Hit:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                        "Defined$ Self");
    const rules::ReplacementSpec spec = parseLine(line, body);
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(bodySupported(line, body));
}

TEST(DamageBodyChainSpec, RemoveCounterLinkIsApplied)
{
    const QString line = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                        "ReplaceWith$ Hit | PreventionEffect$ True");
    const QString body = QStringLiteral("SVar:Hit:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | "
                                        "CounterNum$ X\nSVar:X:ReplaceCount$DamageAmount");
    const rules::ReplacementSpec spec = parseLine(line, body);
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(bodySupported(line, body));
}

TEST(DamageBodyChainSpec, ShapesTheServerDoesNotRunStayUnsupported)
{
    const QString line = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                        "ReplaceWith$ Hit | PreventionEffect$ True");
    // Reflected damage only goes to a player the body can name.
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ DealDamage | Defined$ TriggeredTarget | NumDmg$ X\n"
                                             "SVar:X:ReplaceCount$DamageAmount"))
                  .kind,
              rules::ReplacementSpec::Unsupported);
    // Asking which counters to take stays manual.
    EXPECT_EQ(
        parseLine(line, QStringLiteral("SVar:Hit:DB$ RemoveCounter | Defined$ Self | CounterType$ Any | CounterNum$ 1"))
            .kind,
        rules::ReplacementSpec::Unsupported);
    // A body with its own target is not a plain link.
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ ChangeZone | ValidTgts$ Land | Origin$ Graveyard | "
                                             "Destination$ Exile"))
                  .kind,
              rules::ReplacementSpec::Unsupported);
    // A reflexive trigger must say which effect it runs.
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ ImmediateTrigger | TriggerAmount$ X\n"
                                             "SVar:X:ReplaceCount$DamageAmount"))
                  .kind,
              rules::ReplacementSpec::Unsupported);
}

} // namespace
