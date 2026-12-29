/** @file t6_repl_dmg_body_b_test.cpp
 *  @brief t6-repl-dmg-body-b: a DamageDone run chain's ChangeZone link reads `DefinedPlayer$ ReplacedTarget` and a
 *         count bound to `ReplaceCount$DamageAmount`, with undo. Further body shapes of the same chain stay manual.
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
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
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
    // Damage to you is replaced by exiling that many cards from your graveyard (Immortal Coil's shape).
    {"coil", "Name:Test Coil\nManaCost:1 B\nTypes:Enchantment\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ ChangeZone | "
             "PreventionEffect$ True\n"
             "SVar:ChangeZone:DB$ ChangeZone | Hidden$ True | Mandatory$ True | ChangeType$ Card | ChangeNum$ X | "
             "DefinedPlayer$ ReplacedTarget | Origin$ Graveyard | Destination$ Exile\n"
             "SVar:X:ReplaceCount$DamageAmount\n"},
    {"flare", "Name:Test Flare\nManaCost:R\nTypes:Sorcery\nA:SP$ DealDamage | Defined$ Opponent | NumDmg$ 2\n"},
    // t8-963: Nefarious Lich's damage half: exile that many from the graveyard, else lose the game.
    {"lich", "Name:Test Lich\nManaCost:3 B B\nTypes:Enchantment\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ ExileCards\n"
             "SVar:ExileCards:DB$ ChangeZone | Hidden$ True | Mandatory$ True | ChangeType$ Card | ChangeNum$ X | "
             "DefinedPlayer$ ReplacedTarget | Origin$ Graveyard | Destination$ Exile | ConditionCheckSVar$ CheckYard | "
             "ConditionSVarCompare$ GEX | SubAbility$ DBLose | RememberChanged$ True\n"
             "SVar:DBLose:DB$ LosesGame | Defined$ You | ConditionCheckSVar$ CheckExile | ConditionSVarCompare$ LTX | "
             "SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:CheckYard:Count$ValidGraveyard Card.YouOwn\n"
             "SVar:CheckExile:Count$ValidExile Card.IsRemembered\n"
             "SVar:X:ReplaceCount$DamageAmount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Coil", "main");
    deck.addCard("Test Lich", "main");
    deck.addCard("Test Flare", "main");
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

} // namespace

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

TEST(DamageBodyChainSpec, ChangeZoneNamedByTheDamagedPlayerIsApplied)
{
    // Immortal Coil: the damaged player picks from their own graveyard, as many cards as the damage.
    const QString line = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                        "ReplaceWith$ ChangeZone | PreventionEffect$ True");
    const QString body = QStringLiteral("SVar:ChangeZone:DB$ ChangeZone | Hidden$ True | Mandatory$ True | "
                                        "ChangeType$ Card | ChangeNum$ X | DefinedPlayer$ ReplacedTarget | "
                                        "Origin$ Graveyard | Destination$ Exile\nSVar:X:ReplaceCount$DamageAmount");
    const rules::ReplacementSpec spec = parseLine(line, body);
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_TRUE(bodySupported(line, body));
}

TEST(DamageBodyChainSpec, NefariousLichGatedExileAndLossIsApplied)
{
    // Nefarious Lich: the move is gated on the graveyard size and followed by losing the game.
    const QString line = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                        "ReplaceWith$ ExileCards");
    const QString body = QStringLiteral("SVar:ExileCards:DB$ ChangeZone | Hidden$ True | Mandatory$ True | "
                                        "ChangeType$ Card | ChangeNum$ X | DefinedPlayer$ ReplacedTarget | "
                                        "Origin$ Graveyard | Destination$ Exile | ConditionCheckSVar$ CheckYard | "
                                        "ConditionSVarCompare$ GEX | SubAbility$ DBLose | RememberChanged$ True\n"
                                        "SVar:DBLose:DB$ LosesGame | Defined$ You | ConditionCheckSVar$ CheckExile | "
                                        "ConditionSVarCompare$ LTX | SubAbility$ DBCleanup\n"
                                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                                        "SVar:CheckYard:Count$ValidGraveyard Card.YouOwn\n"
                                        "SVar:CheckExile:Count$ValidExile Card.IsRemembered\n"
                                        "SVar:X:ReplaceCount$DamageAmount");
    EXPECT_EQ(parseLine(line, body).kind, rules::ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(bodySupported(line, body));
    // A loss gated on something else, or with no gate, stays manual.
    QString other = body;
    other.replace(QStringLiteral("LTX"), QStringLiteral("GEX"));
    EXPECT_EQ(parseLine(line, other).kind, rules::ReplacementSpec::Unsupported);
    other = body;
    other.replace(QStringLiteral("CheckYard:Count$ValidGraveyard Card.YouOwn"),
                  QStringLiteral("CheckYard:Count$ValidGraveyard Card"));
    EXPECT_EQ(parseLine(line, other).kind, rules::ReplacementSpec::Unsupported);
    // A gated exile with no loss behind it would replace the damage with nothing when the graveyard is short.
    other = body;
    other.replace(QStringLiteral(" | SubAbility$ DBLose"), QString());
    EXPECT_EQ(parseLine(line, other).kind, rules::ReplacementSpec::Unsupported);
    EXPECT_FALSE(bodySupported(line, other));
}

TEST(DamageBodyChainSpec, ACounterBodyOnACreatureIsRead)
{
    // Ironscale Hydra: read since #2823 as damage that becomes one counter, not as a body chain.
    const QString line = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | "
                                        "ValidSource$ Creature | IsCombat$ True | ReplaceWith$ Counters | "
                                        "PreventionEffect$ True | AlwaysReplace$ True | ExecuteMode$ PerSource");
    const QString body = QStringLiteral("SVar:Counters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | "
                                        "CounterNum$ ");
    const rules::ReplacementSpec spec = parseLine(line, body + QStringLiteral("1"));
    ASSERT_EQ(spec.kind, rules::ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount.mode, rules::ReplacementSpec::DamageAmount::ToCounters);
    EXPECT_EQ(spec.damageAmount.counterAmount, 1);
    // A count that is neither a number nor the damage stays manual.
    EXPECT_EQ(parseLine(line, body + QStringLiteral("X\nSVar:X:Count$Valid Creature")).kind,
              rules::ReplacementSpec::Unsupported);
}

TEST_F(DamageBodyChainTest, ChangeZoneLinkExilesFromTheDamagedPlayersGraveyardAndUndoes)
{
    startGame();
    put(players[1], "Test Coil");
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int grave1 = size(players[1], ZoneNames::GRAVE);
    const int exile1 = size(players[1], ZoneNames::EXILE);
    const int life1 = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), life1); // replaced, not dealt
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave1 - 2);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), exile1 + 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave1);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), exile1);
}

namespace
{
bool anyPrompt(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST_F(DamageBodyChainTest, LichExilesThatManyFromTheGraveyardAndDealsNoDamage)
{
    startGame();
    put(players[1], "Test Lich");
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int grave1 = size(players[1], ZoneNames::GRAVE);
    const int exile1 = size(players[1], ZoneNames::EXILE);
    const int life1 = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), life1);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave1 - 2);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), exile1 + 2);
    EXPECT_FALSE(anyPrompt(ges)) << "no loss is offered when the graveyard covered the damage";
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave1);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), exile1);
}

TEST_F(DamageBodyChainTest, LichWithTooFewCardsLosesTheGame)
{
    startGame();
    put(players[1], "Test Lich");
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    const int life1 = lifeOf(players[1]);
    const int grave1 = size(players[1], ZoneNames::GRAVE);
    Server_Card *flare = put(players[0], "Test Flare", ZoneNames::STACK);
    ResponseContainer rc(0);
    Command_ResolveCard cmd;
    cmd.set_card_id(flare->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), life1); // the damage is still replaced
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave1) << "nothing is exiled when the graveyard is too small";
    // "If you can't, you lose the game": the loss is not offered, so it cannot be declined.
    EXPECT_FALSE(anyPrompt(ges)) << "the loss is mandatory, not offered";
    bool lossNotice = false;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext) &&
            item->getGameEvent().GetExtension(Event_GameLogNotice::ext).notice_type() ==
                Event_GameLogNotice::GAME_END_EFFECT) {
            lossNotice = true;
        }
    }
    EXPECT_TRUE(lossNotice) << "the holder is told they lose the game";
}

TEST_F(DamageBodyChainTest, LichInCombatWithTooFewCardsReplacesTheDamageAndTheLossNeedsNoAnswer)
{
    startGame();
    put(players[1], "Test Lich");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int life1 = lifeOf(players[1]);
    GameEventStorage ges;
    // The loss is mandatory, so combat needs no answer to a concede offer.
    EXPECT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), life1);
    EXPECT_FALSE(anyPrompt(ges));
}
