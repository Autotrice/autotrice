/** @file t8_947_breena_attacked_target_life_comparison_test.cpp
 *  @brief t8-947: Breena's AttackedTarget$ Opponent.lifeGTX and the attacked-player life condition. Uses made-up
 * scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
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

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Picks the lowest candidate, as the server's Fisher-Yates shuffle calls rand(start, i).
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

// Breena, the Demagogue: the trigger fires for an attacked opponent with more life than the lowest opponent.
const char *kBreena =
    "Name:Test Breena\nManaCost:1 W B\nTypes:Legendary Creature Bird Warlock\nPT:1/3\n"
    "T:Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeGTX | Execute$ TrigDraw | TriggerZones$ "
    "Battlefield\n"
    "SVar:TrigDraw:DB$ Draw | Defined$ TriggeredAttackingPlayer | SubAbility$ DBPutCounter | ConditionCheckSVar$ "
    "PlayerCountDefinedTriggeredAttackedTarget$HasPropertylifeGTX\n"
    "SVar:DBPutCounter:DB$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 2 | "
    "ConditionCheckSVar$ PlayerCountDefinedTriggeredAttackedTarget$HasPropertylifeGTX\n"
    "SVar:X:PlayerCountOpponents$LowestLifeTotal\n";

const char *kScripts[][2] = {
    {"breena", kBreena},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nManaCost:2\nTypes:Planeswalker Test\nLoyalty:3\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
};

class T8947Base : public ::testing::Test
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

    static std::string makeDeck()
    {
        DeckList deck;
        for (int i = 0; i < 6; ++i) {
            deck.addCard("Test Bolt", "main");
        }
        deck.addCard("Test Breena", "main");
        deck.addCard("Test Walker", "main");
        for (int i = 0; i < 28; ++i) {
            deck.addCard("Test Bear", "main");
        }
        return deck.writeToString_Native().toStdString();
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static QString refusal(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

} // namespace

// ---- t8-947: Breena's AttackedTarget$ Opponent.lifeGTX and the life condition read from the trigger event ----

namespace
{
bool allSupported(const rules::FaceSupport &s, QString *why = nullptr)
{
    bool ok = !s.abilities.isEmpty();
    for (const auto &a : s.abilities) {
        ok = ok && a.supported;
        if (why && !a.supported) {
            *why += a.source + " " + a.reasons.join(", ") + "; ";
        }
    }
    return ok;
}
} // namespace

TEST_F(T8947Base, BreenaShapeIsSupported)
{
    QString why;
    EXPECT_TRUE(
        allSupported(rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kBreena)).faces[0]), &why))
        << why.toStdString();
}

TEST_F(T8947Base, BreenaWithoutTheLowestLifeSVarStaysRefused)
{
    QString text = QString::fromLatin1(kBreena);
    text.remove(QStringLiteral("SVar:X:PlayerCountOpponents$LowestLifeTotal\n"));
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
}

class T8947BreenaTest : public T8947Base
{
protected:
    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmAttackers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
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

    static void setLife(Server_Player *player, int life)
    {
        ASSERT_TRUE(player->getCounters().value(0)->setCount(life));
    }

    static int counters(const Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }

    /// Player @p attackerIndex attacks player @p defenderIndex with a bear; A holds Breena and a bear.
    /// Returns the offers A has after the declaration.
    QList<Server_Card *> attack(int attackerIndex, int defenderIndex, Server_Card *&attackerBear, int defenderCard = -1)
    {
        game->setActivePlayer(players[attackerIndex]->getPlayerId());
        game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
        attackerBear = put(players[attackerIndex], "Test Bear");
        if (!attackerBear) {
            return {};
        }
        attackerBear->setPT("2/2");
        EXPECT_EQ(declare(players[attackerIndex], attackerBear, players[defenderIndex]->getPlayerId(), defenderCard),
                  Response::RespOk);
        EXPECT_EQ(confirmAttackers(players[attackerIndex]), Response::RespOk);
        return offers(players[0]);
    }
};

/// No card of A's two-counter outcome: no counters on Breena or any bear, no card drawn by the attacker.
#define EXPECT_NOTHING_HAPPENED(breena, bear, attacker, handBefore)                                                    \
    do {                                                                                                               \
        EXPECT_EQ(counters(breena), 0);                                                                                \
        EXPECT_EQ(counters(bear), 0);                                                                                  \
        EXPECT_EQ(static_cast<int>(zone(attacker, ZoneNames::HAND)->getCards().size()), handBefore);                   \
    } while (false)

// B (20) attacks C (10, the lowest): C does not have more life than another opponent, so nothing happens.
TEST_F(T8947BreenaTest, AttackingTheLowestLifeOpponentDoesNothing)
{
    startGame();
    Server_Card *breena = put(players[0], "Test Breena");
    setLife(players[1], 20);
    setLife(players[2], 10);
    const int handBefore = static_cast<int>(zone(players[1], ZoneNames::HAND)->getCards().size());
    Server_Card *bear = nullptr;
    EXPECT_TRUE(attack(1, 2, bear).isEmpty());
    EXPECT_NOTHING_HAPPENED(breena, bear, players[1], handBefore);
}

// C (10) attacks B (20, more than the lowest): C draws a card and A puts two +1/+1 counters on a creature.
TEST_F(T8947BreenaTest, AttackingAHigherLifeOpponentDrawsAndPutsCounters)
{
    startGame();
    Server_Card *breena = put(players[0], "Test Breena");
    ASSERT_NE(breena, nullptr);
    setLife(players[1], 20);
    setLife(players[2], 10);
    Server_Card *bear = nullptr;
    const QList<Server_Card *> found = attack(2, 1, bear);
    ASSERT_EQ(static_cast<int>(found.size()), 1) << "offers for A";
    const int handBefore = static_cast<int>(zone(players[2], ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], found.first(), ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the resolution finished without a prompt";
    EXPECT_EQ(static_cast<int>(zone(players[2], ZoneNames::HAND)->getCards().size()), handBefore + 1);
    EXPECT_EQ(counters(breena), 2) << "two counters on the chosen creature (Breena)";
    EXPECT_EQ(counters(bear), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_NOTHING_HAPPENED(breena, bear, players[2], handBefore);
}

// Equal life totals: nobody has more life than another opponent, so nothing happens.
TEST_F(T8947BreenaTest, EqualLifeTotalsDoNothing)
{
    startGame();
    Server_Card *breena = put(players[0], "Test Breena");
    setLife(players[1], 15);
    setLife(players[2], 15);
    const int handBefore = static_cast<int>(zone(players[2], ZoneNames::HAND)->getCards().size());
    Server_Card *bear = nullptr;
    EXPECT_TRUE(attack(2, 1, bear).isEmpty());
    EXPECT_NOTHING_HAPPENED(breena, bear, players[2], handBefore);
}

// Attacking a planeswalker its controller owns does not fire, even when that player has more life than the lowest.
TEST_F(T8947BreenaTest, AttackingAPlaneswalkerDoesNotFire)
{
    startGame();
    Server_Card *breena = put(players[0], "Test Breena");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_NE(walker, nullptr);
    setLife(players[1], 20);
    setLife(players[2], 10);
    const int handBefore = static_cast<int>(zone(players[2], ZoneNames::HAND)->getCards().size());
    Server_Card *bear = nullptr;
    EXPECT_TRUE(attack(2, 1, bear, walker->getId()).isEmpty());
    EXPECT_NOTHING_HAPPENED(breena, bear, players[2], handBefore);
}

// The attacked player's life is judged again when the trigger resolves: it fell to the lowest in response.
TEST_F(T8947BreenaTest, LifeLostBeforeResolutionSkipsTheDrawAndTheCounters)
{
    startGame();
    Server_Card *breena = put(players[0], "Test Breena");
    setLife(players[1], 20);
    setLife(players[2], 10);
    Server_Card *bear = nullptr;
    const QList<Server_Card *> found = attack(2, 1, bear);
    ASSERT_EQ(static_cast<int>(found.size()), 1);
    const int handBefore = static_cast<int>(zone(players[2], ZoneNames::HAND)->getCards().size());
    setLife(players[1], 10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], found.first(), ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NOTHING_HAPPENED(breena, bear, players[2], handBefore);
}

// Breena's controller attacking a higher-life opponent counts too ("a player attacks"): A draws and A gets counters.
TEST_F(T8947BreenaTest, TheControllerAttackingAHigherLifeOpponentAlsoFires)
{
    startGame();
    Server_Card *breena = put(players[0], "Test Breena");
    ASSERT_NE(breena, nullptr);
    setLife(players[1], 20);
    setLife(players[2], 10);
    Server_Card *bear = nullptr;
    const QList<Server_Card *> found = attack(0, 1, bear);
    ASSERT_EQ(static_cast<int>(found.size()), 1);
    const int handBefore = static_cast<int>(zone(players[0], ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], found.first(), ges), Response::RespOk) << refusal(ges).toStdString();
    // A has Breena and a bear, so A is asked which creature gets the counters: pick Breena.
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "A chooses the creature";
    int pick = -1;
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].cardId == breena->getId()) {
            pick = i;
        }
    }
    ASSERT_GE(pick, 0);
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    answer.add_option(unsigned(pick));
    ResponseContainer answerRc(0);
    GameEventStorage answered;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, answerRc, answered), Response::RespOk);
    EXPECT_EQ(static_cast<int>(zone(players[0], ZoneNames::HAND)->getCards().size()), handBefore + 1);
    EXPECT_EQ(counters(breena), 2);
    EXPECT_EQ(counters(bear), 0);
}

// An earlier link that changes life makes the later life condition unstable: stays refused.
TEST_F(T8947BreenaTest, AnEarlierLifeChangeStaysRefused)
{
    QString text = QString::fromLatin1(kBreena);
    text.replace(QStringLiteral("DB$ Draw | Defined$ TriggeredAttackingPlayer"),
                 QStringLiteral("DB$ GainLife | Defined$ TriggeredAttackingPlayer | LifeAmount$ 1"));
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
}

// A `Count$` operand the server cannot evaluate keeps the card refused.
TEST_F(T8947BreenaTest, AnUnsupportedOperandStaysRefused)
{
    QString text = QString::fromLatin1(kBreena);
    text.replace(QStringLiteral("SVar:X:PlayerCountOpponents$LowestLifeTotal"),
                 QStringLiteral("SVar:X:Count$SomethingUnheardOf"));
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
}

// The same live-read condition under Mode$ Attacks (its life link is Attacked$) stays refused.
TEST_F(T8947BreenaTest, TheConditionUnderModeAttacksStaysRefused)
{
    QString text = QString::fromLatin1(kBreena);
    text.replace(QStringLiteral("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeGTX"),
                 QStringLiteral("Mode$ Attacks | ValidCard$ Creature | Attacked$ Opponent"));
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
}

// Mode$ Attacks with a life comparison in Attacked$ is refused too: that filter is AttackersDeclared only.
TEST_F(T8947BreenaTest, ALifeComparisonInAttackedUnderModeAttacksStaysRefused)
{
    QString text = QString::fromLatin1(kBreena);
    text.replace(QStringLiteral("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeGTX"),
                 QStringLiteral("Mode$ Attacks | ValidCard$ Creature | Attacked$ Opponent.lifeGTX"));
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
}

// AttackersDeclared whose AttackedTarget carries no life comparison does not earn the live read.
TEST_F(T8947BreenaTest, TheConditionWithANonLifeAttackedTargetStaysRefused)
{
    QString text = QString::fromLatin1(kBreena);
    text.replace(QStringLiteral("AttackedTarget$ Opponent.lifeGTX"), QStringLiteral("AttackedTarget$ Player"));
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
    text = QString::fromLatin1(kBreena);
    text.replace(QStringLiteral("AttackedTarget$ Opponent.lifeGTX"), QStringLiteral("AttackedTarget$ Opponent"));
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
}

// A numeric operand and the EQ / NE operators are not part of the supported life comparison.
TEST_F(T8947BreenaTest, NumericOperandsAndEqualityOperatorsStayRefused)
{
    for (const char *form : {"Opponent.lifeGT3", "Opponent.lifeEQX", "Opponent.lifeNEX", "You.lifeLE3"}) {
        QString text = QString::fromLatin1(kBreena);
        text.replace(QStringLiteral("AttackedTarget$ Opponent.lifeGTX"),
                     QStringLiteral("AttackedTarget$ ") + QString::fromLatin1(form));
        EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0]))) << form;
    }
}

// A live-read condition that is not the attacked-player life comparison stays refused after an earlier link.
TEST_F(T8947BreenaTest, AnotherLiveReadConditionStaysRefused)
{
    QString text = QString::fromLatin1(kBreena);
    text.replace(QStringLiteral("DBPutCounter:DB$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | "
                                "CounterNum$ 2 | ConditionCheckSVar$ PlayerCountDefinedTriggeredAttackedTarget$"
                                "HasPropertylifeGTX"),
                 QStringLiteral("DBPutCounter:DB$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | "
                                "CounterNum$ 2 | ConditionCheckSVar$ Count$YourHandSize"));
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
}

// The live read belongs to this trigger's own comparison: a condition on a different life property stays refused.
TEST_F(T8947BreenaTest, AConditionOnAnotherLifeComparisonStaysRefused)
{
    QString text = QString::fromLatin1(kBreena);
    text.replace(QStringLiteral("ConditionCheckSVar$ PlayerCountDefinedTriggeredAttackedTarget$HasPropertylifeGTX"),
                 QStringLiteral("ConditionCheckSVar$ PlayerCountDefinedTriggeredAttackedTarget$HasPropertylifeLTX"));
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
    text = QString::fromLatin1(kBreena);
    text.replace(QStringLiteral("ConditionCheckSVar$ PlayerCountDefinedTriggeredAttackedTarget$HasPropertylifeGTX"),
                 QStringLiteral("ConditionCheckSVar$ PlayerCountDefinedTriggeredAttackedTarget$HasPropertylifeGTY"));
    text += QStringLiteral("\nSVar:Y:PlayerCountOpponents$LowestLifeTotal");
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
}

// Breena leaves play with the trigger on the stack: the attacked player's life is still higher, and the draw and
// counters still happen (the counters go on the remaining creature).
TEST_F(T8947BreenaTest, BreenaLeavingPlayInResponseStillResolves)
{
    startGame();
    Server_Card *breena = put(players[0], "Test Breena");
    ASSERT_NE(breena, nullptr);
    setLife(players[1], 20);
    setLife(players[2], 10);
    Server_Card *bear = nullptr;
    const QList<Server_Card *> found = attack(2, 1, bear);
    ASSERT_EQ(static_cast<int>(found.size()), 1);
    Server_Card *other = put(players[0], "Test Bear");
    ASSERT_NE(other, nullptr);
    CardToMove move;
    move.set_card_id(breena->getId());
    GameEventStorage leave;
    ASSERT_EQ(players[0]->moveCard(leave, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    const int handBefore = static_cast<int>(zone(players[2], ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], found.first(), ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(static_cast<int>(zone(players[2], ZoneNames::HAND)->getCards().size()), handBefore + 1);
    EXPECT_EQ(counters(other), 2) << "the counters go on the remaining creature";
}

// Two attackers on the same player make one trigger (one attacked target): one draw, not two.
TEST_F(T8947BreenaTest, TwoAttackersOnOnePlayerMakeOneOffer)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Breena"), nullptr);
    setLife(players[1], 20);
    setLife(players[2], 10);
    game->setActivePlayer(players[2]->getPlayerId());
    game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
    for (int i = 0; i < 2; ++i) {
        Server_Card *attacker = put(players[2], "Test Bear");
        ASSERT_NE(attacker, nullptr);
        EXPECT_EQ(declare(players[2], attacker, players[1]->getPlayerId()), Response::RespOk);
    }
    EXPECT_EQ(confirmAttackers(players[2]), Response::RespOk);
    const QList<Server_Card *> found = offers(players[0]);
    ASSERT_EQ(static_cast<int>(found.size()), 1);
    const int handBefore = static_cast<int>(zone(players[2], ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], found.first(), ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(static_cast<int>(zone(players[2], ZoneNames::HAND)->getCards().size()), handBefore + 1);
}
