/** @file phasing_gate_test.cpp
 *  @brief #4367: one phasing existence gate for rules reads of the battlefield (CR 702.26b).
 *         Aetherling, Crucible of Worlds and a source scan that keeps new raw table walks out.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QMap>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"doomsac",
     "Name:Test Doom Sac\nManaCost:1 B\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Power$ 4 | Toughness$ 4 "
     "| Duration$ Permanent | AtEOT$ Sacrifice\n"},
    {"slip", "Name:Test Slip\nManaCost:U\nTypes:Instant\nA:SP$ Phases | ValidTgts$ Creature\n"},
    {"slipdouble", "Name:Test Slip Double\nManaCost:1 U\nTypes:Instant\n"
                   "A:SP$ Phases | ValidTgts$ Creature | SubAbility$ DBDouble\n"
                   "SVar:DBDouble:DB$ MultiplyCounter | Defined$ Targeted | CounterType$ P1P1 | Multiplier$ 2\n"},
    {"untapper", "Name:Test Untapper\nManaCost:0\nTypes:Artifact\n"
                 "A:AB$ Tap | Cost$ 0 | ValidTgts$ Creature | RememberTapped$ True | SubAbility$ DBUntap\n"
                 "SVar:DBUntap:DB$ Untap | Defined$ Remembered\n"},
    {"slipsac", "Name:Test Slip Sac\nManaCost:1 U\nTypes:Instant\n"
                "A:SP$ Phases | ValidTgts$ Creature | SubAbility$ DBSac\n"
                "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Creature\n"},
    {"arbiter", "Name:Test Arbiter\nManaCost:1 W\nTypes:Creature Cat Cleric\nPT:2/2\n"
                "S:Mode$ Continuous | Affected$ Player | AddKeyword$ CantSearchLibrary | IgnoreEffectCost$ 2\n"},
};

const char *kRealScripts[][2] = {
    {"a/aetherling.txt", "aetherling"},
    {"c/crucible_of_worlds.txt", "crucible"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

#define NEED_FORGE()                                                                                                   \
    if (realScript("a/aetherling.txt").isEmpty() || realScript("c/crucible_of_worlds.txt").isEmpty()) {                \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Aetherling", "main");
    deck.addCard("Crucible of Worlds", "main");
    deck.addCard("Test Doom Sac", "main");
    deck.addCard("Test Slip", "main");
    deck.addCard("Test Slip Double", "main");
    deck.addCard("Test Slip Sac", "main");
    deck.addCard("Test Arbiter", "main");
    deck.addCard("Test Untapper", "main");
    return deck.writeToString_Native().toStdString();
}

class PhasingGateTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
        }
        MoveCardTestBase::SetUp();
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
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode setPhasedOut(Server_Player *player, int cardId, const char *value)
    {
        Command_SetCardAttr cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(cardId);
        cmd.set_attribute(AttrPhasedOut);
        cmd.set_attr_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdSetCardAttr(cmd, rc, ges);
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

    static QStringList noticesOf(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                out.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
        return out;
    }
};

// #4191 / #4367: Aetherling's own exile ability does nothing to it once it has phased out.
TEST_F(PhasingGateTest, AetherlingsExileAbilityDoesNothingWhenItsSourcePhasedOut)
{
    NEED_FORGE();
    startGame();
    Server_Card *aetherling = put(players[0], QStringLiteral("Aetherling"), ZoneNames::TABLE);
    ASSERT_NE(aetherling, nullptr);
    setPool(players[0], QStringLiteral("u"), 1);
    Command_ActivateAbility cmd;
    cmd.set_card_id(aetherling->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activation;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activation), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_TRUE(ability->isOfferedAbility());

    ASSERT_EQ(setPhasedOut(players[0], aetherling->getId(), "1"), Response::RespOk);
    ASSERT_TRUE(aetherling->getPhasedOut());

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(aetherling->getPhasedOut());
    EXPECT_EQ(aetherling->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCard(aetherling->getId()), nullptr);
    const QStringList notices = noticesOf(ges);
    EXPECT_TRUE(std::any_of(notices.cbegin(), notices.cend(), [](const QString &reason) {
        return reason.contains(QLatin1String("phased out"));
    })) << notices.join(" | ").toStdString();
}

// #4350 / #4367: a phased-out Crucible of Worlds grants no permission to play lands from the graveyard.
TEST_F(PhasingGateTest, PhasedOutCrucibleOfWorldsGrantsNoGraveyardLandPlay)
{
    NEED_FORGE();
    startGame();
    Server_Card *crucible = put(players[0], QStringLiteral("Crucible of Worlds"), ZoneNames::TABLE);
    Server_Card *forest = put(players[0], QStringLiteral("Forest"), ZoneNames::GRAVE);
    ASSERT_NE(crucible, nullptr);
    ASSERT_NE(forest, nullptr);
    const auto hasForest = [&](int playerId) {
        const auto perms = serverrules::playPermissionsOf(game, server.library, playerId);
        return std::any_of(perms.cbegin(), perms.cend(),
                           [&](const serverrules::PlayPermission &perm) { return perm.cardId == forest->getId(); });
    };
    EXPECT_TRUE(hasForest(players[0]->getPlayerId()));

    ASSERT_EQ(setPhasedOut(players[0], crucible->getId(), "1"), Response::RespOk);
    ASSERT_TRUE(crucible->getPhasedOut());
    EXPECT_FALSE(hasForest(players[0]->getPlayerId()));

    ASSERT_EQ(setPhasedOut(players[0], crucible->getId(), "0"), Response::RespOk);
    EXPECT_TRUE(hasForest(players[0]->getPlayerId()));
}

// #4367 review: Remembered cards may belong to another player. Untapping them must act on their own controller's
// battlefield, never on the caster's card that happens to share the card id.
TEST_F(PhasingGateTest, UntapRememberedUntapsTheCardsOwnController)
{
    startGame();
    Server_Card *ownBear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *theirBear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *untapper = put(players[0], QStringLiteral("Test Untapper"), ZoneNames::TABLE);
    ASSERT_TRUE(ownBear && theirBear && untapper);
    ASSERT_EQ(ownBear->getId(), theirBear->getId()) << "the collision the per-player card ids allow";
    ownBear->setTapped(true);

    Command_ActivateAbility cmd;
    cmd.set_card_id(untapper->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activation;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activation), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], ability, theirBear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_FALSE(theirBear->getTapped()) << "their creature tapped then untapped";
    EXPECT_TRUE(ownBear->getTapped()) << "the caster's card with the same id was not touched";
}

// #4367 review: a Sneak-Attack-style sacrifice duty finds nothing while its creature is phased out at the end step.
TEST_F(PhasingGateTest, AnEndStepDutySkipsAPhasedOutPermanent)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *doom = put(players[0], QStringLiteral("Test Doom Sac"), ZoneNames::STACK);
    ASSERT_TRUE(bear && doom);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage resolveDoom;
    ASSERT_EQ(resolve(players[0], doom, resolveDoom), Response::RespOk) << refusalOf(resolveDoom).toStdString();
    ASSERT_EQ(game->getEndStepDuties().size(), 1);

    Server_Card *slip = put(players[0], QStringLiteral("Test Slip"), ZoneNames::STACK);
    ASSERT_NE(slip, nullptr);
    ASSERT_EQ(arrow(players[0], slip, bear), Response::RespOk);
    GameEventStorage phaseOut;
    ASSERT_EQ(resolve(players[0], slip, phaseOut), Response::RespOk) << refusalOf(phaseOut).toStdString();
    ASSERT_TRUE(bear->getPhasedOut());

    game->turn().setActivePhase(10); // the end step
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_TRUE(game->getEndStepDuties().isEmpty()) << "the duty is spent without finding the phased-out card";
}

// #4653: MultiplyCounter skips a creature phased out by an earlier link in the same resolve (CR 702.26b).
TEST_F(PhasingGateTest, MultiplyCounterSkipsACreaturePhasedOutByAnEarlierLink)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Command_SetCardCounter setCmd;
    setCmd.set_zone(ZoneNames::TABLE);
    setCmd.set_card_id(bear->getId());
    setCmd.set_counter_type("+1/+1");
    setCmd.set_counter_value(1);
    ResponseContainer rc(0);
    GameEventStorage setGes;
    ASSERT_EQ(players[0]->cmdSetCardCounter(setCmd, rc, setGes), Response::RespOk);
    const int p1p1Id = bear->counterIdForType(QStringLiteral("+1/+1"));
    ASSERT_EQ(bear->getCounter(p1p1Id), 1);

    Server_Card *spell = put(players[0], QStringLiteral("Test Slip Double"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_EQ(bear->getCounter(p1p1Id), 1);
}

// #4653: SacrificeAll skips a creature phased out by an earlier link in the same resolve (CR 702.26b).
TEST_F(PhasingGateTest, SacrificeAllSkipsACreaturePhasedOutByAnEarlierLink)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *otherBear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Slip Sac"), ZoneNames::STACK);
    ASSERT_TRUE(bear && otherBear && spell);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(otherBear->getId()), nullptr);
}

// #4653: a player cannot pay IgnoreEffectCost$ on a phased-out permanent (CR 702.26b).
TEST_F(PhasingGateTest, CannotPayToIgnoreEffectOfPhasedOutPermanent)
{
    startGame();
    Server_Card *arbiter = put(players[0], QStringLiteral("Test Arbiter"), ZoneNames::TABLE);
    ASSERT_NE(arbiter, nullptr);
    setPool(players[1], QStringLiteral("u"), 2);
    ASSERT_EQ(setPhasedOut(players[0], arbiter->getId(), "1"), Response::RespOk);
    ASSERT_TRUE(arbiter->getPhasedOut());

    Command_ActivateAbility cmd;
    cmd.set_card_id(arbiter->getId());
    cmd.set_player_id(players[0]->getPlayerId());
    cmd.set_ignore_effect(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[1]->cmdActivateAbility(cmd, rc, ges), Response::RespNameNotFound);
    EXPECT_EQ(counter(players[1], QStringLiteral("u"))->getCount(), 2);

    ASSERT_EQ(setPhasedOut(players[0], arbiter->getId(), "0"), Response::RespOk);
    GameEventStorage okGes;
    EXPECT_EQ(players[1]->cmdActivateAbility(cmd, rc, okGes), Response::RespOk);
    EXPECT_EQ(counter(players[1], QStringLiteral("u"))->getCount(), 0);
}

// PHASING-GATE GUARD: every rules read of the battlefield goes through the one existence gate (permanentsOf,
// onBattlefield or tableCardsOf). A raw table walk or id lookup in a file outside the allowlist fails this scan.
namespace gate_guard
{

QString repoRoot()
{
#ifdef COCKATRICE_SOURCE_DIR
    return QString::fromUtf8(COCKATRICE_SOURCE_DIR);
#else
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir();
    dir.cdUp();
    dir.cdUp();
    return dir.absolutePath();
#endif
}

const QString kGameDir = QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game");

/// Raw-table sites still allowed per file: the gate itself, phasing, undo, protocol, manual play, Layer 2
/// control/face-down rules, player leaving, and legacy reads not migrated yet. The count is a ceiling that may only
/// go down: a new raw walk in a listed file fails just like a new file does. Everything else must use
/// permanentsOf/onBattlefield/tableCardsOf.
const QMap<QString, int> &allowedFileSiteCounts()
{
    static const QMap<QString, int> allowed = {
        // The gate implementation itself (and low-level helpers that predate this scan).
        {QStringLiteral("server_rules_support.cpp"), 8},
        // Phasing itself: needs the phased-out cards to phase them in and to undo a phase step.
        {QStringLiteral("server_phasing.cpp"), 2},
        // Undo, protocol and manual play: the physical card is restored or shown to clients.
        {QStringLiteral("server_player.cpp"), 4},
        {QStringLiteral("server_abstract_participant.cpp"), 1},
        {QStringLiteral("server_buff_store.cpp"), 4},
        {QStringLiteral("server_game.cpp"), 29},
        {QStringLiteral("server_turn_service.cpp"), 4},
        {QStringLiteral("server_shortcut.cpp"), 1},
        // Layer 2 control and face-down state read permanents that may be phased out.
        {QStringLiteral("server_control_statics.cpp"), 1},
        {QStringLiteral("server_mutators.cpp"), 2},
        {QStringLiteral("server_eval_cache.cpp"), 1},
        // Player leaving the game and game-ending cleanup.
        {QStringLiteral("server_sba.cpp"), 8},
        // Legacy raw table reads in files not migrated yet.
        {QStringLiteral("effects/alter_attribute_handler.cpp"), 5},
        {QStringLiteral("effects/balance_handler.cpp"), 1},
        {QStringLiteral("effects/copy_permanent_handler.cpp"), 3},
        {QStringLiteral("effects/counter_defined_handler.cpp"), 5},
        {QStringLiteral("effects/destroy_handler.cpp"), 1},
        {QStringLiteral("effects/each_damage_handler.cpp"), 2},
        {QStringLiteral("effects/manifest_handler.cpp"), 4},
        {QStringLiteral("effects/permanent_handler.cpp"), 4},
        {QStringLiteral("effects/proliferate_handler.cpp"), 3},
        {QStringLiteral("effects/remove_from_combat_handler.cpp"), 4},
        {QStringLiteral("effects/set_state_handler.cpp"), 13},
        {QStringLiteral("effects/tap_untap_all_handler.cpp"), 3},
        {QStringLiteral("effects/tap_untap_handler.cpp"), 6},
        {QStringLiteral("effects/time_travel_handler.cpp"), 1},
        {QStringLiteral("effects/zone_handler.cpp"), 10},
        {QStringLiteral("server_abilities.cpp"), 3},
        {QStringLiteral("server_cant_actions.cpp"), 1},
        {QStringLiteral("server_card_effects.cpp"), 1},
        {QStringLiteral("effects/link_expand.cpp"), 1},
        {QStringLiteral("effects/resolve_segment.cpp"), 1},
        {QStringLiteral("effects/resolve_targets.cpp"), 3},
        {QStringLiteral("server_combat.cpp"), 22},
        {QStringLiteral("server_enter_copy.cpp"), 10},
        {QStringLiteral("server_enter_event.cpp"), 11},
        {QStringLiteral("server_etb_counters.cpp"), 3},
        {QStringLiteral("server_keyword_statics.cpp"), 1},
        {QStringLiteral("server_mana.cpp"), 31},
        {QStringLiteral("server_trigger_offers.cpp"), 3},
    };
    return allowed;
}

QStringList stripComments(const QStringList &raw)
{
    QStringList out;
    bool inBlock = false;
    for (const QString &line : raw) {
        QString s;
        s.reserve(line.size());
        QChar quote;
        for (qsizetype i = 0; i < line.size();) {
            const QChar c = line[i];
            if (inBlock) {
                if (c == QLatin1Char('*') && i + 1 < line.size() && line[i + 1] == QLatin1Char('/')) {
                    inBlock = false;
                    i += 2;
                } else {
                    ++i;
                }
                continue;
            }
            if (!quote.isNull()) {
                s.append(c);
                if (c == QLatin1Char('\\') && i + 1 < line.size()) {
                    s.append(line[i + 1]);
                    i += 2;
                    continue;
                }
                if (c == quote) {
                    quote = QChar();
                }
                ++i;
                continue;
            }
            if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
                quote = c;
                s.append(c);
                ++i;
                continue;
            }
            if (c == QLatin1Char('/') && i + 1 < line.size() && line[i + 1] == QLatin1Char('/')) {
                break; // a line comment also ends any comment-looking text after it
            }
            if (c == QLatin1Char('/') && i + 1 < line.size() && line[i + 1] == QLatin1Char('*')) {
                inBlock = true;
                i += 2;
                continue;
            }
            s.append(c);
            ++i;
        }
        out.append(s);
    }
    return out;
}

bool hasGate(const QStringList &lines, int from, int to)
{
    for (int k = qMax(0, from); k <= qMin(int(lines.size()) - 1, to); ++k) {
        const QString &l = lines[k];
        if (l.contains(QLatin1String("permanentsOf")) || l.contains(QLatin1String("onBattlefield")) ||
            l.contains(QLatin1String("tableCardsOf")) || l.contains(QLatin1String("exists("))) {
            return true;
        }
    }
    return false;
}

QStringList rawTableSites(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QStringList lines = stripComments(QString::fromUtf8(file.readAll()).split(QLatin1Char('\n')));
    static const QRegularExpression direct(
        QStringLiteral(R"(getZones\(\)\s*\.\s*value\([^\n;]*ZoneNames::TABLE[^\n;]*\)\s*->\s*get(Cards|Card)\s*\()"));
    static const QRegularExpression assign(QStringLiteral(
        R"((?:Server_CardZone|auto|const\s+Server_CardZone|const\s+auto)\s*\*?\s*(\w+)\s*=\s*[^;\n]*getZones\(\)\s*\.\s*value\([^\n;]*ZoneNames::TABLE)"));
    QStringList sites;
    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines[i];
        if (!line.contains(QLatin1String("getZones()")) || !line.contains(QLatin1String("ZoneNames::TABLE"))) {
            // A walk over a variable assigned on an earlier line is checked below.
            continue;
        }
        if (direct.match(line).hasMatch()) {
            if (!hasGate(lines, i - 2, i + 2)) {
                sites.append(QStringLiteral("%1:%2").arg(i + 1).arg(line.trimmed()));
            }
            continue;
        }
        const QRegularExpressionMatch m = assign.match(line);
        if (!m.hasMatch()) {
            continue;
        }
        const QString var = m.captured(1);
        const QRegularExpression use(
            QStringLiteral(R"(\b%1\s*->\s*get(Cards|Card)\s*\()").arg(QRegularExpression::escape(var)));
        for (int j = i; j < qMin(int(lines.size()), i + 25); ++j) {
            if (use.match(lines[j]).hasMatch()) {
                if (!hasGate(lines, i - 2, j + 2)) {
                    sites.append(QStringLiteral("%1:%2").arg(i + 1).arg(line.trimmed()));
                }
                break;
            }
        }
    }
    return sites;
}

} // namespace gate_guard

TEST(PhasingGateGuard, RulesCodeNeverWalksOrLooksUpTheRawTableZone)
{
    const QString root = QDir(gate_guard::repoRoot()).filePath(gate_guard::kGameDir);
    QStringList files;
    QDirIterator it(root, QStringList() << QStringLiteral("*.cpp") << QStringLiteral("*.h"), QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        files.append(it.next());
    }
    files.sort();
    ASSERT_FALSE(files.isEmpty()) << "phasing gate guard scanned 0 source files under " << root.toStdString();
    QStringList bad;
    for (const QString &path : files) {
        const QString relative = QDir(root).relativeFilePath(path);
        const QStringList sites = gate_guard::rawTableSites(path);
        if (sites.isEmpty()) {
            continue;
        }
        const auto allowed = gate_guard::allowedFileSiteCounts().constFind(relative);
        if (allowed != gate_guard::allowedFileSiteCounts().constEnd()) {
            if (sites.size() > allowed.value()) {
                bad.append(QStringLiteral("%1 grew from %2 to %3 raw table sites; migrate the extra read through "
                                          "permanentsOf/onBattlefield/tableCardsOf")
                               .arg(relative)
                               .arg(allowed.value())
                               .arg(sites.size()));
            }
            continue;
        }
        for (const QString &site : sites) {
            bad.append(relative + QLatin1Char('|') + site);
        }
    }
    EXPECT_TRUE(bad.isEmpty())
        << "raw battlefield reads without permanentsOf/onBattlefield/tableCardsOf (use the one gate; an allowlisted "
           "file's count may only go down):\n"
        << bad.join(QLatin1Char('\n')).toStdString();
}

} // namespace
