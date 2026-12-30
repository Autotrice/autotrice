/** @file condition_check_svar_rest_test.cpp
 *  @brief H4a: ConditionCheckSVar (123 cards): H4a: ConditionCheckSVar (123 cards)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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

/// One made-up sorcery per effect form, in a Yes (the SVar compares true) and a No (it compares false) variant.
struct Form
{
    const char *id;
    const char *line;  ///< the A: ability without the condition
    const char *extra; ///< SVars the line names
};

const Form kForms[] = {
    {"Scry", "SP$ Scry | ScryNum$ 1", ""},
    {"Zone", "SP$ ChangeZoneAll | Origin$ Battlefield | Destination$ Hand | ChangeType$ Creature", ""},
    {"Imm", "SP$ ImmediateTrigger | Execute$ DBDraw", "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"Each", "SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDraw",
     "SVar:DBDraw:DB$ Draw | Defined$ Player.IsRemembered | NumCards$ 1\n"},
    {"Choice", "SP$ GenericChoice | Choices$ DBA,DBB | Defined$ You",
     "SVar:DBA:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw.\nSVar:DBB:DB$ GainLife | LifeAmount$ 1 | "
     "SpellDescription$ Gain.\n"},
    {"Dig", "SP$ Dig | DigNum$ 2 | ChangeNum$ 1 | DestinationZone$ Hand", ""},
    {"Effect", "SP$ Effect | StaticAbilities$ STNod", "SVar:STNod:Mode$ CantPreventDamage\n"},
};

QString scriptFor(const Form &form, bool yes, const QString &condition = QStringLiteral("GE1"))
{
    return QStringLiteral("Name:Test %1 %2\nManaCost:1\nTypes:Sorcery\nA:%3 | ConditionCheckSVar$ X | "
                          "ConditionSVarCompare$ %4\nSVar:X:Number$%5\n%6")
        .arg(QString::fromLatin1(form.id), yes ? QStringLiteral("Yes") : QStringLiteral("No"),
             QString::fromLatin1(form.line), condition, yes ? QStringLiteral("1") : QStringLiteral("0"),
             QString::fromLatin1(form.extra));
}

std::string makeDeck()
{
    DeckList deck;
    for (const Form &form : kForms) {
        for (bool yes : {true, false}) {
            deck.addCard(QStringLiteral("Test %1 %2")
                             .arg(QString::fromLatin1(form.id), yes ? QStringLiteral("Yes") : QStringLiteral("No")),
                         "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ConditionCheckSvarRestTest : public ::testing::Test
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
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        for (const Form &form : kForms) {
            for (bool yes : {true, false}) {
                server.library.addScript(QString::fromLatin1(form.id) + (yes ? "yes" : "no"), scriptFor(form, yes));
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    /// Puts the named spell on the stack and resolves it for player 0.
    Server_Card *cast(const QString &name, GameEventStorage &ges)
    {
        Server_Card *onStack = put(players[0], name, ZoneNames::STACK);
        const Response::ResponseCode code = resolve(players[0], onStack, ges);
        EXPECT_EQ(code, Response::RespOk) << name.toStdString() << ": " << noticeText(ges).toStdString();
        return onStack;
    }
};

rules::FaceSupport supportOf(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    return rules::checkSupport(script.faces.first());
}

bool supported(const QString &text)
{
    const rules::FaceSupport support = supportOf(text);
    return !support.abilities.isEmpty() && support.abilities.first().supported;
}

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport support = supportOf(text);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

// --- rules side ----------------------------------------------------------------------------------------------

TEST(ConditionCheckSvarRestSupport, EveryFormWithAConditionIsSupported)
{
    for (const Form &form : kForms) {
        for (bool yes : {true, false}) {
            EXPECT_TRUE(supported(scriptFor(form, yes)))
                << form.id << ": " << reasonsOf(scriptFor(form, yes)).join(",").toStdString();
        }
    }
}

TEST(ConditionCheckSvarRestSupport, UnreadableConditionsStayRefused)
{
    for (const Form &form : kForms) {
        // A compare the reader cannot parse, and an SVar nothing can count.
        EXPECT_FALSE(supported(scriptFor(form, true, QStringLiteral("Bogus")))) << form.id;
        QString unreadable = scriptFor(form, true);
        unreadable.replace(QStringLiteral("SVar:X:Number$1"), QStringLiteral("SVar:X:Madeup$Thing"));
        EXPECT_FALSE(supported(unreadable)) << form.id;
    }
}

TEST(ConditionCheckSvarRestSupport, OptionalBesideTheConditionStaysRefused)
{
    // A Dig's "may" is its own pick, asked after the gate (automated by #1871).
    QString text = scriptFor(kForms[5], true); // Dig
    text.replace(QStringLiteral("| ConditionCheckSVar$"), QStringLiteral("| Optional$ True | ConditionCheckSVar$"));
    EXPECT_TRUE(supported(text)) << reasonsOf(text).join(",").toStdString();
    QString choice = scriptFor(kForms[4], true);
    choice.replace(QStringLiteral("| ConditionCheckSVar$"), QStringLiteral("| Optional$ True | ConditionCheckSVar$"));
    EXPECT_FALSE(supported(choice));
}

TEST(ConditionCheckSvarRestSupport, SplicersReadTheBoardOnly)
{
    // A RepeatEach / GenericChoice measures its condition before any event, target or remembered card exists.
    for (const Form *form : {&kForms[3], &kForms[4]}) {
        QString text = scriptFor(*form, true);
        text.replace(QStringLiteral("SVar:X:Number$1"), QStringLiteral("SVar:X:TriggerCount$Amount"));
        EXPECT_FALSE(supported(text)) << form->id;
    }
}

TEST(ConditionCheckSvarRestSupport, ACastFixedCountStandsAfterAnEarlierLink)
{
    // P6a: the paid X and an optional additional cost's answer are fixed when the spell was cast, so no link of the
    // resolve can change them (an earlier Draw writes the hand and the library, not these).
    for (const char *count : {"Count$xPaid", "Count$OptionalGenericCostPaid.1.0"}) {
        rules::CardFace face;
        face.svars.insert("Gate", "DB$ Dig | DigNum$ 1 | ChangeNum$ 1 | DestinationZone$ Hand | "
                                  "ConditionCheckSVar$ X | ConditionSVarCompare$ GE1");
        face.svars.insert("X", QString::fromLatin1(count));
        EXPECT_EQ(
            rules::checkAbilityChain(face, rules::ScriptAbility::parse("DB$ Draw | NumCards$ 1 | SubAbility$ Gate")),
            QStringList{})
            << count;
    }
}

// --- server side ---------------------------------------------------------------------------------------------

TEST_F(ConditionCheckSvarRestTest, ChangeZoneAllRunsOnlyWhenTheConditionHolds)
{
    startGame();
    put(players[0], "Test Bear");
    GameEventStorage ges;
    cast("Test Zone No", ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    cast("Test Zone Yes", ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
}

TEST_F(ConditionCheckSvarRestTest, ChangeZoneAllUndoesAsOneUnit)
{
    startGame();
    put(players[0], "Test Bear");
    GameEventStorage ges;
    cast("Test Zone Yes", ges);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    GameEventStorage undoGes;
    EXPECT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ConditionCheckSvarRestTest, ImmediateTriggerRunsOnlyWhenTheConditionHolds)
{
    startGame();
    GameEventStorage noGes;
    cast("Test Imm No", noGes);
    GameEventStorage yesGes;
    cast("Test Imm Yes", yesGes);
    // The false spell resolves and does nothing; the true one runs its trigger, which logs more events.
    EXPECT_GT(yesGes.getGameEventList().size(), noGes.getGameEventList().size());
}

TEST_F(ConditionCheckSvarRestTest, RepeatEachRunsOnlyWhenTheConditionHolds)
{
    startGame();
    GameEventStorage ges;
    const int before = handSize(players[1]);
    cast("Test Each No", ges);
    EXPECT_EQ(handSize(players[1]), before);
    cast("Test Each Yes", ges);
    EXPECT_EQ(handSize(players[1]), before + 1);
}

TEST_F(ConditionCheckSvarRestTest, ScryAsksOnlyWhenTheConditionHolds)
{
    startGame();
    GameEventStorage ges;
    cast("Test Scry No", ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    cast("Test Scry Yes", ges);
    EXPECT_NE(game->getPendingResolve(), nullptr);
}

TEST_F(ConditionCheckSvarRestTest, GenericChoiceAsksOnlyWhenTheConditionHolds)
{
    startGame();
    GameEventStorage ges;
    cast("Test Choice No", ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    cast("Test Choice Yes", ges);
    EXPECT_NE(game->getPendingResolve(), nullptr);
}

TEST_F(ConditionCheckSvarRestTest, DigAsksOnlyWhenTheConditionHolds)
{
    startGame();
    GameEventStorage ges;
    cast("Test Dig No", ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    cast("Test Dig Yes", ges);
    EXPECT_NE(game->getPendingResolve(), nullptr);
}

TEST_F(ConditionCheckSvarRestTest, EffectResolvesWithoutARefusal)
{
    startGame();
    GameEventStorage ges;
    cast("Test Effect No", ges);
    EXPECT_TRUE(noticeText(ges).isEmpty() || !noticeText(ges).contains("by hand")) << noticeText(ges).toStdString();
    cast("Test Effect Yes", ges);
    EXPECT_FALSE(noticeText(ges).contains("by hand")) << noticeText(ges).toStdString();
}

TEST_F(ConditionCheckSvarRestTest, AutomationOffLeavesTheBoardAlone)
{
    startGame(false, false);
    put(players[0], "Test Bear");
    GameEventStorage ges;
    Server_Card *onStack = put(players[0], "Test Zone Yes", ZoneNames::STACK);
    EXPECT_NE(resolve(players[0], onStack, ges), Response::RespOk)
        << "automation off: the spell is left to the players";
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

} // namespace
