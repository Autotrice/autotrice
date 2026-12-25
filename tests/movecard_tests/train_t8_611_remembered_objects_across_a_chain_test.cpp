/** @file train_t8_611_remembered_objects_across_a_chain_test.cpp
 *  @brief t8-611: `ConditionDefined$ Sacrificed` on a spell whose own cost sacrifices a card (Foundry Helix, Hellish
 *         Sideswipe, Lethal Throwdown): checkSupport reads it, and the server casts the real Forge scripts and runs
 *         the gated branch off the card that paid (CR 601.2h, CR 700.9 for "modified"). Also keeps the
 *         `RememberDrawn` shapes the planner can't follow (Explosion of Riches) manual.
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

#include <QList>
#include <QStringList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

// CostPayer::pay has a frame of over 1 MB in an unoptimized MSVC build, more than the default 1 MB stack:
// reserve room for it so this test runs in Debug as well as Release.
#if defined(_MSC_VER)
#pragma comment(linker, "/STACK:8388608")
#endif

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gem", "Name:Test Gem\nManaCost:1\nTypes:Artifact Creature Golem\nPT:1/1\n"},
    {"van", "Name:Test Van\nManaCost:1\nTypes:Artifact Vehicle\nPT:3/3\n"},
    {"foundry_helix",
        "Name:Foundry Helix\n"
        "ManaCost:1 R W\n"
        "Types:Instant\n"
        "A:SP$ DealDamage | Cost$ 1 R W Sac<1/Permanent> | ValidTgts$ Any | NumDmg$ 4 | SubAbility$ DBGainLife | SpellDescription$ CARDNAME deals 4 damage to any target. If the sacrificed permanent was an artifact, you gain 4 life.\n"
        "SVar:DBGainLife:DB$ GainLife | ConditionDefined$ Sacrificed | ConditionPresent$ Artifact | LifeAmount$ 4\n"
        "DeckHints:Type$Artifact\n"
        "DeckHas:Ability$LifeGain\n"
        "Oracle:As an additional cost to cast this spell, sacrifice a permanent.\\nFoundry Helix deals 4 damage to any target. If the sacrificed permanent was an artifact, you gain 4 life.\n"},
    {"hellish_sideswipe",
        "Name:Hellish Sideswipe\n"
        "ManaCost:B\n"
        "Types:Sorcery\n"
        "A:SP$ Destroy | Cost$ B Sac<1/Artifact;Creature/artifact or creature> | ValidTgts$ Creature,Vehicle | TgtPrompt$ Select target creature or Vehicle | SubAbility$ DBDraw | SpellDescription$ Destroy target creature or Vehicle. If the sacrificed permanent was a Vehicle, draw a card.\n"
        "SVar:DBDraw:DB$ Draw | ConditionDefined$ Sacrificed | ConditionPresent$ Vehicle\n"
        "DeckHints:Type$Vehicle\n"
        "Oracle:As an additional cost to cast this spell, sacrifice an artifact or creature.\\nDestroy target creature or Vehicle. If the sacrificed permanent was a Vehicle, draw a card.\n"},
    {"lethal_throwdown",
        "Name:Lethal Throwdown\n"
        "ManaCost:B\n"
        "Types:Sorcery\n"
        "A:SP$ Destroy | Cost$ B Sac<1/Creature/creature or sacrifice a modified creature> | ValidTgts$ Creature,Planeswalker | TgtPrompt$ Select target creature or planeswalker | SubAbility$ DBDraw | SpellDescription$ Destroy target creature or planeswalker.\n"
        "SVar:DBDraw:DB$ Draw | StackDescription$ SpellDescription | ConditionDefined$ Sacrificed | ConditionPresent$ Card.modified | SpellDescription$ If the modified creature was sacrificed, draw a card. (Equipment, Auras you control, and counters are modifications.)\n"
        "DeckHas:Ability$Sacrifice\n"
        "Oracle:As an additional cost to cast this spell, sacrifice a creature or sacrifice a modified creature. (Equipment, Auras you control, and counters are modifications.)\\nDestroy target creature or planeswalker. If the modified creature was sacrificed, draw a card.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Gem", "Test Van", "Foundry Helix", "Hellish Sideswipe", "Lethal Throwdown"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
};

struct Pay
{
    bool preview = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    bool hasPayment = false;
};

class T8611SacrificedGameTest : public ::testing::Test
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
        game->setActivePhase(3); // first main phase, so sorcery-speed casts are allowed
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

    static void setPool(Server_Player *player, const char *name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String(name)) {
                ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no pool counter " << name;
    }

    static void fundPool(Server_Player *player, const Pay &p)
    {
        setPool(player, "w", p.w);
        setPool(player, "u", p.u);
        setPool(player, "b", p.b);
        setPool(player, "r", p.r);
        setPool(player, "g", p.g);
        setPool(player, "x", p.c);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    /// Answers the open alternative-cost prompt with the given card ids.
    Response::ResponseCode answer(Server_Player *player, const QList<int> &cardIds, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (!pending) {
            return Response::RespContextError;
        }
        QStringList keys;
        for (const int id : cardIds) {
            keys << QStringLiteral("c%1").arg(id);
        }
        return player->answerAltCostPay(*pending, keys, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The first game-log notice a command left in @p ges ("type: reason"), for a failure message.
    static QString firstNotice(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!event.HasExtension(Event_GameLogNotice::ext)) {
                continue;
            }
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            return QStringLiteral("%1: %2").arg(int(notice.notice_type())).arg(QString::fromStdString(notice.reason()));
        }
        return {};
    }
};


} // namespace

namespace
{

QStringList reasonsOf(const QString &script)
{
    const rules::CardScript card = rules::CardScript::parse(script);
    const rules::FaceSupport support = rules::checkSupport(card.faces[0]);
    QStringList all;
    for (const rules::AbilitySupport &entry : support.abilities) {
        all.append(entry.reasons);
    }
    return all;
}

QString spell(const QString &cost, const QString &gate)
{
    return QStringLiteral("Name:Test Burn\nTypes:Instant\n"
                          "A:SP$ DealDamage | Cost$ %1 | ValidTgts$ Any | NumDmg$ 4 | SubAbility$ DBGain\n"
                          "SVar:DBGain:DB$ GainLife | %2 | LifeAmount$ 4\n")
        .arg(cost, gate);
}

} // namespace

TEST(T8_611Sacrificed, SpellCostWithAnyPermanentSacrificeIsRead)
{
    const QStringList reasons =
        reasonsOf(spell(QStringLiteral("1 R W Sac<1/Permanent>"),
                        QStringLiteral("ConditionDefined$ Sacrificed | ConditionPresent$ Artifact")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8_611Sacrificed, SpellCostWithAnEitherOrSacrificeIsRead)
{
    const QStringList reasons =
        reasonsOf(spell(QStringLiteral("B Sac<1/Artifact;Creature/artifact or creature>"),
                        QStringLiteral("ConditionDefined$ Sacrificed | ConditionPresent$ Vehicle")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8_611Sacrificed, ModifiedCreatureSacrificeIsRead)
{
    const QStringList reasons =
        reasonsOf(spell(QStringLiteral("B Sac<1/Creature/creature or sacrifice a modified creature>"),
                        QStringLiteral("ConditionDefined$ Sacrificed | ConditionPresent$ Card.modified")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8_611Sacrificed, NoSacrificeCostStillRefuses)
{
    const QStringList reasons = reasonsOf(
        spell(QStringLiteral("1 R"), QStringLiteral("ConditionDefined$ Sacrificed | ConditionPresent$ Artifact")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("defined:Sacrificed")));
}

TEST(T8_611RememberDrawn, OthersDrawAfterTheCastersOwnDrawStaysManual)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "Name:Test Riches\nTypes:Sorcery\n"
        "A:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBDraw | RememberDrawn$ AllReplaced\n"
        "SVar:DBDraw:DB$ Draw | Defined$ Player.Other | OptionalDecider$ True | NumCards$ 1 | RememberDrawn$ "
        "AllReplaced | "
        "SubAbility$ DBImm\n"
        "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigDamage | TriggerAmount$ Remembered$Amount | SubAbility$ "
        "DBCleanup\n"
        "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Player.Opponent | NumDmg$ 5 | TargetsAtRandom$ True\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"));
    // The server plans one reflexive trigger, not one per card drawn (CR 603.2c), and the planner's library reads
    // don't follow a first draw, so a second RememberDrawn draw stays manual.
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Draw.RememberDrawn")));
}

TEST(T8_611RememberDrawn, TwoDrawsFromTheSamePlayerStayManual)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "Name:Test Twice\nTypes:Sorcery\n"
        "A:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBDraw | RememberDrawn$ True\n"
        "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Draw.RememberDrawn")));
}

// ---- Server tests: the real Forge scripts, cast with their own sacrifice cost. ----

#define CAST_WITH_SAC(spellVar, caster, name, sacCard, targetCard, targetPlayer, pay_)                                 \
    Server_Card *spellVar = put(caster, name, ZoneNames::STACK);                                                       \
    ASSERT_NE(spellVar, nullptr);                                                                                      \
    {                                                                                                                  \
        GameEventStorage castEvents;                                                                                   \
        fundPool(caster, pay_);                                                                                        \
        const Paid castPaid = pay(caster, spellVar, castEvents, pay_);                                                 \
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the sacrifice prompt opens: code=" << int(castPaid.code)    \
                                                      << " " << castPaid.response.ShortDebugString() << " "           \
                                                      << firstNotice(castEvents).toStdString();                      \
        GameEventStorage sacEvents;                                                                                    \
        ASSERT_EQ(answer(caster, {(sacCard)->getId()}, sacEvents), Response::RespOk);                                  \
        ASSERT_NE(zone(caster, ZoneNames::GRAVE)->getCard((sacCard)->getId()), nullptr) << "sacrificed to the grave";  \
        Command_CreateArrow arrow;                                                                                     \
        arrow.set_start_player_id(caster->getPlayerId());                                                              \
        arrow.set_start_zone(ZoneNames::STACK);                                                                        \
        arrow.set_start_card_id(spellVar->getId());                                                                    \
        arrow.set_target_player_id((targetPlayer)->getPlayerId());                                                     \
        if (targetCard) {                                                                                              \
            arrow.set_target_zone(ZoneNames::TABLE);                                                                   \
            arrow.set_target_card_id(static_cast<Server_Card *>(targetCard)->getId());                                 \
        }                                                                                                              \
        ResponseContainer arrowRc(0);                                                                                  \
        GameEventStorage arrowEvents;                                                                                  \
        ASSERT_EQ(caster->cmdCreateArrow(arrow, arrowRc, arrowEvents), Response::RespOk);                              \
    }

TEST_F(T8611SacrificedGameTest, FoundryHelixDamagesAndGainsLifeWhenAnArtifactWasSacrificed)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *gem = put(p, "Test Gem");
    ASSERT_NE(gem, nullptr);
    Pay mana;
    mana.hasPayment = true;
    mana.r = 1;
    mana.w = 1;
    mana.c = 1;
    CAST_WITH_SAC(spell, p, "Foundry Helix", gem, nullptr, players[1], mana);
    const int own = p->getLifeTotal();
    const int foe = players[1]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << firstNotice(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), foe - 4);
    EXPECT_EQ(p->getLifeTotal(), own + 4) << "the sacrificed permanent was an artifact";
}

TEST_F(T8611SacrificedGameTest, FoundryHelixGainsNothingWhenANonArtifactWasSacrificed)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    Pay mana;
    mana.hasPayment = true;
    mana.r = 1;
    mana.w = 1;
    mana.c = 1;
    CAST_WITH_SAC(spell, p, "Foundry Helix", bear, nullptr, players[1], mana);
    const int own = p->getLifeTotal();
    const int foe = players[1]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << firstNotice(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), foe - 4);
    EXPECT_EQ(p->getLifeTotal(), own) << "the sacrificed permanent was no artifact";
}

TEST_F(T8611SacrificedGameTest, HellishSideswipeDrawsOnlyWhenAVehicleWasSacrificed)
{
    for (const bool vehicle : {true, false}) {
        SCOPED_TRACE(vehicle ? "vehicle" : "bear");
        delete game;
        game = nullptr;
        startGame();
        Server_Player *p = players[0];
        Server_Card *fodder = put(p, vehicle ? "Test Van" : "Test Bear");
        Server_Card *victim = put(players[1], "Test Bear");
        ASSERT_NE(fodder, nullptr);
        ASSERT_NE(victim, nullptr);
        Pay mana;
        mana.hasPayment = true;
        mana.b = 1;
        CAST_WITH_SAC(spell, p, "Hellish Sideswipe", fodder, victim, players[1], mana);
        const int hand = zone(p, ZoneNames::HAND)->getCards().size();
        GameEventStorage ges;
        ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << firstNotice(ges).toStdString();
        EXPECT_NE(zone(players[1], ZoneNames::GRAVE)->getCard(victim->getId()), nullptr) << "the target is destroyed";
        EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand + (vehicle ? 1 : 0));
    }
}

TEST_F(T8611SacrificedGameTest, LethalThrowdownDrawsOnlyWhenAModifiedCreatureWasSacrificed)
{
    for (const bool modified : {true, false}) {
        SCOPED_TRACE(modified ? "modified" : "plain");
        delete game;
        game = nullptr;
        startGame();
        Server_Player *p = players[0];
        Server_Card *fodder = put(p, "Test Bear");
        Server_Card *victim = put(players[1], "Test Bear");
        ASSERT_NE(fodder, nullptr);
        ASSERT_NE(victim, nullptr);
        if (modified) {
            // A counter is a modification (CR 700.9).
            ASSERT_TRUE(fodder->setCounter(fodder->counterIdForType(QStringLiteral("P1P1")), 1));
        }
        Pay mana;
        mana.hasPayment = true;
        mana.b = 1;
        CAST_WITH_SAC(spell, p, "Lethal Throwdown", fodder, victim, players[1], mana);
        const int hand = zone(p, ZoneNames::HAND)->getCards().size();
        GameEventStorage ges;
        ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << firstNotice(ges).toStdString();
        EXPECT_NE(zone(players[1], ZoneNames::GRAVE)->getCard(victim->getId()), nullptr) << "the target is destroyed";
        EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand + (modified ? 1 : 0));
    }
}
