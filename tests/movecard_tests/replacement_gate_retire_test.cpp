/** @file replacement_gate_retire_test.cpp
 *  @brief S1-I: Retired legacy ignored-replacements (Counter, LoseMana, BeginPhase, BeginTurn) block automated
 *         events and record gaps via eventGate(), while GameLoss/GameWin remain inert; unapplied Effect
 *         replacement lines never pass silently through blockingReplacer/eventGate.
 *  @ingroup Tests
 */

#include "game/effect_support_replacement_gates.h"
#include "game/effect_support_untap_face_up.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <QMap>
#include <QRegularExpression>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/begin_phase_skip.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    // A standing "skip your upkeep step" line is automated by rules::BeginPhaseSkip (#1810), so this blocker skips a
    // step the server can't name: that BeginPhase line still stays manual and blocks.
    {"begin_phase", "Name:Test Begin Phase\nManaCost:2 B\nTypes:Enchantment\n"
                    "R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ NoSuchPhaseAtAll | "
                    "Skip$ True\n"},
    {"begin_turn", "Name:Test Begin Turn\nManaCost:2 W\nTypes:Artifact\n"
                   "R:Event$ BeginTurn | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.Self+tapped | "
                   "Optional$ True | ReplaceWith$ DBUntap\n"
                   "SVar:DBUntap:DB$ Untap | Defined$ Self\n"},
    {"extra_turn_skip", "Name:Test Extra Turn Skip\nManaCost:2 W\nTypes:Artifact\n"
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
    {"fx_counter_field", "Name:Test Fx Counter Field\nManaCost:2 G\nTypes:Sorcery\n"
                         "A:SP$ Draw | NumCards$ 1\n"
                         "SVar:PlusCtr:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl | "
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
    {"counterspell", "Name:Test Counterspell\nManaCost:U U\nTypes:Instant\n"
                     "A:SP$ Counter | ValidTgts$ Card | TargetType$ Spell\n"},
    // #4372: the replacement lines of real cards, each about one player, one step or some cards only.
    {"necropotence", "Name:Necropotence\nManaCost:B B B\nTypes:Enchantment\n"
                     "R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw | Skip$ True\n"},
    {"time_vault", "Name:Time Vault\nManaCost:2\nTypes:Artifact\n"
                   "R:Event$ BeginTurn | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.Self+tapped | "
                   "Optional$ True | ReplaceWith$ DBUntap\nSVar:DBUntap:DB$ Untap | Defined$ Self\n"},
    {"enduring_angel",
     "Name:Enduring Angel\nManaCost:2 W W W\nTypes:Creature Angel\nPT:3/3\n"
     "R:Event$ LifeReduced | ActiveZones$ Battlefield | ValidPlayer$ You | Result$ LE0 | ReplaceWith$ Transform\n"
     "SVar:Transform:DB$ SetState | Defined$ Self | Mode$ Transform\n"},
    {"dr_mccoy", "Name:Dr. McCoy, Surly Surgeon\nManaCost:2 W W\nTypes:Legendary Creature Human Doctor\nPT:2/2\n"
                 "R:Event$ Destroy | ValidCard$ Creature.Other+YouCtrl+counters_GE1_P1P1 | ReplaceWith$ "
                 "DBRemoveCounter | ActiveZones$ Battlefield\n"
                 "SVar:DBRemoveCounter:DB$ RemoveCounter | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ "
                 "All | SubAbility$ DBHeal\nSVar:DBHeal:DB$ HealDamage | Defined$ ReplacedCard\n"},
    {"etching", "Name:Etching of Kumano\nManaCost:R\nTypes:Enchantment Creature Human Shaman\nPT:2/2\n"
                "R:Event$ Moved | ValidLKI$ Creature.DamagedByCard.YouCtrl;Emblem.YouCtrl | Destination$ Graveyard | "
                "ReplaceWith$ DBExile | ActiveZones$ Battlefield\n"
                "SVar:DBExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Battlefield | Destination$ Exile\n"},
    {"kira", "Name:Kira Nerys, Firebrand\nManaCost:1 R W\nTypes:Legendary Creature Bajoran Soldier\nPT:4/3\n"
             "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
             "ReplaceWith$ MoveToBattlefield | IsPresent$ Creature.attacking+YouCtrl\n"
             "SVar:MoveToBattlefield:DB$ ChangeZone | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard "
             "| Tapped$ True | Attacking$ True\n"},
    {"kunoros", "Name:Kunoros, Hound of Athreos\nManaCost:1 W B\nTypes:Legendary Creature Dog\nPT:3/3\n"
                "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Graveyard | Destination$ Battlefield | ValidLKI$ "
                "Creature.Other | Prevent$ True | Layer$ CantHappen\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
    {"beginning", "Name:Test Beginning\nManaCost:3 R\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ Beginning\n"},
    {"drain", "Name:Test Drain\nManaCost:B\nTypes:Sorcery\nA:SP$ LoseLife | Defined$ You | LifeAmount$ 2\n"},
    {"kill", "Name:Test Kill\nManaCost:B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Permanent\n"},
    {"banish", "Name:Test Banish\nManaCost:W\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | Destination$ Exile\n"},
    {"rebuild", "Name:Test Rebuild\nManaCost:W\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Card | TgtZone$ "
                "Graveyard | Origin$ Graveyard | Destination$ Battlefield\n"},
    {"add_phase", "Name:Test Add Phase\nManaCost:3 R\nTypes:Sorcery\n"
                  "A:SP$ AddPhase | ExtraPhase$ Combat\n"},
    {"skip_phase", "Name:Test Skip Phase\nManaCost:2 W\nTypes:Instant\n"
                   "A:SP$ SkipPhase | Defined$ You | Step$ Draw\n"},
    {"add_turn", "Name:Test Add Turn\nManaCost:3 U U\nTypes:Sorcery\n"
                 "A:SP$ AddTurn | Defined$ You | NumTurns$ 1\n"},
    {"skip_turn", "Name:Test Skip Turn\nManaCost:2 B\nTypes:Instant\n"
                  "A:SP$ SkipTurn | Defined$ You | NumTurns$ 1\n"},
    {"draw_one", "Name:Test Draw One\nManaCost:U\nTypes:Sorcery\n"
                 "A:SP$ Draw | NumCards$ 1\n"},
    {"put_counter", "Name:Test Put Counter\nManaCost:G\nTypes:Instant\n"
                    "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1\n"},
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
        keepAllOpeningHands(game);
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

    static Response::ResponseCode aim(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Puts @p name on the stack, aims it at @p target if there is one, and resolves it.
    static Response::ResponseCode
    resolveNamed(Server_Player *player, const QString &name, Server_Card *target = nullptr)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        if (target) {
            EXPECT_EQ(aim(player, spell, target), Response::RespOk);
        }
        GameEventStorage ges;
        return resolve(player, spell, ges);
    }

    static Response::ResponseCode incCounter(Server_Player *player, const QString &name, int delta)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                Command_IncCounter cmd;
                cmd.set_counter_id(c->getId());
                cmd.set_delta(delta);
                ResponseContainer rc(0);
                GameEventStorage ges;
                return player->cmdIncCounter(cmd, rc, ges);
            }
        }
        ADD_FAILURE() << "no counter " << name.toStdString();
        return Response::RespNameNotFound;
    }

    static int pool(const Server_Player *player, const QString &name)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    bool hasReplacementGap(const QString &api) const
    {
        for (const gaplog::GapRecord &g : game->gapRecorder().snapshot().gaps) {
            if (g.code == QLatin1String("refused:replacement") && g.api == api) {
                return true;
            }
        }
        return false;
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

    // Resolving a supported Effect with DamageDone prevention does not block when appliesPrevention is true
    // (effectPreventsDamage applies it), blocks when appliesPrevention is false, and undoing removes the Effect
    // cleanly.
    Server_Card *fxPrevent = put(players[0], QStringLiteral("Test Fx Prevent"), ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], fxPrevent, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(effectsupport::blockingReplacer(server.library, live, rules::ReplacementSpec::DamageEvent, nullptr, {},
                                              {}, false),
              fxPrevent);
    EXPECT_EQ(effectsupport::blockingReplacer(server.library, live, rules::ReplacementSpec::DamageEvent, nullptr, {},
                                              {}, true),
              nullptr);
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());

    // An Effect carrying a counter-amount line outside the battlefield (ActiveZones$ Command) is not applied from an
    // Effect, so a real automated PutCounter resolve must refuse and record a gap instead of silently ignoring it.
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);

    Server_Card *ctrSource = put(players[0], QStringLiteral("Test Fx Counter"), ZoneNames::GRAVE);
    EffectStatic ctrEffect;
    ctrEffect.controllerId = players[0]->getPlayerId();
    ctrEffect.sourcePlayerId = players[0]->getPlayerId();
    ctrEffect.sourceCardId = ctrSource->getId();
    ctrEffect.sourceCard = ctrSource;
    ctrEffect.replacements = {QStringLiteral("PlusCtr")};
    const int ctrEffectId = game->addEffectStatic(ctrEffect);

    const int before = game->gapRecorder().total();
    Server_Card *putCtrSpell = put(players[0], QStringLiteral("Test Put Counter"), ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], putCtrSpell, bear), Response::RespOk);
    GameEventStorage ctrGes;
    EXPECT_EQ(resolve(players[0], putCtrSpell, ctrGes), Response::RespContextError);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 0);
    EXPECT_EQ(game->gapRecorder().total(), before + 1);
    EXPECT_TRUE(hasReplacementGap(QStringLiteral("PutCounter")));
    game->removeEffectStaticById(ctrEffectId);

    // Once the unapplied Effect is removed, automated PutCounter resolves and undoes cleanly.
    GameEventStorage ctrOkGes;
    ASSERT_EQ(resolve(players[0], putCtrSpell, ctrOkGes), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 1);
    GameEventStorage ctrUndoGes;
    ASSERT_EQ(undo(players[0], ctrUndoGes), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 0);

    Server_Card *drawSource = put(players[0], QStringLiteral("Test Fx Draw"), ZoneNames::GRAVE);
    EffectStatic drawEffect;
    drawEffect.controllerId = players[0]->getPlayerId();
    drawEffect.sourcePlayerId = players[0]->getPlayerId();
    drawEffect.sourceCardId = drawSource->getId();
    drawEffect.sourceCard = drawSource;
    drawEffect.replacements = {QStringLiteral("TwiceDraw")};
    const int drawEffectId = game->addEffectStatic(drawEffect);

    // #2512: the draw gate reads an Effect-held Draw line's body from the Effect's own face, so the "draw two
    // instead" line now applies: two cards, no gap, and undo puts them back.
    const int handBefore = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    Server_Card *drawSpell = put(players[0], QStringLiteral("Test Draw One"), ZoneNames::STACK);
    GameEventStorage drawGes;
    ASSERT_EQ(resolve(players[0], drawSpell, drawGes), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore + 2);
    EXPECT_EQ(game->gapRecorder().total(), before + 1);
    GameEventStorage drawEffectUndoGes;
    ASSERT_EQ(undo(players[0], drawEffectUndoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore);
    ASSERT_TRUE(players[0]->getZones().value(ZoneNames::STACK)->getCards().contains(drawSpell));
    // The line is not a once-only one, so neither the draw nor its undo retired the Effect.
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    game->removeEffectStaticById(drawEffectId);

    // Once removed, automated Draw resolves and undoes cleanly.
    GameEventStorage drawOkGes;
    ASSERT_EQ(resolve(players[0], drawSpell, drawOkGes), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore + 1);
    GameEventStorage drawUndoGes;
    ASSERT_EQ(undo(players[0], drawUndoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore);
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

TEST_F(ReplacementGateRetireTest, AutomatedCounterspellRefusesOnCounterReplacerAndAllowsSelfOnly)
{
    startGame();
    Server_Card *blocker = put(players[1], QStringLiteral("Test Counter Blocker"), ZoneNames::TABLE);
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::STACK);
    Server_Card *counter = put(players[0], QStringLiteral("Test Counterspell"), ZoneNames::STACK);
    ASSERT_NE(blocker, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(counter, nullptr);
    ASSERT_EQ(aim(players[0], counter, bear), Response::RespOk);

    const int gapsBefore = game->gapRecorder().total();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], counter, ges), Response::RespContextError);
    EXPECT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::STACK));
    EXPECT_EQ(game->gapRecorder().total(), gapsBefore + 1);
    EXPECT_TRUE(hasReplacementGap(QStringLiteral("Counter")));

    // Move blocker away and place a self-only Counter replacer: countering Test Bear succeeds and undoes cleanly.
    CardToMove move;
    move.set_card_id(blocker->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[1]->moveCard(moveGes, players[1]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[1]->getZones().value(ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    put(players[1], QStringLiteral("Test Self Counter"), ZoneNames::TABLE);

    GameEventStorage okGes;
    ASSERT_EQ(resolve(players[0], counter, okGes), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::GRAVE));
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::STACK));
}

TEST_F(ReplacementGateRetireTest, AutomatedManaEmptyingRefusesAndRecordsGapOnLoseManaReplacer)
{
    startGame();
    game->setActivePhase(3);
    put(players[0], QStringLiteral("Test Lose Mana"), ZoneNames::TABLE);

    // Empty pools do not fire a LoseMana replacement or record a refused:replacement gap on phase transition.
    game->setActivePhase(4);
    EXPECT_FALSE(hasReplacementGap(QStringLiteral("LoseMana")));

    // With mana in pool, emptying is refused and a refused:replacement gap is recorded for LoseMana.
    game->setActivePhase(3);
    ASSERT_EQ(incCounter(players[0], QStringLiteral("g"), 2), Response::RespOk);
    ASSERT_EQ(pool(players[0], QStringLiteral("g")), 2);

    const int beforeNonEmpty = game->gapRecorder().total();
    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 2);
    EXPECT_GT(game->gapRecorder().total(), beforeNonEmpty);
    EXPECT_TRUE(hasReplacementGap(QStringLiteral("LoseMana")));
}

TEST_F(ReplacementGateRetireTest, AutomatedPhaseAndTurnHandlersRefuseAndRecordGapOnRetiredReplacers)
{
    startGame();

    // automated by #1810: a standing upkeep skip is applied by Server_Game::takePhaseSkip and does not block.
    const auto skipLine = [](const char *phase) {
        return rules::BeginPhaseSkip::parse(rules::ScriptAbility::parse(
            QStringLiteral("Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ %1 | Skip$ True")
                .arg(QLatin1String(phase))));
    };
    EXPECT_TRUE(skipLine("Upkeep").supported);
    EXPECT_FALSE(skipLine("NoSuchPhaseAtAll").supported);

    // BeginPhase replacer blocks AddPhase, SkipPhase, autoPassSteps, and queued phase skips.
    Server_Card *beginPhase = put(players[0], QStringLiteral("Test Begin Phase"), ZoneNames::TABLE);
    ASSERT_NE(beginPhase, nullptr);

    const int beforePhase = game->gapRecorder().total();
    Server_Card *addPhase = put(players[0], QStringLiteral("Test Add Phase"), ZoneNames::STACK);
    GameEventStorage apGes;
    EXPECT_EQ(resolve(players[0], addPhase, apGes), Response::RespContextError);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
    EXPECT_EQ(game->gapRecorder().total(), beforePhase + 1);
    EXPECT_TRUE(hasReplacementGap(QStringLiteral("AddPhase")));

    Server_Card *skipPhase = put(players[0], QStringLiteral("Test Skip Phase"), ZoneNames::STACK);
    GameEventStorage spGes;
    EXPECT_EQ(resolve(players[0], skipPhase, spGes), Response::RespContextError);
    EXPECT_EQ(game->getPhaseSkipCount(players[0]->getPlayerId()), 0);
    EXPECT_EQ(game->gapRecorder().total(), beforePhase + 2);
    EXPECT_TRUE(hasReplacementGap(QStringLiteral("SkipPhase")));

    game->addPhaseSkip(players[0]->getPlayerId(), 2, 2, Server_Game::PhaseSkipSpan::NextOne);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 2) << "queued phase skip must not skip when BeginPhase replacer blocks";
    EXPECT_EQ(game->getPhaseSkipCount(players[0]->getPlayerId()), 1);
    EXPECT_TRUE(hasReplacementGap(QStringLiteral("BeginPhase")));

    // Clear the refused spells off the stack and flush pending trigger events so autoPassSteps runs.
    for (Server_Card *leftOnStack : {addPhase, skipPhase}) {
        CardToMove clearMove;
        clearMove.set_card_id(leftOnStack->getId());
        GameEventStorage clearGes;
        ASSERT_EQ(players[0]->moveCard(clearGes, players[0]->getZones().value(ZoneNames::STACK), {&clearMove},
                                       players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    GameEventStorage triggerGes;
    game->offerTriggers(triggerGes);
    const int beforeAutoPass = game->gapRecorder().total();
    GameEventStorage passGes;
    game->autoPassSteps(passGes, true);
    EXPECT_EQ(game->getActivePhase(), 2) << "autoPassSteps must not auto-advance past BeginPhase replacer";
    EXPECT_EQ(game->gapRecorder().total(), beforeAutoPass + 1);

    CardToMove movePhase;
    movePhase.set_card_id(beginPhase->getId());
    GameEventStorage rmPhaseGes;
    ASSERT_EQ(players[0]->moveCard(rmPhaseGes, players[0]->getZones().value(ZoneNames::TABLE), {&movePhase},
                                   players[0]->getZones().value(ZoneNames::EXILE), 0, 0),
              Response::RespOk);

    // BeginTurn replacer blocks AddTurn, SkipTurn, and queued extra turns in nextTurn().
    Server_Card *beginTurn = put(players[0], QStringLiteral("Test Begin Turn"), ZoneNames::TABLE);
    ASSERT_NE(beginTurn, nullptr);

    const int beforeTurn = game->gapRecorder().total();
    Server_Card *addTurn = put(players[0], QStringLiteral("Test Add Turn"), ZoneNames::STACK);
    GameEventStorage atGes;
    EXPECT_EQ(resolve(players[0], addTurn, atGes), Response::RespContextError);
    EXPECT_TRUE(game->getExtraTurnQueue().isEmpty());
    EXPECT_EQ(game->gapRecorder().total(), beforeTurn + 1);
    EXPECT_TRUE(hasReplacementGap(QStringLiteral("AddTurn")));

    Server_Card *skipTurn = put(players[0], QStringLiteral("Test Skip Turn"), ZoneNames::STACK);
    GameEventStorage stGes;
    EXPECT_EQ(resolve(players[0], skipTurn, stGes), Response::RespContextError);
    EXPECT_EQ(game->getTurnsToSkip(players[0]->getPlayerId()), 0);
    EXPECT_EQ(game->gapRecorder().total(), beforeTurn + 2);
    EXPECT_TRUE(hasReplacementGap(QStringLiteral("SkipTurn")));

    const int first = game->getActivePlayer();
    game->addExtraTurns(first, 1);
    game->nextTurn();
    EXPECT_NE(game->getActivePlayer(), first) << "queued extra turn must not automate past BeginTurn replacer";
    EXPECT_EQ(game->getExtraTurnQueue().size(), 1);
    EXPECT_TRUE(hasReplacementGap(QStringLiteral("BeginTurn")));
}

// #4372: a line about one player or one step leaves the others alone. Each test uses a real card's own line.
TEST_F(ReplacementGateRetireTest, ASkippedDrawStepLeavesExtraCombatsAlone)
{
    startGame();
    Server_Player *active = game->getActivePlayer() == players[0]->getPlayerId() ? players[0] : players[1];
    Server_Player *other = active == players[0] ? players[1] : players[0];
    put(other, QStringLiteral("Necropotence"), ZoneNames::TABLE);
    put(active, QStringLiteral("Necropotence"), ZoneNames::TABLE);
    EXPECT_EQ(resolveNamed(active, QStringLiteral("Test Add Phase")), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);
    // An extra beginning phase does contain a draw step.
    EXPECT_NE(resolveNamed(active, QStringLiteral("Test Beginning")), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);
    EXPECT_NE(resolveNamed(active, QStringLiteral("Test Skip Phase")), Response::RespOk);
}

TEST_F(ReplacementGateRetireTest, AnotherPlayersSkippedDrawStepIsNotYours)
{
    startGame();
    Server_Player *active = game->getActivePlayer() == players[0]->getPlayerId() ? players[0] : players[1];
    put(active == players[0] ? players[1] : players[0], QStringLiteral("Necropotence"), ZoneNames::TABLE);
    EXPECT_EQ(resolveNamed(active, QStringLiteral("Test Beginning")), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);
    EXPECT_EQ(resolveNamed(active, QStringLiteral("Test Skip Phase")), Response::RespOk);
}

TEST_F(ReplacementGateRetireTest, ATimeVaultOnlyTouchesItsControllersTurns)
{
    startGame();
    put(players[0], QStringLiteral("Time Vault"), ZoneNames::TABLE);
    EXPECT_NE(resolveNamed(players[0], QStringLiteral("Test Add Turn")), Response::RespOk);
    EXPECT_TRUE(game->getExtraTurnQueue().isEmpty());
    EXPECT_EQ(resolveNamed(players[1], QStringLiteral("Test Add Turn")), Response::RespOk);
    EXPECT_EQ(game->getExtraTurnQueue(), QList<int>{players[1]->getPlayerId()});
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    EXPECT_TRUE(game->getExtraTurnQueue().isEmpty()) << "the other player's extra turn is taken";
    // The extra turn of Time Vault's controller waits: they may skip it.
    game->addExtraTurns(players[0]->getPlayerId(), 1);
    game->nextTurn();
    EXPECT_EQ(game->getExtraTurnQueue().size(), 1);
}

TEST_F(ReplacementGateRetireTest, AnEnduringAngelOnlyGuardsItsControllersLife)
{
    startGame();
    put(players[0], QStringLiteral("Enduring Angel"), ZoneNames::TABLE);
    const int mine = pool(players[0], QStringLiteral("life"));
    const int theirs = pool(players[1], QStringLiteral("life"));
    EXPECT_NE(resolveNamed(players[0], QStringLiteral("Test Drain")), Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("life")), mine);
    EXPECT_EQ(resolveNamed(players[1], QStringLiteral("Test Drain")), Response::RespOk);
    EXPECT_EQ(pool(players[1], QStringLiteral("life")), theirs - 2);
    GameEventStorage ges;
    EXPECT_EQ(undo(players[1], ges), Response::RespOk);
    EXPECT_EQ(pool(players[1], QStringLiteral("life")), theirs);
}

TEST_F(ReplacementGateRetireTest, ADestroyLineLeavesOtherMovesAndOtherCreaturesAlone)
{
    startGame();
    const auto plus = [](Server_Card *card) { EXPECT_TRUE(card->setCounterByType(QStringLiteral("P1P1"), 1)); };
    put(players[0], QStringLiteral("Dr. McCoy, Surly Surgeon"), ZoneNames::TABLE);
    Server_Card *guarded = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *plain = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    plus(guarded);
    plus(theirs);
    EXPECT_NE(resolveNamed(players[1], QStringLiteral("Test Kill"), guarded), Response::RespOk);
    EXPECT_EQ(resolveNamed(players[1], QStringLiteral("Test Kill"), plain), Response::RespOk);
    EXPECT_EQ(resolveNamed(players[0], QStringLiteral("Test Kill"), theirs), Response::RespOk);
    EXPECT_EQ(resolveNamed(players[1], QStringLiteral("Test Banish"), guarded), Response::RespOk);
}

TEST_F(ReplacementGateRetireTest, AMoveLineOnlyTouchesTheCardsItNames)
{
    startGame();
    put(players[0], QStringLiteral("Etching of Kumano"), ZoneNames::TABLE);
    Server_Card *rock = put(players[1], QStringLiteral("Test Rock"), ZoneNames::TABLE);
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    EXPECT_EQ(resolveNamed(players[0], QStringLiteral("Test Kill"), rock), Response::RespOk);
    EXPECT_NE(resolveNamed(players[0], QStringLiteral("Test Kill"), bear), Response::RespOk)
        << "whether this creature was dealt damage by your source isn't known here";
}

TEST_F(ReplacementGateRetireTest, AnEnterLineOnlyTouchesTheCardsItNames)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *rock = put(players[0], QStringLiteral("Test Rock"), ZoneNames::GRAVE);
    put(players[0], QStringLiteral("Kira Nerys, Firebrand"), ZoneNames::TABLE);
    EXPECT_EQ(resolveNamed(players[0], QStringLiteral("Test Rebuild"), rock), Response::RespOk);
    EXPECT_NE(resolveNamed(players[0], QStringLiteral("Test Rebuild"), bear), Response::RespOk);
}

TEST_F(ReplacementGateRetireTest, ACantEnterLineOnlyTouchesTheCardsItNames)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *rock = put(players[0], QStringLiteral("Test Rock"), ZoneNames::GRAVE);
    put(players[1], QStringLiteral("Kunoros, Hound of Athreos"), ZoneNames::TABLE);
    EXPECT_EQ(resolveNamed(players[0], QStringLiteral("Test Rebuild"), rock), Response::RespOk);
    EXPECT_NE(resolveNamed(players[0], QStringLiteral("Test Rebuild"), bear), Response::RespOk);
}

TEST_F(ReplacementGateRetireTest, ExtraTurnSkipLineDropsTheExtraTurn)
{
    // BEGIN-TURN-SKIP: "if a player would begin an extra turn, that player skips that turn instead" is applied by
    // nextTurn() instead of blocking the turn.
    startGame();
    put(players[0], QStringLiteral("Test Extra Turn Skip"), ZoneNames::TABLE);
    const int first = game->getActivePlayer();
    game->addExtraTurns(first, 1);
    ASSERT_EQ(game->getExtraTurnQueue(), QList<int>{first});
    game->nextTurn();
    EXPECT_TRUE(game->getExtraTurnQueue().isEmpty());
    EXPECT_NE(game->getActivePlayer(), first) << "the extra turn is skipped, not taken again";
}

TEST_F(ReplacementGateRetireTest, BattlefieldCounterAmountEffectAppliesAndUndoes)
{
    // A counter-amount line an Effect holds with ActiveZones$ Battlefield is applied by forEachCounterLine, and its
    // use undoes as one unit.
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *source = put(players[0], QStringLiteral("Test Fx Counter Field"), ZoneNames::GRAVE);
    EffectStatic effect;
    effect.controllerId = players[0]->getPlayerId();
    effect.sourcePlayerId = players[0]->getPlayerId();
    effect.sourceCardId = source->getId();
    effect.sourceCard = source;
    effect.replacements = {QStringLiteral("PlusCtr")};
    const int effectId = game->addEffectStatic(effect);

    const int before = game->gapRecorder().total();
    Server_Card *spell = put(players[0], QStringLiteral("Test Put Counter"), ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 2);
    EXPECT_EQ(game->gapRecorder().total(), before);
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 0);
    game->removeEffectStaticById(effectId);
}

/// The signature of the function whose body opens on line @p open of @p lines.
QString signatureAbove(const QStringList &lines, int open)
{
    const auto startsAfter = [](const QString &line) {
        return line.trimmed().isEmpty() || line.endsWith(QLatin1Char(';')) || line.endsWith(QLatin1Char('}')) ||
               line.endsWith(QLatin1Char('{')) || line.endsWith(QLatin1Char(':')) ||
               line.trimmed().startsWith(QLatin1String("//"));
    };
    int first = open - 1;
    while (first > 0 && !startsAfter(lines[first - 1])) {
        --first;
    }
    return lines.mid(first, open - first).join(QLatin1Char(' '));
}

/// The calls that work out how many counters land without a gate of their own, per function ("file|function"). A gate
/// is counterBlocker, counterGate, one of the two helpers around them, or addCounters or applyTurnFaceUpCounters, which
/// ask before they put them; each one answers for one call in its function.
QMap<QString, int> ungatedCounterCalls(const QString &name, const QStringList &lines)
{
    static const QRegularExpression count(QStringLiteral("\\breplaced(Player)?CounterCount\\("));
    static const QRegularExpression gate(
        QStringLiteral("\\b(counterBlocker|counterGate|combatCounterRefusal|counterRefusal|effecthandlers::addCounters|"
                       "effectsupport::applyTurnFaceUpCounters)\\("));
    static const QRegularExpression functionName(QStringLiteral("([\\w:~]+)\\s*\\("));
    const auto endsStatement = [](const QString &line) {
        return line.endsWith(QLatin1Char(';')) || line.endsWith(QLatin1Char('}')) || line.endsWith(QLatin1Char('{'));
    };
    QMap<QString, int> out;
    QString function;
    int counts = 0;
    int gates = 0;
    const auto close = [&]() {
        if (counts > gates) {
            out[name + QLatin1Char('|') + function] += counts - gates;
        }
        counts = gates = 0;
    };
    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines[i];
        // A function's body opens on a line of its own, below its signature.
        if ((line == QLatin1String("{") || line == QLatin1String("    {")) && i > 0 && !endsStatement(lines[i - 1])) {
            const auto named = functionName.match(signatureAbove(lines, i));
            if (named.hasMatch()) {
                close();
                function = named.captured(1);
            }
        }
        if (line.startsWith(QLatin1String("int ")) || line.trimmed().startsWith(QLatin1String("//"))) {
            continue; // the definition itself, or a comment
        }
        counts += line.count(count);
        gates += line.count(gate);
    }
    close();
    return out;
}

/// The direct writes of a card's counters (mutators::setCardCounter / setCardCounterByType, a call of
/// cmdSetCardCounter / cmdIncCardCounter, or the card's own setters) that may raise them, per function
/// ("file|function"). A write whose new number is only worked out with a minus takes counters away, unless what is
/// subtracted can be negative: a recorded change (`delta`), a number read back from a step, or a negated one.
QMap<QString, int> raisingCounterWrites(const QString &name, const QStringList &lines)
{
    static const QRegularExpression write(
        QStringLiteral("\\bmutators::setCardCounter(ByType)?\\(|(->|\\.)(cmd(Set|Inc)CardCounter|setCounter(ByType|"
                       "WithType)?|incrementCounter)\\("));
    static const QRegularExpression functionName(QStringLiteral("([\\w:~]+)\\s*\\("));
    static const QRegularExpression signedPart(QStringLiteral(" - (-|\\(-|[^,;]*(\\bdelta\\b|\\btoInt\\())"));
    const auto endsStatement = [](const QString &line) {
        return line.endsWith(QLatin1Char(';')) || line.endsWith(QLatin1Char('}')) || line.endsWith(QLatin1Char('{'));
    };
    const auto callFrom = [&lines](int i, qsizetype start) {
        QString call = lines[i].mid(start);
        for (int k = i + 1; k < lines.size() && call.count(QLatin1Char('(')) > call.count(QLatin1Char(')')); ++k) {
            call += QLatin1Char(' ') + lines[k].trimmed();
        }
        return call;
    };
    QMap<QString, int> out;
    QString function;
    QString commandValue; // the number the command being filled in asks for
    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines[i];
        if ((line == QLatin1String("{") || line == QLatin1String("    {")) && i > 0 && !endsStatement(lines[i - 1])) {
            const auto named = functionName.match(signatureAbove(lines, i));
            if (named.hasMatch()) { // else a block inside a function
                function = named.captured(1);
                commandValue.clear();
            }
        }
        if (const qsizetype value = line.indexOf(QLatin1String("set_counter_value(")); value >= 0) {
            commandValue = callFrom(i, value);
        }
        const auto found = write.match(line);
        if (!found.hasMatch() || line.trimmed().startsWith(QLatin1String("//"))) {
            continue;
        }
        const QString call =
            found.captured(3).startsWith(QLatin1String("cmd")) ? commandValue : callFrom(i, found.capturedStart());
        if (!call.contains(QLatin1String(" - ")) || call.contains(QLatin1String(" + ")) || call.contains(signedPart)) {
            ++out[name + QLatin1Char('|') + function];
        }
    }
    return out;
}

TEST_F(ReplacementGateRetireTest, EveryCounterCallNeedsItsOwnGate)
{
    const QString text =
        QStringLiteral("void Handler::execute()\n{\n    if (counterBlocker(a)) {\n        return;\n    }\n"
                       "    n = replacedCounterCount(a);\n%1}\n");
    EXPECT_TRUE(ungatedCounterCalls(QStringLiteral("x.cpp"), text.arg(QString()).split(QLatin1Char('\n'))).isEmpty());
    const QMap<QString, int> second =
        ungatedCounterCalls(QStringLiteral("x.cpp"),
                            text.arg(QStringLiteral("    m = replacedCounterCount(b);\n")).split(QLatin1Char('\n')));
    EXPECT_EQ(second, (QMap<QString, int>{{QStringLiteral("x.cpp|Handler::execute"), 1}}));
}

TEST_F(ReplacementGateRetireTest, ACounterWriteIsJudgedByItsOwnFunction)
{
    const auto writes = [](const QByteArray &text) {
        return raisingCounterWrites(QStringLiteral("x.cpp"), QString::fromLatin1(text).split(QLatin1Char('\n')));
    };
    const QByteArray lowers = "void Pay::execute()\n{\n    cmd.set_counter_value(before - paid);\n"
                              "    p->cmdSetCardCounter(cmd, rc, ges);\n}\n";
    EXPECT_TRUE(writes(lowers).isEmpty());
    // The next function hands on a command it got: what that asks for isn't known, so it counts.
    EXPECT_EQ(writes(lowers + "void Other::execute()\n{\n    p->cmdSetCardCounter(cmd, rc, ges);\n}\n"),
              (QMap<QString, int>{{QStringLiteral("x.cpp|Other::execute"), 1}}));
    // Taking away a number that may be negative may raise the counter.
    for (const char *value : {"now - step.delta", "now - steps[i + 3].toInt()", "now - -n", "-delta"}) {
        const QByteArray text = QByteArray("void Undo::undo()\n{\n    card->setCounter(id, ") + value + ");\n}\n";
        EXPECT_EQ(writes(text).size(), 1) << value;
    }
}

TEST_F(ReplacementGateRetireTest, HandlersThatApplyReplacementsMustNotSkipGate)
{
    // S1-I source guard, #4372: one function answers which counter lines touch a placement. Every call that works out
    // how many counters land has a gate in its own function, or is listed here with the place that asks for it. Nothing
    // but the counter and gate parts of effect_support (effect_support_counter_mill.cpp,
    // effect_support_replacement_gates.cpp) ask the general gate about counters or read a counter line themselves.
    // mana_handler.cpp must consult producingReplacer.
    struct Exception
    {
        int calls;
        const char *reason;
    };
    const QMap<QString, Exception> exceptions = {
        {"effect_support_counter_mill.cpp|replacedCounterCount", {1, "one form of it calls the other"}},
        {"effect_support_untap_face_up.cpp|turnFaceUpCounters",
         {1, "applyTurnFaceUpCounters puts them with addCounters"}},
        {"amass_handler.cpp|execute", {2, "plan() asks for the new and for the picked Army"}},
        {"connive_handler.cpp|planDrawStage", {1, "plan() asks before the first stage"}},
        {"connive_handler.cpp|planDiscardStage", {1, "plan() asks before the first stage"}},
        {"copy_permanent_handler.cpp|execute", {1, "plan() asks"}},
        {"each_damage_handler.cpp|plan", {1, "one gate asks for the creature or for the player"}},
        {"empower_handler.cpp|execute", {1, "plan() asks"}},
        {"library_look_handler.cpp|execute", {1, "plan() asks"}},
        {"manifest_handler.cpp|execute", {1, "plan() asks"}},
        {"multiply_counter_handler.cpp|execute", {1, "plan() asks for every kind"}},
        {"proliferate_handler.cpp|addedCounters", {1, "plan() asks for every counter"}},
        {"proliferate_handler.cpp|execute", {1, "plan() asks for every player counter"}},
        {"zone_handler.cpp|effecthandlers::enterCounterCount", {1, "enterCountersRefusal() asks at plan time"}},
        {"link_expand.cpp|expandLink", {1, "only foresees energy for a payment and puts none"}},
        {"resolve_segment.cpp|runResolveSegment", {1, "the token link asks at plan time"}},
    };
    const QString game =
        QDir(repoRoot()).filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game"));
    QDirIterator it(game, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    int scanned = 0;
    QStringList missing;
    QMap<QString, int> ungated;
    while (it.hasNext()) {
        QFile f(it.next());
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << f.fileName().toStdString();
        const QString text = QString::fromUtf8(f.readAll());
        const QString name = QFileInfo(f.fileName()).fileName();
        ++scanned;
        const auto uses = [&text](const char *what) { return text.contains(QLatin1String(what)); };
        ungated.insert(ungatedCounterCalls(name, text.split(QLatin1Char('\n'))));
        const bool counterLineReader = name == QLatin1String("effect_support_counter_mill.cpp") ||
                                       name == QLatin1String("effect_support_replacement_gates.cpp");
        if (!counterLineReader && (uses("AddCounterEvent") || uses("CounterAmountLine"))) {
            missing << name + QStringLiteral(": reads counter lines itself instead of counterBlocker");
        }
        if (name == QLatin1String("mana_handler.cpp") && !uses("producingReplacer")) {
            missing << name + QStringLiteral(" (manareplace::producingReplacer gate missing)");
        }
    }
    for (auto call = ungated.cbegin(); call != ungated.cend(); ++call) {
        if (call.value() != exceptions.value(call.key(), {0, ""}).calls) {
            missing << QStringLiteral("%1: %2 call(s) without counterBlocker / counterGate / addCounters")
                           .arg(call.key())
                           .arg(call.value());
        }
    }
    for (auto known = exceptions.cbegin(); known != exceptions.cend(); ++known) {
        if (!ungated.contains(known.key())) {
            missing << known.key() + QStringLiteral(": listed as an exception, but every call has a gate now");
        }
    }
    EXPECT_GT(scanned, 100);
    EXPECT_TRUE(missing.isEmpty()) << missing.join(QLatin1Char('\n')).toStdString();
}

TEST_F(ReplacementGateRetireTest, ADirectCounterWriteNeedsAReason)
{
    // #4451: a step that puts counters asks counterBlocker and replacedCounterCount, or calls addCounters. A direct
    // write that may raise a number is listed here with why that is right.
    struct Reason
    {
        int writes;
        const char *reason;
    };
    const char *counted = "writes what replacedCounterCount made of it";
    const char *planned = "plan() works out what lands";
    const char *undo = "puts back the number from before";
    const char *offBoard = "the card isn't on the battlefield, and counter lines are about permanents and players";
    const char *marker = "a marker of the server's own, not a counter a line is about";
    const char *byHand = "counters a player sets by hand stay as typed";
    const char *cost = "a loyalty cost, or a cost that takes every counter off";
    const QMap<QString, Reason> reasons = {
        {"effect_support.cpp|addCounters", {2, "the shared path itself"}},
        {"effect_support_counter_mill.cpp|putMinusOneCounters",
         {1, "callers pass what replacedCounterCount made of it"}},
        {"effect_support_card_snapshot.cpp|restoreCardState", {2, undo}},
        {"effect_support_untap_face_up.cpp|undoTurnFaceUpCounters", {1, undo}},
        {"amass_handler.cpp|execute", {2, counted}},
        {"connive_handler.cpp|execute", {1, "the stages before it work out what lands"}},
        {"copy_permanent_handler.cpp|execute", {1, counted}},
        {"counter_defined_handler.cpp|execute", {1, planned}},
        {"counter_pick_handler.cpp|changeCounter", {2, "the callers work out what lands"}},
        {"damage_planner.cpp|applyDamageEvent", {2, counted}},
        {"designation_handler.cpp|execute", {1, marker}},
        {"designation_handler.cpp|undo", {2, undo}},
        {"empower_handler.cpp|execute", {1, counted}},
        {"endure_handler.cpp|execute", {1, planned}},
        {"explore_handler.cpp|execute", {1, planned}},
        {"fight_handler.cpp|putCounters", {1, planned}},
        {"library_look_handler.cpp|execute", {2, "one is counted, the other is for cards in exile"}},
        {"library_look_handler.cpp|undo", {1, undo}},
        {"library_search_handler.cpp|execute", {1, counted}},
        {"manifest_handler.cpp|execute", {1, counted}},
        {"multiply_counter_handler.cpp|execute", {1, counted}},
        {"proliferate_handler.cpp|execute", {1, counted}},
        {"proliferate_handler.cpp|undo", {1, undo}},
        {"replacement_body.cpp|execute", {2, "one is counted, the other is part of a move to exile"}},
        {"ring_tempts_handler.cpp|execute", {1, marker}},
        {"ring_tempts_handler.cpp|undo", {1, undo}},
        {"time_travel_handler.cpp|execute", {1, planned}},
        {"time_travel_handler.cpp|undo", {1, undo}},
        {"zone_handler.cpp|execute", {1, "for a card in exile"}},
        {"zone_handler.cpp|putZoneCounters", {1, offBoard}},
        {"server_abstract_player.cpp|Server_AbstractPlayer::cmdCreateToken", {1, byHand}},
        {"server_abstract_player.cpp|Server_AbstractPlayer::cmdSetCardCounter", {2, byHand}},
        {"server_abstract_player.cpp|Server_AbstractPlayer::cmdIncCardCounter", {1, byHand}},
        {"server_abstract_player.cpp|Server_AbstractPlayer::processMoveCard",
         {2, "keeps the counters a card moves with"}},
        {"resolve_segment_support.cpp|moveSpellOffStack", {1, offBoard}},
        {"resolve_segment.cpp|runResolveSegment",
         {4, "three are counted when planned, one is for a card in another zone"}},
        {"resolve_undo.cpp|CardEffectResolver::undo", {2, undo}},
        {"server_combat.cpp|CombatResolver::deal", {2, counted}},
        {"server_combat.cpp|CombatResolver::undo", {1, undo}},
        {"server_etb_counters.cpp|applyEtbCounters", {1, "Phyrexian mana lowers the loyalty"}},
        {"server_game.cpp|Server_Game::answerOpeningHand", {1, "before the first turn no counter line is in play"}},
        {"server_mana.cpp|CostPayer::pay", {2, cost}},
        {"server_mana.cpp|ManaTapper::apply", {1, cost}},
        {"server_mana.cpp|ManaTapper::undo", {4, undo}},
        {"server_mutators.cpp|setCardCounter", {2, "the write every mutator call ends in"}},
    };
    const QString game =
        QDir(repoRoot()).filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game"));
    QDirIterator it(game, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    QMap<QString, int> writes;
    while (it.hasNext()) {
        QFile f(it.next());
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << f.fileName().toStdString();
        writes.insert(raisingCounterWrites(QFileInfo(f.fileName()).fileName(),
                                           QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'))));
    }
    QStringList wrong;
    for (auto write = writes.cbegin(); write != writes.cend(); ++write) {
        if (write.value() != reasons.value(write.key(), {0, ""}).writes) {
            wrong << QStringLiteral("%1: %2 direct write(s) that may raise a counter")
                         .arg(write.key())
                         .arg(write.value());
        }
    }
    for (auto known = reasons.cbegin(); known != reasons.cend(); ++known) {
        if (!writes.contains(known.key())) {
            wrong << known.key() + QStringLiteral(": listed, but it writes no counter any more");
        }
    }
    EXPECT_TRUE(wrong.isEmpty()) << wrong.join(QLatin1Char('\n')).toStdString();
}

TEST_F(ReplacementGateRetireTest, OnlyTheMatcherReadsWhereAStaticWorks)
{
    // #4372: `EffectZone$` can be a list or `All`. rules::effectZoneNames and LineFilters::staticWorksIn read it. A
    // server file that reads the words itself is listed here with how often and why.
    const QMap<QString, int> reasons = {
        // An optional cost without the word works everywhere when it is the spell's own; a mana restriction hands the
        // word to SpendSourceRule, which judges it.
        {"server_mana.cpp", 2},
    };
    const QString game =
        QDir(repoRoot()).filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game"));
    static const QRegularExpression read(QStringLiteral("\\bparam\\(\\s*QStringLiteral\\(\"EffectZone\"\\)"));
    QDirIterator it(game, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    QMap<QString, int> reads;
    while (it.hasNext()) {
        QFile f(it.next());
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << f.fileName().toStdString();
        if (const int n = int(QString::fromUtf8(f.readAll()).count(read)); n > 0) {
            reads.insert(QFileInfo(f.fileName()).fileName(), n);
        }
    }
    for (auto file = reads.cbegin(); file != reads.cend(); ++file) {
        EXPECT_EQ(file.value(), reasons.value(file.key())) << file.key().toStdString();
    }
    EXPECT_EQ(reads.keys(), reasons.keys());
}

TEST_F(ReplacementGateRetireTest, CombatAndRedirectDamageOnlyMutateFromTheDamagePlanner)
{
    // #4370: combat damage and redirected damage must not call changeLife, setCardDamage or noteTriggerEvent for
    // damage themselves: they build a damage event through the shared DamagePlanner. The remaining calls in those
    // files are non-damage replacement bodies (GainLife and HealDamage).
    const auto linesWith = [&](const QString &relative, const QString &needle) {
        QFile file(QDir(repoRoot()).filePath(relative));
        EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << file.fileName().toStdString();
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        QStringList out;
        for (const QString &line : lines) {
            if (line.contains(needle) && !line.trimmed().startsWith(QLatin1String("//"))) {
                out << line.trimmed();
            }
        }
        return out;
    };
    const QString combat =
        QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game/server_combat.cpp");
    const QString redirect =
        QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game/effects/replacement_body.cpp");
    const QString planner =
        QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game/effects/damage_planner.cpp");

    EXPECT_TRUE(linesWith(combat, QStringLiteral("setCardDamage")).isEmpty());
    EXPECT_TRUE(linesWith(combat, QStringLiteral("noteTriggerEvent")).isEmpty());
    EXPECT_EQ(linesWith(combat, QStringLiteral("mutators::changeLife")),
              (QStringList{QStringLiteral("mutators::changeLife(p, ges, body.amount, &record.steps);")}));
    EXPECT_TRUE(linesWith(redirect, QStringLiteral("noteTriggerEvent")).isEmpty());
    EXPECT_EQ(linesWith(redirect, QStringLiteral("mutators::setCardDamage")),
              (QStringList{QStringLiteral("if (mutators::setCardDamage(controller, ges, card->getId(), 0, &step) =="
                                          " Response::RespOk && step.delta != 0) {")}));
    EXPECT_EQ(linesWith(redirect, QStringLiteral("mutators::changeLife")),
              (QStringList{QStringLiteral("mutators::changeLife(p, ges, amount, &undoSteps);")}));
    EXPECT_FALSE(linesWith(planner, QStringLiteral("setCardDamage")).isEmpty());
    EXPECT_FALSE(linesWith(planner, QStringLiteral("noteTriggerEvent")).isEmpty());
}

} // namespace
