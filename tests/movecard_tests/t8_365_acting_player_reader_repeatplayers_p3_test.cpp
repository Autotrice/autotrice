/** @file t8_365_acting_player_reader_repeatplayers_p3_test.cpp
 *  @brief RepeatEach RepeatPlayers$ read through PlayerSpec: the targeted-player forms. Scripts are the Forge
 *         lines of the cards named in each test.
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

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"duel", "Name:Test Duel\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBRepeat\n"
             "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ TargetedAndYou | RepeatSubAbility$ DBLose\n"
             "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 2\n"},
    {"alone", "Name:Test Alone\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBRepeat\n"
              "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Targeted | RepeatSubAbility$ DBLose\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 3\n"},
    {"owner", "Name:Test Owner\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBRepeat\n"
              "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ TargetedController | RepeatSubAbility$ DBLose\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Duel", "Test Alone", "Test Owner", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TargetedPassTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    QList<int> lifeOrder; ///< the players whose life changed in the last resolve, in event order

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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

    int life(int seat) const
    {
        return players[seat]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// Casts @p name from seat 0 at a player (@p seat) or a creature, resolves it.
    void castAt(const QString &name, int seat, Server_Card *creature = nullptr)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[seat]->getPlayerId());
        if (creature) {
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(creature->getId());
        }
        ResponseContainer arc(0);
        GameEventStorage aes;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, arc, aes), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        lifeOrder.clear();
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_SetCounter::ext) &&
                item->getGameEvent().GetExtension(Event_SetCounter::ext).counter_id() ==
                    Server_Player::LIFE_COUNTER_ID) {
                lifeOrder.append(item->getGameEvent().player_id());
            }
        }
    }

    void undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdUndoResolve(cmd, rc, ges), Response::RespOk);
    }
};

QStringList faceReasons(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Sorcery\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool raisesRepeatPlayers(const QStringList &reasons)
{
    for (const QString &r : reasons) {
        if (r.startsWith(QLatin1String("param:RepeatEach.RepeatPlayers"))) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_F(TargetedPassTest, TargetedAndYouRunsOnePassForTheTargetAndTheCasterAndUndoesAsOne)
{
    startGame();
    castAt("Test Duel", 1);
    EXPECT_EQ(life(0), 38);
    EXPECT_EQ(life(1), 38);
    EXPECT_EQ(life(2), 40);
    undo();
    EXPECT_EQ(life(0), 40);
    EXPECT_EQ(life(1), 40);
    EXPECT_EQ(life(2), 40);
}

TEST_F(TargetedPassTest, TargetedRunsOnePassForTheTargetedPlayerOnly)
{
    startGame();
    castAt("Test Alone", 2);
    EXPECT_EQ(life(0), 40);
    EXPECT_EQ(life(1), 40);
    EXPECT_EQ(life(2), 37);
    undo();
    EXPECT_EQ(life(2), 40);
}

TEST_F(TargetedPassTest, TargetedControllerRunsOnePassForTheTargetsController)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    castAt("Test Owner", 1, bear);
    EXPECT_EQ(life(0), 40);
    EXPECT_EQ(life(1), 36);
    EXPECT_EQ(life(2), 40);
    undo();
    EXPECT_EQ(life(1), 40);
}

// Keen Duelist / Mana Clash: the targeted player and the caster each take a pass.
TEST(RepeatPlayersTargetedForms, TargetedAndYouIsRead)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("A:SP$ Dig | ValidTgts$ Opponent | DigNum$ 1 | SubAbility$ DBRepeat\n"
                                   "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ TargetedAndYou | "
                                   "RepeatSubAbility$ DBLose\n"
                                   "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"));
    EXPECT_FALSE(raisesRepeatPlayers(reasons)) << reasons.join(", ").toStdString();
}

// Disorienting Choice: one pass per distinct controller of the targeted permanents.
TEST(RepeatPlayersTargetedForms, TargetedControllerIsRead)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Artifact.OppCtrl | SubAbility$ DBRepeat\n"
                                   "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ TargetedController | "
                                   "RepeatSubAbility$ DBLose\n"
                                   "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"));
    EXPECT_FALSE(raisesRepeatPlayers(reasons)) << reasons.join(", ").toStdString();
}

TEST(RepeatPlayersTargetedForms, TargetedPlayerIsRead)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("A:SP$ Dig | ValidTgts$ Opponent | DigNum$ 1 | SubAbility$ DBRepeat\n"
                                   "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Targeted | "
                                   "RepeatSubAbility$ DBLose\n"
                                   "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"));
    EXPECT_FALSE(raisesRepeatPlayers(reasons)) << reasons.join(", ").toStdString();
}

// A value PlayerSpec cannot read stays refused (a NotedFor<name> form is read now, from the notes of the same chain).
TEST(RepeatPlayersTargetedForms, UnreadFormStaysRefused)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("A:SP$ RepeatEach | RepeatPlayers$ Player.Bogus | RepeatSubAbility$ DBLose\n"
                                   "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"));
    EXPECT_TRUE(raisesRepeatPlayers(reasons));
    EXPECT_FALSE(raisesRepeatPlayers(
        faceReasons(QStringLiteral("A:SP$ RepeatEach | RepeatPlayers$ Player.NotedForFame | RepeatSubAbility$ DBLose\n"
                                   "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"))));
}

// CR 101.4: the caster is the active player, so their pass comes before the targeted player's.
TEST_F(TargetedPassTest, TargetedAndYouRunsTheActivePlayersPassFirst)
{
    startGame();
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    castAt("Test Duel", 2);
    ASSERT_EQ(lifeOrder.size(), 2);
    EXPECT_EQ(lifeOrder.at(0), players[0]->getPlayerId());
    EXPECT_EQ(lifeOrder.at(1), players[2]->getPlayerId());
}

// Disorienting Choice: its GenericChoice is spliced after the chain was expanded and its branches are not read, so
// the card must not clear the support check.
TEST(RepeatPlayersTargetedForms, DisorientingChoiceStaysRefused)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "A:SP$ TargetOnly | ValidTgts$ Artifact.OppCtrl,Enchantment.OppCtrl | TgtPrompt$ Choose up to one target "
        "artifact or enchantment each opponent controls | TargetMin$ 0 | TargetMax$ OneEach | TargetsForEachPlayer$ "
        "True | SubAbility$ DBRepeat\n"
        "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ TargetedController | RepeatSubAbility$ DBChoice | SubAbility$ "
        "DBExile\n"
        "SVar:DBChoice:DB$ GenericChoice | Choices$ DBDoNotKeep,DBIncrease | Defined$ Remembered | AILogic$ Random | "
        "ShowChoice$ ExceptSelf\n"
        "SVar:DBDoNotKeep:DB$ Bookkeeping | RememberObjects$ Targeted.RememberedPlayerCtrl | SpellDescription$ Exile "
        "targeted card\n"
        "SVar:DBIncrease:DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ X/Plus.1 | SpellDescription$ Keep "
        "targeted card\n"
        "SVar:DBExile:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Card.IsRemembered | "
        "SubAbility$ DBSearchLibrary\n"
        "SVar:DBSearchLibrary:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land | "
        "Tapped$ True | ChangeNum$ X | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:X:Number$0\n"
        "SVar:OneEach:PlayerCountOpponents$Amount\n"));
    EXPECT_FALSE(reasons.isEmpty());
}

// A GenericChoice inside a pass over players has its Choices$ branches read like any chain link.
TEST(RepeatPlayersTargetedForms, GenericChoiceBranchInsideAPassIsChecked)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoice\n"
                                   "SVar:DBChoice:DB$ GenericChoice | Choices$ DBA,DBB | Defined$ Player.IsRemembered\n"
                                   "SVar:DBA:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"
                                   "SVar:DBB:DB$ NoSuchApiForTest | Defined$ Player.IsRemembered\n"));
    EXPECT_FALSE(reasons.isEmpty());
}
