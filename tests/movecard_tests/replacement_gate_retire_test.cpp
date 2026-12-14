/** @file replacement_gate_retire_test.cpp
 *  @brief S1-I: Retired legacy ignored-replacements (Counter, LoseMana, BeginPhase, BeginTurn) block automated
 *         events and record gaps via eventGate(), while GameLoss/GameWin remain inert; unapplied Effect
 *         replacement lines never pass silently through blockingReplacer/eventGate.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"counter_blocker", "Name:Test Counter Blocker\nManaCost:2 U\nTypes:Enchantment\n"
                        "R:Event$ Counter | ActiveZones$ Battlefield | ValidSA$ Spell | ReplaceWith$ Nothing\n"},
    {"self_counter", "Name:Test Self Counter\nManaCost:1 B\nTypes:Creature\nPT:1/1\n"
                     "R:Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen\n"},
    {"lose_mana", "Name:Test Lose Mana\nManaCost:3\nTypes:Artifact\n"
                  "R:Event$ LoseMana | ValidPlayer$ You | ActiveZones$ Battlefield | ReplaceWith$ ConvertMana\n"},
    {"begin_phase", "Name:Test Begin Phase\nManaCost:2 B\nTypes:Enchantment\n"
                    "R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw | Skip$ True\n"},
    {"begin_turn", "Name:Test Begin Turn\nManaCost:2 W\nTypes:Artifact\n"
                   "R:Event$ BeginTurn | ActiveZones$ Battlefield | ExtraTurn$ True | Skip$ True\n"},
    {"game_loss", "Name:Test Game Loss\nManaCost:2 W\nTypes:Creature Angel\nPT:4/4\n"
                  "R:Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen\n"},
    {"game_win", "Name:Test Game Win\nManaCost:2 B\nTypes:Creature Demon\nPT:6/6\n"
                 "R:Event$ GameWin | ActiveZones$ Battlefield | ValidPlayer$ Opponent | Layer$ CantHappen\n"},
    {"fx_prevent",
     "Name:Test Fx Prevent\nManaCost:1 W\nTypes:Instant\n"
     "A:SP$ Effect | ReplacementEffects$ Stop | Duration$ EOT\n"
     "SVar:Stop:Event$ DamageDone | Prevent$ True | ActiveZones$ Command | ValidTarget$ Creature.YouCtrl\n"},
    {"fx_counter_doubler", "Name:Test Fx Counter\nManaCost:2 G\nTypes:Sorcery\n"
                           "A:SP$ Draw | NumCards$ 1\n"
                           "SVar:PlusCtr:Event$ AddCounter | ActiveZones$ Command | ValidCard$ Creature.YouCtrl | "
                           "ReplaceWith$ RepCtr\n"
                           "SVar:RepCtr:DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X\n"
                           "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"fx_draw_doubler", "Name:Test Fx Draw\nManaCost:2 U\nTypes:Sorcery\n"
                        "A:SP$ Draw | NumCards$ 1\n"
                        "SVar:TwiceDraw:Event$ Draw | ActiveZones$ Command | ValidPlayer$ You | ReplaceWith$ RepDraw\n"
                        "SVar:RepDraw:DB$ Draw | NumCards$ 2\n"},
    {"hydra", "Name:Test Hydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:0/0\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | PreventionEffect$ True | "
              "AlwaysReplace$ True | ReplaceWith$ LoseCtr\n"
              "SVar:LoseCtr:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &entry : kScripts) {
        const QString script = QString::fromLatin1(entry[1]);
        const QString nameLine = script.section(QLatin1Char('\n'), 0, 0);
        const QString cardName = nameLine.mid(5);
        deck.addCard(cardName, QStringLiteral("main"));
        deck.addCard(cardName, QStringLiteral("main"));
    }
    return deck.writeToString_Native().toStdString();
}

class ReplacementGateRetireTest : public ::testing::Test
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
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                QSet<Server_Card *> before;
                for (Server_Card *existing : to->getCards()) {
                    before.insert(existing);
                }
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *added : to->getCards()) {
                    if (!before.contains(added)) {
                        return added;
                    }
                }
                return to->getCards().isEmpty() ? nullptr : to->getCards().first();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *spell, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undo(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString repoRoot()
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
};

TEST_F(ReplacementGateRetireTest, RetiredEventsBlockAndRecordGapWhileGameLossAndWinStayInert)
{
    startGame();
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    const int allEvents = rules::ReplacementSpec::MoveEvent | rules::ReplacementSpec::DamageEvent |
                          rules::ReplacementSpec::LifeGainEvent | rules::ReplacementSpec::LifeLossEvent |
                          rules::ReplacementSpec::DrawEvent | rules::ReplacementSpec::AddCounterEvent |
                          rules::ReplacementSpec::CreateTokenEvent | rules::ReplacementSpec::ManaEvent |
                          rules::ReplacementSpec::CounterEvent | rules::ReplacementSpec::LoseManaEvent |
                          rules::ReplacementSpec::BeginPhaseEvent | rules::ReplacementSpec::BeginTurnEvent;

    // GameLoss and GameWin stay inert: neither blockingReplacer nor eventGate refuses, and no gap is recorded.
    put(players[0], QStringLiteral("Test Game Loss"), ZoneNames::TABLE);
    put(players[1], QStringLiteral("Test Game Win"), ZoneNames::TABLE);
    EXPECT_EQ(effectsupport::blockingReplacer(server.library, live, allEvents), nullptr);
    EXPECT_TRUE(effectsupport::eventGate(game, server.library, live, allEvents).allowed());
    EXPECT_EQ(game->gapRecorder().total(), 0);

    // Counter, LoseMana, BeginPhase, and BeginTurn now block their respective event bits and record gaps.
    struct RetiredCase
    {
        const char *cardName;
        int eventBit;
        int unrelatedBit;
    };
    const RetiredCase cases[] = {
        {"Test Counter Blocker", rules::ReplacementSpec::CounterEvent, rules::ReplacementSpec::MoveEvent},
        {"Test Lose Mana", rules::ReplacementSpec::LoseManaEvent, rules::ReplacementSpec::ManaEvent},
        {"Test Begin Phase", rules::ReplacementSpec::BeginPhaseEvent, rules::ReplacementSpec::MoveEvent},
        {"Test Begin Turn", rules::ReplacementSpec::BeginTurnEvent, rules::ReplacementSpec::BeginPhaseEvent},
    };

    for (const RetiredCase &c : cases) {
        Server_Card *holder = put(players[0], QString::fromLatin1(c.cardName), ZoneNames::TABLE);
        ASSERT_NE(holder, nullptr);

        EXPECT_EQ(effectsupport::blockingReplacer(server.library, live, c.unrelatedBit), nullptr) << c.cardName;
        const int before = game->gapRecorder().total();
        const effectsupport::EventGateResult gate =
            effectsupport::eventGate(game, server.library, live, c.eventBit, nullptr, {}, {}, false, false,
                                     QStringLiteral("Test Source"), QStringLiteral("TestApi"));
        EXPECT_FALSE(gate.allowed()) << c.cardName;
        EXPECT_EQ(gate.blockedBy, holder) << c.cardName;
        EXPECT_TRUE(gate.reason.contains(QString::fromLatin1(c.cardName))) << gate.reason.toStdString();
        EXPECT_EQ(game->gapRecorder().total(), before + 1) << c.cardName;

        // Clean holder to exile so subsequent cases test one card at a time.
        CardToMove move;
        move.set_card_id(holder->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::TABLE), {&move},
                                       players[0]->getZones().value(ZoneNames::EXILE), 0, 0),
                  Response::RespOk);
    }

    // Self-only Counter line blocks only when the affected card is itself.
    Server_Card *selfCard = put(players[0], QStringLiteral("Test Self Counter"), ZoneNames::TABLE);
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    EXPECT_EQ(effectsupport::blockingReplacer(server.library, live, rules::ReplacementSpec::CounterEvent, bear),
              nullptr);
    EXPECT_EQ(effectsupport::blockingReplacer(server.library, live, rules::ReplacementSpec::CounterEvent, selfCard),
              selfCard);
}

TEST_F(ReplacementGateRetireTest, UnappliedEffectReplacementsBlockAndUndoRestoresCleanState)
{
    startGame();
    const QList<Server_Player *> live = serverrules::livePlayers(game);

    // Resolving a supported Effect with DamageDone prevention does not block in blockingReplacer
    // (effectPreventsDamage applies it), and undoing removes the Effect cleanly.
    Server_Card *fxPrevent = put(players[0], QStringLiteral("Test Fx Prevent"), ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], fxPrevent, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(effectsupport::blockingReplacer(server.library, live, rules::ReplacementSpec::DamageEvent, nullptr, {},
                                              {}, true),
              nullptr);
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());

    // An Effect carrying CounterAmountLine or DrawAmountLine is never applied from an Effect, so
    // blockingReplacer and eventGate must block it instead of silently ignoring it.
    Server_Card *ctrSource = put(players[0], QStringLiteral("Test Fx Counter"), ZoneNames::GRAVE);
    EffectStatic ctrEffect;
    ctrEffect.controllerId = players[0]->getPlayerId();
    ctrEffect.sourcePlayerId = players[0]->getPlayerId();
    ctrEffect.sourceCardId = ctrSource->getId();
    ctrEffect.sourceCard = ctrSource;
    ctrEffect.replacements = {QStringLiteral("PlusCtr")};
    game->addEffectStatic(ctrEffect);

    const int before = game->gapRecorder().total();
    const effectsupport::EventGateResult ctrGate =
        effectsupport::eventGate(game, server.library, live, rules::ReplacementSpec::AddCounterEvent);
    EXPECT_FALSE(ctrGate.allowed());
    EXPECT_EQ(ctrGate.blockedBy, ctrSource);
    EXPECT_EQ(game->gapRecorder().total(), before + 1);

    Server_Card *drawSource = put(players[0], QStringLiteral("Test Fx Draw"), ZoneNames::GRAVE);
    EffectStatic drawEffect;
    drawEffect.controllerId = players[0]->getPlayerId();
    drawEffect.sourcePlayerId = players[0]->getPlayerId();
    drawEffect.sourceCardId = drawSource->getId();
    drawEffect.sourceCard = drawSource;
    drawEffect.replacements = {QStringLiteral("TwiceDraw")};
    game->addEffectStatic(drawEffect);

    const effectsupport::EventGateResult drawGate =
        effectsupport::eventGate(game, server.library, live, rules::ReplacementSpec::DrawEvent);
    EXPECT_FALSE(drawGate.allowed());
    EXPECT_EQ(drawGate.blockedBy, drawSource);
}

TEST_F(ReplacementGateRetireTest, DamageCounterRemovalBlocksWhenCallerDoesNotApplyDamageAmount)
{
    startGame();
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    Server_Card *hydra = put(players[0], QStringLiteral("Test Hydra"), ZoneNames::TABLE);

    EXPECT_EQ(effectsupport::blockingReplacer(server.library, live, rules::ReplacementSpec::DamageEvent, hydra, {}, {},
                                              true, false),
              hydra);
    EXPECT_EQ(effectsupport::blockingReplacer(server.library, live, rules::ReplacementSpec::DamageEvent, hydra, {}, {},
                                              true, true),
              nullptr);
}

TEST_F(ReplacementGateRetireTest, HandlersThatApplyReplacementsMustNotSkipGate)
{
    // S1-I source guard: any handler under effects/ that applies replacedCounterCount or
    // replacedPlayerCounterCount must also consult the replacement gate (blockingReplacer / eventGate)
    // for AddCounterEvent, and mana_handler.cpp must consult manaReplacementBlockingCard.
    const QDir effectsDir(
        QDir(repoRoot())
            .filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game/effects")));
    QDirIterator it(effectsDir.absolutePath(), QStringList() << QStringLiteral("*.cpp"), QDir::Files);
    QStringList scanned;
    QStringList missing;
    while (it.hasNext()) {
        const QString path = it.next();
        scanned << path;
        QFile f(path);
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << path.toStdString();
        const QString text = QString::fromUtf8(f.readAll());
        const QString name = QFileInfo(path).fileName();
        if (text.contains(QLatin1String("replacedCounterCount(")) ||
            text.contains(QLatin1String("replacedPlayerCounterCount("))) {
            const bool hasGate =
                (text.contains(QLatin1String("blockingReplacer(")) || text.contains(QLatin1String("eventGate("))) &&
                text.contains(QLatin1String("AddCounterEvent"));
            if (!hasGate) {
                missing << name + QStringLiteral(" (AddCounterEvent gate missing)");
            }
        }
        if (name == QLatin1String("mana_handler.cpp") && !text.contains(QLatin1String("producingReplacer"))) {
            missing << name + QStringLiteral(" (manareplace::producingReplacer gate missing)");
        }
    }
    EXPECT_FALSE(scanned.isEmpty());
    EXPECT_TRUE(missing.isEmpty()) << missing.join(QLatin1Char('\n')).toStdString();
}

} // namespace
